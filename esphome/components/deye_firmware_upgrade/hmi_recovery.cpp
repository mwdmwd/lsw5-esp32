// SPDX-License-Identifier: GPL-3.0-or-later
#include "deye_firmware_upgrade.h"

#ifdef USE_DEYE_HMI_RECOVERY
#include "hmi_recovery_page.h"
#ifdef ESP_PLATFORM
#include "logger_uart.h"
#endif

#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/core/log.h"

namespace esphome::deye_firmware_upgrade
{

static char const *const RECOVERY_TAG = "hmi_recovery";
static constexpr char RECOVERY_PATH[] = "/recovery";
static constexpr char RECOVERY_UPLOAD_PATH[] = "/recovery/upload";

static bool recovery_due(uint32_t now, uint32_t deadline)
{
	return static_cast<int32_t>(now - deadline) >= 0;
}

static std::string recovery_url(AsyncWebServerRequest *request)
{
	char buffer[AsyncWebServerRequest::URL_BUF_SIZE];
	return request->url_to(buffer);
}

static void recovery_send_html(AsyncWebServerRequest *request, int status_code,
                               std::string const &html)
{
	auto *response = request->beginResponse(status_code, "text/html; charset=utf-8", html);
	response->addHeader("Cache-Control", "no-store");
	response->addHeader("X-Content-Type-Options", "nosniff");
	response->addHeader("Content-Security-Policy",
	                    "default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; "
	                    "base-uri 'none'; frame-ancestors 'none'");
	response->addHeader("Connection", "close");
	request->send(response);
}

class HmiRecoveryRequestHandler final : public AsyncWebHandler
{
public:
	explicit HmiRecoveryRequestHandler(DeyeFirmwareUpgrade *parent) : parent_(parent)
	{
	}

	bool canHandle(AsyncWebServerRequest *request) const override
	{
		auto const url = recovery_url(request);
		if(url == RECOVERY_PATH)
			return request->method() == HTTP_GET || request->method() == HTTP_POST;
		return request->method() == HTTP_POST && url == RECOVERY_UPLOAD_PATH;
	}

	bool isRequestHandlerTrivial() const override
	{
		return false;
	}

	void handleUpload(AsyncWebServerRequest *request, std::string const &filename, size_t index,
	                  uint8_t *data, size_t length, bool final) override
	{
		if(request->method() != HTTP_POST || recovery_url(request) != RECOVERY_UPLOAD_PATH)
			return;
		if(index == 0 && data == nullptr && !final)
		{
			if(!this->parent_->begin_upload(request, filename, 1, request->contentLength()))
			{
				if(this->upload_request_ == request)
					this->upload_ok_ = false;
				return;
			}
			this->upload_request_ = request;
			this->upload_ok_ = true;
			this->upload_complete_ = false;
		}
		if(this->upload_request_ != request || !this->upload_ok_)
			return;
		if(this->upload_complete_)
		{
			this->upload_ok_ = false;
			return;
		}
		if(length != 0)
			this->upload_ok_ = this->parent_->append_upload(request, index, data, length);
		if(final)
			this->upload_complete_ = this->upload_ok_;
	}

	void handleRequest(AsyncWebServerRequest *request) override
	{
		auto const url = recovery_url(request);
		char const *error = nullptr;
		bool upload_failed = false;

		if(request->method() == HTTP_POST && url == RECOVERY_UPLOAD_PATH)
		{
			bool ok =
			    this->upload_request_ == request && this->upload_ok_ && this->upload_complete_;
			if(ok)
				ok = this->parent_->finish_upload(request);
			else
				this->parent_->abort_upload(request);
			if(this->upload_request_ == request)
			{
				this->upload_request_ = nullptr;
				this->upload_ok_ = false;
				this->upload_complete_ = false;
			}
			upload_failed = !ok;
		}
		else if(request->method() == HTTP_POST)
		{
			error = this->parent_->request_recovery(
			    request->arg("action"), request->arg("recovery_token"), request->arg("sha256"),
			    request->arg("confirmation_token"), request->arg("confirm"));
		}

		auto const status = this->parent_->snapshot();
		std::string escaped_error;
		if(error != nullptr)
			escaped_error = error;
		else if(upload_failed)
			escaped_error = status.state == UpgradeState::ERROR
			                    ? html_escape(status.message)
			                    : "Upload refused; another operation is active.";

		bool const ok = !upload_failed && error == nullptr;
		recovery_send_html(request, ok ? 200 : 409,
		                   recovery_page(status, html_escape(status.filename), escaped_error));
	}

private:
	DeyeFirmwareUpgrade *parent_;
	void const *upload_request_{ nullptr };
	bool upload_ok_{ false };
	bool upload_complete_{ false };
};

void DeyeFirmwareUpgrade::setup_recovery_()
{
	this->recovery_token_ = generate_token_();
	web_server_base::global_web_server_base->add_handler(new HmiRecoveryRequestHandler(this));
}

void DeyeFirmwareUpgrade::fill_recovery_snapshot_locked_(UpgradeSnapshot &result) const
{
	result.recovery = this->recovery_;
	result.recovery_token = this->recovery_token_.data();
	result.recovery_active = this->recovery_active_;
	result.recovery_compatible =
	    result.has_verified_image &&
	    HmiRecovery::compatible(this->firmware_, this->firmware_size_, this->target_);
}

void DeyeFirmwareUpgrade::reset_recovery_locked_()
{
	if(!this->recovery_active_)
		this->recovery_ = HmiRecovery{};
}

char const *DeyeFirmwareUpgrade::request_recovery(std::string const &action,
                                                  std::string const &token,
                                                  std::string const &sha256,
                                                  std::string const &confirmation_token,
                                                  std::string const &confirm)
{
	using Phase = HmiRecovery::Phase;
	LockGuard lock(this->mutex_);
	if(token.empty() || token != this->recovery_token_.data())
		return "Stale recovery page; refresh and try again.";
	if(this->recovery_active_)
	{
		if(action == "cancel")
		{
			if(!this->recovery_.cancellable() || this->recovery_cancel_)
				return "Recovery can no longer be disarmed.";
			this->recovery_cancel_ = true;
		}
		else if(action == "resume")
		{
			if(this->recovery_.phase != Phase::HELD || confirm != "RESUME")
				return "Type RESUME to release Modbus polling.";
			this->recovery_.phase = Phase::FAILED;
			this->recovery_.message = "Polling released by operator. Recovery unverified.";
		}
		else
			return "Recovery is already active.";
		this->recovery_token_ = generate_token_();
		return nullptr;
	}
	if(this->memoryRead_.active ||
	   this->diagnostic_active_() ||
	   this->upload_owner_ != nullptr ||
	   state_is_active_(this->state_))
		return "Another operation owns the inverter UART or upload slot.";

	if(action == "restore")
	{
		if(confirm != "ERASE MCU1")
			return "Type ERASE MCU1 to confirm erase and restore.";
		if(sha256.empty() ||
		   sha256 != this->sha256_.data() ||
		   confirmation_token.empty() ||
		   confirmation_token != this->confirmation_token_.data() ||
		   !HmiRecovery::compatible(this->firmware_, this->firmware_size_, this->target_))
			return "Staged image is incompatible or stale; refresh and check the image.";
		// Invalidate /firmware forms too; staged bytes stay pinned until bus release.
		this->renew_confirmation_token_locked_();
	}
	else if(action != "probe")
		return "Unknown recovery action.";

	this->recovery_token_ = generate_token_();
	this->recovery_cancel_ = false;
	this->recovery_active_ = true;
	this->recovery_ = HmiRecovery{};
	this->recovery_.phase = Phase::QUEUED;
	this->recovery_.restore = action == "restore";
	this->recovery_.message = "Waiting for Modbus to drain before arming.";
	this->recovery_start_ = millis();
	return nullptr;
}

bool DeyeFirmwareUpgrade::publish_recovery_(HmiRecovery const &job)
{
	LockGuard lock(this->mutex_);
	if(this->recovery_cancel_)
		return false;
	this->recovery_ = job;
	return true;
}

void DeyeFirmwareUpgrade::service_recovery_(uint32_t now)
{
	using Phase = HmiRecovery::Phase;
	LockGuard lock(this->mutex_);
	auto &job = this->recovery_;
	if(job.phase == Phase::QUEUED)
	{
		this->pause_pollers_();
		job.phase = Phase::QUIESCING;
	}
	if(job.phase == Phase::QUIESCING)
	{
		if(this->recovery_cancel_)
			job.message = "Cancelled before UART handoff.";
		else if(recovery_due(now, this->recovery_start_ + QUIESCE_TIMEOUT_MS))
			job.message = "Timed out waiting for Modbus. No erase requested.";
		else if(!this->bus_idle_())
			return;
		else
		{
			this->take_bus_();
			job.phase = Phase::PREPARING;
			if(this->start_recovery_worker_())
				return;
			job.message = "Could not start the recovery worker.";
		}
		job.phase = Phase::FAILED;
	}
	// A loader awaiting its first byte treats ordinary polls as firmware.
	// Leave both pollers and loops stopped on ambiguous post-erase failures.
	if(job.phase != Phase::PASSED && job.phase != Phase::FAILED)
		return;
	this->restore_bus_();
	this->recovery_active_ = false;
}

#ifdef ESP_PLATFORM
bool DeyeFirmwareUpgrade::start_recovery_worker_()
{
	return xTaskCreate(recovery_worker_, "hmi-recovery", 6144, this, 3, nullptr) == pdPASS;
}

void DeyeFirmwareUpgrade::recovery_worker_(void *context)
{
	auto *self = static_cast<DeyeFirmwareUpgrade *>(context);
	HmiRecovery job;
	{
		LockGuard lock(self->mutex_);
		job = self->recovery_;
	}

	auto *uart = static_cast<uart::IDFUARTComponent *>(self->parent_);
	LoggerUart port{ static_cast<uart_port_t>(uart->get_hw_serial_number()) };
	job.run(port, self->firmware_, self->firmware_size_,
	        [self](HmiRecovery const &state) { return self->publish_recovery_(state); });
	if(!job.baud_restored)
		uart->load_settings(false);
	ESP_LOGI(RECOVERY_TAG, "%s (sent %u, reported %u)", job.message, unsigned(job.sent),
	         unsigned(job.reported));
	{
		LockGuard lock(self->mutex_);
		self->recovery_ = job;
	}
	vTaskDelete(nullptr);
}
#endif

} // namespace esphome::deye_firmware_upgrade
#endif
