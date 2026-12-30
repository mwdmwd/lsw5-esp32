// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#if defined(USE_DEYE_HMI_RECOVERY) || defined(USE_DEYE_UART_TEST)
#include "esphome/components/uart/uart_component_esp_idf.h"
#include "esphome/core/hal.h"

#include <driver/uart.h>
#include <esp_rom_crc.h>

namespace esphome::deye_firmware_upgrade
{

// Keep the existing ESPHome UART driver, RX ring, and pin routing during the run.
struct LoggerUart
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

} // namespace esphome::deye_firmware_upgrade
#endif
