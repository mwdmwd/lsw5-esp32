// SPDX-License-Identifier: GPL-3.0-or-later
#include "deye_firmware_upgrade.h"

#ifdef USE_DEYE_HMI_RECOVERY
#ifdef ESP_PLATFORM
#include "logger_uart.h"
#endif

#include "esphome/core/log.h"

namespace esphome::deye_firmware_upgrade
{

static char const *const RECOVERY_TAG = "hmi_recovery";

static bool recovery_due(uint32_t now, uint32_t deadline)
{
	return static_cast<int32_t>(now - deadline) >= 0;
}

void DeyeFirmwareUpgrade::setup_recovery_()
{
	this->recovery_token_ = generate_token_();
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
