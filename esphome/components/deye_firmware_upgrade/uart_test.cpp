// SPDX-License-Identifier: GPL-3.0-or-later
#include "deye_firmware_upgrade.h"

#ifdef USE_DEYE_UART_TEST
#include "uart_test_page.h"

#include "esphome/components/json/json_util.h"
#include "esphome/components/uart/uart_component_esp_idf.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/core/log.h"

#include <driver/uart.h>
#include <esp_rom_crc.h>
#include <iterator>

namespace esphome::deye_firmware_upgrade
{

static char const *const UART_TEST_TAG = "uart_test";

static bool uart_test_due(uint32_t now, uint32_t deadline)
{
	return static_cast<int32_t>(now - deadline) >= 0;
}

static bool uart_test_number(std::string const &text, uint32_t &value)
{
	if(text.empty())
		return false;
	value = 0;
	for(char c : text)
	{
		if(c < '0' || c > '9' || value > (UINT32_MAX - unsigned(c - '0')) / 10)
			return false;
		value = value * 10 + unsigned(c - '0');
	}
	return true;
}

static void uart_test_headers(AsyncWebServerResponse *response)
{
	response->addHeader("Cache-Control", "no-store");
	response->addHeader("X-Content-Type-Options", "nosniff");
	response->addHeader(
	    "Content-Security-Policy",
	    "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; "
	    "connect-src 'self'; form-action 'self'; base-uri 'none'; frame-ancestors 'none'");
}

// Keep the existing ESPHome UART driver, RX ring, and pin routing during the run.
struct TestPort
{
	uart_port_t port;

	uint32_t now() const
	{
		return millis();
	}

	void pause(unsigned ms)
	{
		vTaskDelay(pdMS_TO_TICKS(ms));
	}

	void clear()
	{
		uart_flush_input(this->port);
	}

	bool drain()
	{
		return uart_wait_tx_done(this->port, pdMS_TO_TICKS(350)) == ESP_OK;
	}

	bool speed(uint32_t baud, uint32_t &actual)
	{
		if(uart_set_baudrate(this->port, baud) != ESP_OK ||
		   uart_get_baudrate(this->port, &actual) != ESP_OK)
			return false;
		this->clear();
		return actual >= baud - baud / 50 && actual <= baud + baud / 50;
	}

	bool write(uint8_t const *data, size_t size)
	{
		return uart_write_bytes(this->port, data, size) == static_cast<int>(size);
	}

	size_t read(uint8_t *data, size_t size, uint32_t timeout)
	{
		int const n = uart_read_bytes(this->port, data, size, pdMS_TO_TICKS(timeout));
		return n > 0 ? static_cast<size_t>(n) : 0;
	}

	uint32_t update_crc(uint32_t crc, uint8_t const *data, size_t size)
	{
		return esp_rom_crc32_le(crc, data, size);
	}
};

class UartTestRequestHandler final : public AsyncWebHandler
{
public:
	explicit UartTestRequestHandler(DeyeFirmwareUpgrade *parent) : parent_(parent)
	{
	}

	bool canHandle(AsyncWebServerRequest *request) const override
	{
		char buffer[AsyncWebServerRequest::URL_BUF_SIZE];
		std::string const url = request->url_to(buffer);
		return (request->method() == HTTP_GET &&
		        (url == "/uart-test" || url == "/uart-test/status")) ||
		       (request->method() == HTTP_POST && url == "/uart-test/start");
	}

	bool isRequestHandlerTrivial() const override
	{
		return false;
	}

	void handleRequest(AsyncWebServerRequest *request) override
	{
		char buffer[AsyncWebServerRequest::URL_BUF_SIZE];
		std::string const url = request->url_to(buffer);
		if(url == "/uart-test")
		{
			auto *response =
			    request->beginResponse(200, "text/html; charset=utf-8",
			                           reinterpret_cast<uint8_t const *>(UART_TEST_PAGE_HTML),
			                           sizeof(UART_TEST_PAGE_HTML) - 1);
			uart_test_headers(response);
			request->send(response);
			return;
		}
		char const *error = nullptr;
		if(request->method() == HTTP_POST)
		{
			uint32_t baud = 0;
			uint32_t bytes = 0;
			auto const dir = request->arg("direction");
			if(!uart_test_number(request->arg("baud"), baud))
				error = "Invalid baud rate.";
			else if(dir != "tx" && dir != "rx")
				error = "Direction must be tx or rx.";
			else if(!uart_test_number(request->arg("bytes"), bytes))
				error = "Payload must be a decimal byte count.";
			else
				error = this->parent_->request_uart_test(baud, dir == "rx", bytes);
		}
		auto const s = this->parent_->uart_test_snapshot();
		auto const body = json::build_json(
		    [&](JsonObject root)
		    {
			    root["active"] = s.active;
			    root["passed"] = s.passed;
			    root["message"] = s.message;
			    root["error"] = error ? error : "";
			    root["id"] = s.token;
			    root["baud"] = s.rate();
			    root["esp_baud"] = s.actual_rate;
			    root["direction"] = (s.mode & UartTest::REVERSE) != 0 ? "rx" : "tx";
			    root["target"] = s.target();
			    root["greeting"] = s.greeting;
			    root["returned_9600"] = s.returned;
			    root["esp_bytes"] = s.bytes;
			    root["esp_wrong"] = s.wrong;
			    root["esp_crc32"] = s.crc;
			    root["esp_ms"] = s.elapsed;
			    root["hmi_result"] = s.result;
			    root["hmi_bytes"] = s.hmi_bytes;
			    root["hmi_wrong"] = s.hmi_wrong;
			    root["hmi_crc32"] = s.hmi_crc;
			    root["hmi_ms"] = s.hmi_elapsed;
			    root["hmi_max_gap_us"] = s.hmi_gap_us;
			    root["hmi_line_errors"] = s.framing;
			    root["hmi_overruns"] = s.overruns;
			    root["hmi_ring_drops"] = s.drops;
		    });
		auto *response =
		    request->beginResponse(error ? 409 : 200, "application/json", body.c_str());
		uart_test_headers(response);
		request->send(response);
	}

private:
	DeyeFirmwareUpgrade *parent_;
};

void DeyeFirmwareUpgrade::setup_uart_test_()
{
	web_server_base::global_web_server_base->add_handler(new UartTestRequestHandler(this));
}

UartTest DeyeFirmwareUpgrade::uart_test_snapshot()
{
	LockGuard lock(this->mutex_);
	return this->uart_test_;
}

char const *DeyeFirmwareUpgrade::request_uart_test(uint32_t baud, bool reverse, uint32_t bytes)
{
	if(bytes < UartTest::MIN_BYTES || bytes > UartTest::MAX_BYTES)
		return "Payload must be between 1 and 1048576 bytes.";
	LockGuard lock(this->mutex_);
	if(this->diagnostic_active_() ||
	   this->memoryRead_.active ||
	   state_is_active_(this->state_) ||
	   this->upload_owner_ != nullptr)
		return "Another UART test, Modbus request, memory capture, upload or upgrade is active.";
	for(size_t i = 0; i < std::size(TEST_RATES); ++i)
	{
		if(TEST_RATES[i] != baud)
			continue;
		uint16_t const previous = this->uart_test_.token;
		uint16_t token = static_cast<uint16_t>(random_uint32()) | 1;
		if(token == previous)
			token ^= 2;
		this->uart_test_ = UartTest{};
		this->uart_test_.active = true;
		this->uart_test_.token = token;
		this->uart_test_.mode = static_cast<uint16_t>(i) | (reverse ? UartTest::REVERSE : 0);
		this->uart_test_.target_bytes = bytes;
		this->uart_test_.message = "Waiting for an idle Modbus bus.";
		this->test_start_ = millis();
		return nullptr;
	}
	return "Unsupported baud rate.";
}

void DeyeFirmwareUpgrade::service_uart_test_(uint32_t now)
{
	LockGuard lock(this->mutex_);
	if(!this->test_quiescing_)
	{
		if(this->event_monitor_ != nullptr)
			this->event_monitor_->stop_poller();
		this->modbus_controller_->stop_poller();
		this->test_quiescing_ = true;
	}
	if(!this->test_running_)
	{
		// The web task can accept the test one tick after loop() sampled now.
		if(uart_test_due(now, this->test_start_ + QUIESCE_TIMEOUT_MS))
			this->uart_test_.message = "Timed out waiting for Modbus.";
		else if(this->modbus_controller_->get_command_queue_length() != 0 ||
		        !this->modbus_->tx_buffer_empty() ||
		        this->modbus_->tx_blocked())
			return;
		else
		{
			this->take_bus_();
			this->test_running_ = true;
			this->uart_test_.message = "Testing logger UART.";
			if(xTaskCreate(uart_worker_, "uart-test", 6144, this, 3, nullptr) == pdPASS)
				return;
			this->uart_test_.message = "Cannot create UART worker.";
		}
	}
	else if(!this->test_done_)
		return;
	this->restore_bus_();
	this->test_running_ = false;
	this->test_done_ = false;
	this->test_quiescing_ = false;
	this->uart_test_.active = false;
}

void DeyeFirmwareUpgrade::uart_worker_(void *context)
{
	auto *self = static_cast<DeyeFirmwareUpgrade *>(context);
	auto job = self->uart_test_snapshot();
	auto *uart = static_cast<uart::IDFUARTComponent *>(self->parent_);
	TestPort port{ static_cast<uart_port_t>(uart->get_hw_serial_number()) };
	job.run(port, self->readbackUnit_);
	uint32_t actual = 0;
	if(!port.speed(UartTest::BASE_BAUD, actual))
	{
		uart->load_settings(false);
		job.message = "Reloaded ESPHome UART settings after a driver error.";
		job.passed = false;
	}
	ESP_LOGI(UART_TEST_TAG, "%s (%u baud, %s, %u/%u B): %s", job.passed ? "PASS" : "FAIL",
	         unsigned(job.rate()), (job.mode & UartTest::REVERSE) != 0 ? "rx" : "tx",
	         unsigned(job.bytes), unsigned(job.target()), job.message);
	{
		LockGuard lock(self->mutex_);
		self->uart_test_ = job;
		self->test_done_ = true;
	}
	vTaskDelete(nullptr);
}

} // namespace esphome::deye_firmware_upgrade
#endif
