// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "protocol.h"

#include <algorithm>
#include <cstring>
#include <iterator>

namespace esphome::deye_firmware_upgrade
{

// Wire indices shared with Dysplay's CONFIG_DYSPLAY_UART_TEST.
inline constexpr uint32_t TEST_RATES[] = {
	115200, 230400, 460800, 921600, 2500000, 153600, 307200, 576000, 1000000, 1500000, 2000000,
};

struct UartTest
{
	static constexpr uint16_t REGISTER = 1083;
	static constexpr uint16_t ARM_WORDS = 5;
	static constexpr uint16_t REPORT_WORDS = 17;
	static constexpr uint16_t SIGNATURE = 0xd754;
	static constexpr uint16_t REVERSE = 0x0100;
	static constexpr uint16_t RATE_MASK = 0x00ff;
	static constexpr uint32_t BASE_BAUD = 9600;
	static constexpr uint32_t MIN_BYTES = 1;
	static constexpr uint32_t MAX_BYTES = 1024 * 1024;
	static constexpr uint32_t DEFAULT_BYTES = 4096;
	static constexpr uint32_t BURST_TIMEOUT_MS = 115000;
	static constexpr uint16_t HMI_COMPLETE = 1;

	uint16_t token{ 0 };
	uint16_t mode{ 0 };
	uint32_t target_bytes{ DEFAULT_BYTES };
	bool active{ false };
	bool passed{ false };
	bool returned{ false };
	bool greeting{ false };
	char const *message{ "Idle." };
	uint32_t bytes{ 0 };
	uint32_t wrong{ 0 };
	uint32_t crc{ 0 };
	uint32_t elapsed{ 0 };
	uint32_t actual_rate{ 0 };
	uint16_t result{ 0 };
	uint16_t framing{ 0 };
	uint16_t overruns{ 0 };
	uint16_t drops{ 0 };
	uint32_t hmi_bytes{ 0 };
	uint32_t hmi_wrong{ 0 };
	uint32_t hmi_crc{ 0 };
	uint32_t hmi_elapsed{ 0 };
	uint32_t hmi_gap_us{ 0 };

	uint32_t rate() const
	{
		size_t const index = this->mode & RATE_MASK;
		return index < std::size(TEST_RATES) ? TEST_RATES[index] : 0;
	}

	uint32_t target() const
	{
		return this->target_bytes;
	}

	static uint8_t sample(uint32_t index)
	{
		static constexpr uint8_t edges[] = { 0x55, 0xaa, 0, 0xff, 0x55, 0x55, 0xaa, 0xaa };
		uint32_t const mixed = index * 0x9e3779b1u;
		return (index & 255) < sizeof(edges) ? edges[index & 255] : (mixed >> 24) ^ (mixed >> 13);
	}

	template<size_t N>
	static void seal(uint8_t (&frame)[N])
	{
		uint16_t const check = crc16_modbus(frame, N - 2);
		frame[N - 2] = static_cast<uint8_t>(check);
		frame[N - 1] = static_cast<uint8_t>(check >> 8);
	}

	template<class Port>
	void burst(Port &port)
	{
		uint8_t block[1024];
		bool const reverse = (this->mode & REVERSE) != 0;
		uint32_t const start = port.now();
		uint32_t last = start;
		while(this->bytes < this->target() && port.now() - start < BURST_TIMEOUT_MS)
		{
			size_t n = std::min<size_t>(sizeof(block), this->target() - this->bytes);
			if(reverse)
			{
				n = port.read(block, n, 100);
				if(n == 0)
				{
					if(port.now() - last >= 1200)
						break;
					continue;
				}
				last = port.now();
				for(size_t i = 0; i < n; ++i)
					if(block[i] != sample(this->bytes + i))
						++this->wrong;
			}
			else
			{
				for(size_t i = 0; i < n; ++i)
					block[i] = sample(this->bytes + i);
				if(!port.write(block, n))
					break;
			}
			this->crc = port.update_crc(this->crc, block, n);
			this->bytes += n;
		}
		bool const drained = port.drain();
		this->elapsed = port.now() - start;
		if(!drained || this->bytes != this->target())
			this->message = "Stream interrupted.";
		else if(this->wrong != 0)
			this->message = "Reverse byte mismatch.";
		else if(reverse && port.read(block, 1, 80) != 0)
			this->message = "Extra reverse data.";
		else
			this->message = nullptr;
	}

	template<class Port>
	void high_speed(Port &port)
	{
		uint8_t hello[] = { 0x55,
		                    0xaa,
		                    static_cast<uint8_t>(this->token >> 8),
		                    static_cast<uint8_t>(this->token),
		                    static_cast<uint8_t>(this->mode >> 8),
		                    static_cast<uint8_t>(this->mode),
		                    0,
		                    0 };
		seal(hello);
		uint8_t received[sizeof(hello)];
		if(!port.speed(this->rate(), this->actual_rate))
		{
			this->message = "ESP baud change failed.";
			return;
		}
		if(port.read(received, sizeof(received), 850) != sizeof(received) ||
		   std::memcmp(received, hello, sizeof(hello)) != 0)
		{
			this->message = "High-speed greeting missing or corrupt.";
			return;
		}
		this->greeting = true;
		if((this->mode & REVERSE) != 0 && !port.write(hello, sizeof(hello)))
		{
			this->message = "Reverse authorization failed.";
			return;
		}
		this->burst(port);
	}

	template<class Port>
	bool report(Port &port, uint8_t unit)
	{
		uint8_t request[] = { unit,
		                      3,
		                      static_cast<uint8_t>(REGISTER >> 8),
		                      static_cast<uint8_t>(REGISTER),
		                      0,
		                      static_cast<uint8_t>(REPORT_WORDS),
		                      0,
		                      0 };
		seal(request);
		uint8_t reply[5 + REPORT_WORDS * 2];
		port.clear();
		if(!port.write(request, sizeof(request)) ||
		   port.read(reply, sizeof(reply), 400) != sizeof(reply) ||
		   reply[0] != unit ||
		   reply[1] != 3 ||
		   reply[2] != REPORT_WORDS * 2 ||
		   crc16_modbus(reply, sizeof(reply)) != 0)
			return false;
		auto word = [&](size_t i) -> uint16_t
		{ return (static_cast<uint16_t>(reply[3 + 2 * i]) << 8) | reply[4 + 2 * i]; };
		auto pair = [&](size_t i) { return (static_cast<uint32_t>(word(i)) << 16) | word(i + 1); };
		if(word(0) != SIGNATURE || word(1) != this->token || word(2) != this->mode)
			return false;
		this->result = word(3);
		this->hmi_bytes = pair(4);
		this->hmi_wrong = pair(6);
		this->hmi_crc = pair(8);
		this->hmi_elapsed = pair(10);
		this->hmi_gap_us = pair(12);
		this->framing = word(14);
		this->overruns = word(15);
		this->drops = word(16);
		return true;
	}

	template<class Port>
	void run(Port &port, uint8_t unit)
	{
		if(this->target_bytes < MIN_BYTES || this->target_bytes > MAX_BYTES)
		{
			this->message = "Invalid payload length.";
			return;
		}
		uint8_t probe[] = {
			unit, 3, static_cast<uint8_t>(REGISTER >> 8), static_cast<uint8_t>(REGISTER), 0, 1, 0, 0
		};
		uint8_t expected[] = {
			unit, 3, 2, static_cast<uint8_t>(SIGNATURE >> 8), static_cast<uint8_t>(SIGNATURE), 0, 0
		};
		uint8_t reply[8];
		seal(probe);
		seal(expected);
		port.pause(50);
		port.clear();
		if(!port.write(probe, sizeof(probe)) ||
		   port.read(reply, sizeof(expected), 450) != sizeof(expected) ||
		   std::memcmp(reply, expected, sizeof(expected)) != 0)
		{
			this->message = "No test signature at 9600 baud.";
			return;
		}
		uint8_t arm[] = { unit,
		                  16,
		                  static_cast<uint8_t>(REGISTER >> 8),
		                  static_cast<uint8_t>(REGISTER),
		                  0,
		                  static_cast<uint8_t>(ARM_WORDS),
		                  static_cast<uint8_t>(2 * ARM_WORDS),
		                  expected[3],
		                  expected[4],
		                  static_cast<uint8_t>(this->token >> 8),
		                  static_cast<uint8_t>(this->token),
		                  static_cast<uint8_t>(this->mode >> 8),
		                  static_cast<uint8_t>(this->mode),
		                  static_cast<uint8_t>(this->target_bytes >> 24),
		                  static_cast<uint8_t>(this->target_bytes >> 16),
		                  static_cast<uint8_t>(this->target_bytes >> 8),
		                  static_cast<uint8_t>(this->target_bytes),
		                  0,
		                  0 };
		uint8_t ack[] = { unit,
		                  16,
		                  static_cast<uint8_t>(REGISTER >> 8),
		                  static_cast<uint8_t>(REGISTER),
		                  0,
		                  static_cast<uint8_t>(ARM_WORDS),
		                  0,
		                  0 };
		seal(arm);
		seal(ack);
		port.pause(40);
		port.clear();
		bool armed = false;
		if(port.write(arm, sizeof(arm)))
		{
			size_t const got = port.read(reply, sizeof(reply), 500);
			if(got == sizeof(ack) && std::memcmp(reply, ack, sizeof(ack)) == 0 && port.drain())
			{
				armed = true;
				this->high_speed(port);
			}
			else if(got == 5 &&
			        reply[0] == unit &&
			        reply[1] == (16 | 0x80) &&
			        crc16_modbus(reply, 5) == 0)
			{
				this->message = reply[2] == 6 ? "HMI is busy." : "HMI rejected test parameters.";
				return;
			}
			else
			{
				this->message = "Arm acknowledgement missing.";
			}
		}
		else
		{
			this->message = "Failed to send arm request.";
		}
		uint32_t ignored = 0;
		if(armed && !port.speed(BASE_BAUD, ignored))
		{
			this->message = "ESP could not restore 9600 baud.";
			return;
		}
		port.pause(this->greeting && this->bytes == this->target() ? 900 : 2600);
		for(unsigned i = 0; i < 4; ++i)
		{
			if(this->report(port, unit))
			{
				this->returned = true;
				break;
			}
			port.pause(180);
		}
		if(!this->returned)
		{
			if(armed)
				this->message = "No matching result after return to 9600 baud.";
		}
		else if(this->message == nullptr)
		{
			if(this->framing != 0)
				this->message = "HMI reported UART line errors.";
			else if(this->overruns != 0)
				this->message = "HMI reported UART RX overruns.";
			else if(this->drops != 0)
				this->message = "HMI reported RX ring drops.";
			else if(this->hmi_wrong != 0 ||
			        this->hmi_bytes != this->target() ||
			        this->hmi_crc != this->crc)
				this->message = "HMI byte count or CRC mismatch.";
			else if(this->result != HMI_COMPLETE)
				this->message = "HMI reported test failure.";
		}
		this->passed = this->returned && this->message == nullptr;
		if(this->passed)
			this->message = "Verified at both ends.";
	}
};

} // namespace esphome::deye_firmware_upgrade
