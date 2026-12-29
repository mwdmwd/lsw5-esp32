// SPDX-License-Identifier: GPL-3.0-or-later
#include "test.h"
#include "esphome/components/deye_firmware_upgrade/uart_test_wire.h"

#include <string>

using namespace esphome::deye_firmware_upgrade;

namespace
{
struct FakePort
{
	UartTest &job;
	uint32_t ticks{ UINT32_MAX - 30 };
	uint32_t baud{ 9600 };
	uint32_t sent{ 0 };
	uint32_t received{ 0 };
	int phase{ 0 };
	bool unsupported{ false };
	bool lost_ack{ false };
	uint8_t arm_exception{ 0 };
	bool bad_speed{ false };
	bool bad_hello{ false };
	bool bad_data{ false };
	bool extra_data{ false };
	bool stale{ false };
	uint16_t hmi_result{ UartTest::HMI_COMPLETE };
	uint16_t hmi_framing{ 0 };
	uint16_t hmi_overruns{ 0 };
	uint16_t hmi_drops{ 0 };

	uint32_t now() const
	{
		return this->ticks;
	}

	void pause(unsigned ms)
	{
		this->ticks += ms;
	}

	void clear()
	{
	}

	bool drain()
	{
		return true;
	}

	bool speed(uint32_t target, uint32_t &actual)
	{
		if(this->bad_speed && target != UartTest::BASE_BAUD)
			return false;
		actual = this->baud = target;
		return true;
	}

	bool write(uint8_t const *p, size_t n)
	{
		if(this->baud == UartTest::BASE_BAUD)
		{
			CHECK(crc16_modbus(p, n) == 0 && p[0] == 1 && p[2] == 4 && p[3] == 0x3b);
			if(p[1] == 16)
			{
				uint32_t const wire_target = (static_cast<uint32_t>(p[13]) << 24) |
				                             (static_cast<uint32_t>(p[14]) << 16) |
				                             (static_cast<uint32_t>(p[15]) << 8) |
				                             static_cast<uint32_t>(p[16]);
				CHECK(n == 19 &&
				      p[5] == 5 &&
				      p[6] == 10 &&
				      p[7] == 0xd7 &&
				      p[8] == 0x54 &&
				      wire_target == this->job.target());
				this->phase = 2;
			}
			else
			{
				CHECK(p[1] == 3 && n == 8);
				this->phase = p[5] == 1 ? 1 : 4;
			}
		}
		else if((this->job.mode & UartTest::REVERSE) != 0)
		{
			CHECK(n == 8 && p[0] == 0x55 && p[1] == 0xaa && crc16_modbus(p, n) == 0);
		}
		else
		{
			for(size_t i = 0; i < n; ++i)
				CHECK(p[i] == UartTest::sample(this->sent++));
		}
		return true;
	}

	size_t read(uint8_t *p, size_t n, uint32_t)
	{
		++this->ticks;
		if(this->phase == 0)
		{
			if(this->received == this->job.target())
			{
				if(this->extra_data)
				{
					this->extra_data = false;
					p[0] = 0x42;
					return 1;
				}
				return 0;
			}
			for(size_t i = 0; i < n; ++i)
				p[i] = UartTest::sample(this->received++);
			if(this->bad_data)
				p[0] ^= 1;
			return n;
		}
		uint8_t probe[] = { 1, 3, 2, 0xd7, 0x54, 0, 0 };
		uint8_t ack[] = { 1, 16, 4, 0x3b, 0, 5, 0, 0 };
		uint8_t hello[] = { 0x55,
		                    0xaa,
		                    static_cast<uint8_t>(this->job.token >> 8),
		                    static_cast<uint8_t>(this->job.token),
		                    static_cast<uint8_t>(this->job.mode >> 8),
		                    static_cast<uint8_t>(this->job.mode),
		                    0,
		                    0 };
		UartTest::seal(probe);
		UartTest::seal(ack);
		UartTest::seal(hello);
		if(this->phase == 4)
		{
			CHECK(n == 39 && this->baud == UartTest::BASE_BAUD);
			uint8_t result[39] = { 1, 3, 34, 0xd7, 0x54 };
			result[5] = static_cast<uint8_t>(this->job.token >> 8);
			result[6] = static_cast<uint8_t>(this->job.token) + this->stale;
			result[7] = static_cast<uint8_t>(this->job.mode >> 8);
			result[8] = static_cast<uint8_t>(this->job.mode);
			result[9] = static_cast<uint8_t>(this->hmi_result >> 8);
			result[10] = static_cast<uint8_t>(this->hmi_result);
			for(int i = 0; i < 4; ++i)
			{
				result[11 + i] = static_cast<uint8_t>(this->job.target() >> (24 - i * 8));
				result[19 + i] = static_cast<uint8_t>(this->job.crc >> (24 - i * 8));
			}
			result[31] = static_cast<uint8_t>(this->hmi_framing >> 8);
			result[32] = static_cast<uint8_t>(this->hmi_framing);
			result[33] = static_cast<uint8_t>(this->hmi_overruns >> 8);
			result[34] = static_cast<uint8_t>(this->hmi_overruns);
			result[35] = static_cast<uint8_t>(this->hmi_drops >> 8);
			result[36] = static_cast<uint8_t>(this->hmi_drops);
			UartTest::seal(result);
			std::memcpy(p, result, n);
			return n;
		}
		if(this->phase == 2 && this->arm_exception != 0)
		{
			uint8_t ex[] = { 1, 0x90, this->arm_exception, 0, 0 };
			UartTest::seal(ex);
			std::memcpy(p, ex, sizeof(ex));
			this->phase = 0;
			return sizeof(ex);
		}
		if(this->phase == 2 && this->lost_ack)
			return 0;
		std::memcpy(p, this->phase == 1 ? probe : this->phase == 2 ? ack : hello, n);
		if((this->unsupported && this->phase == 1) || (this->bad_hello && this->phase == 3))
			p[0] ^= 1;
		this->phase = this->phase == 2 ? 3 : 0;
		return n;
	}

	uint32_t update_crc(uint32_t crc, uint8_t const *p, size_t n)
	{
		crc = ~crc;
		while(n--)
		{
			crc ^= *p++;
			for(unsigned i = 0; i < 8; ++i)
				crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
		}
		return ~crc;
	}
};

TEST(uart_link_full_and_probe_both_directions)
{
	struct Case
	{
		uint16_t mode;
		uint32_t bytes;
	};
	for(auto c : { Case{ 0u, 1u }, Case{ 0x100u, 1234u }, Case{ 4u, 4096u }, Case{ 0u, 443 * 1024 },
	               Case{ 0x101u, 1024 * 1024 } })
	{
		UartTest test;
		test.mode = c.mode;
		test.token = 1;
		test.target_bytes = c.bytes;
		FakePort port{ test };
		test.run(port, 1);
		CHECK(test.passed && test.returned && port.baud == 9600 && test.bytes == test.target());
		if(c.bytes == 4096u)
			CHECK(test.crc == 0x8f9d1064u);
		else if(c.bytes == 443 * 1024)
			CHECK(test.crc == 0x64150493u);
	}
}

TEST(uart_link_rejects_out_of_range_lengths)
{
	for(uint32_t bad : { 0u, UartTest::MAX_BYTES + 1 })
	{
		UartTest test;
		test.token = 1;
		test.target_bytes = bad;
		FakePort port{ test };
		test.run(port, 1);
		CHECK(!test.passed && !test.returned && !port.sent && !port.received);
		CHECK(std::string(test.message) == "Invalid payload length.");
	}
}

TEST(uart_link_aborts_without_leaking_high_speed_data)
{
	for(int i = 0; i < 6; ++i)
	{
		UartTest test;
		test.token = 1;
		test.mode = i == 3 ? UartTest::REVERSE : 0;
		FakePort port{ test };
		port.unsupported = i == 0;
		port.lost_ack = i == 1;
		port.bad_hello = i == 2;
		port.bad_data = i == 3;
		port.stale = i == 4;
		port.bad_speed = i == 5;
		test.run(port, 1);
		CHECK(!test.passed && port.baud == 9600);
		if(i < 3 || i == 5)
			CHECK(!port.sent && !port.received);
	}
}

TEST(uart_link_preserves_arm_errors_and_specific_hmi_failures)
{
	{
		UartTest test;
		test.token = 5;
		FakePort port{ test };
		port.lost_ack = true;
		port.stale = true;
		test.run(port, 1);
		CHECK(!test.passed && !test.returned);
		CHECK(std::string(test.message) == "Arm acknowledgement missing.");
	}
	for(uint8_t code : { uint8_t(6), uint8_t(3) })
	{
		UartTest test;
		test.token = 7;
		FakePort port{ test };
		port.arm_exception = code;
		uint32_t const before = port.ticks;
		test.run(port, 1);
		CHECK(!test.passed && !test.returned && !port.sent);
		CHECK(port.ticks - before < 500);
		CHECK(std::string(test.message) ==
		      (code == 6 ? "HMI is busy." : "HMI rejected test parameters."));
	}
	{
		UartTest test;
		test.token = 9;
		FakePort port{ test };
		port.hmi_framing = 4;
		test.run(port, 1);
		CHECK(!test.passed && test.returned && test.framing == 4);
		CHECK(std::string(test.message) == "HMI reported UART line errors.");
	}
	{
		UartTest test;
		test.token = 11;
		FakePort port{ test };
		port.hmi_overruns = 2;
		test.run(port, 1);
		CHECK(!test.passed && test.returned && test.overruns == 2);
		CHECK(std::string(test.message) == "HMI reported UART RX overruns.");
	}
	{
		UartTest test;
		test.token = 13;
		FakePort port{ test };
		port.hmi_drops = 3;
		test.run(port, 1);
		CHECK(!test.passed && test.returned && test.drops == 3);
		CHECK(std::string(test.message) == "HMI reported RX ring drops.");
	}
	{
		UartTest test;
		test.token = 15;
		test.mode = UartTest::REVERSE;
		FakePort port{ test };
		port.extra_data = true;
		test.run(port, 1);
		CHECK(!test.passed && test.returned);
		CHECK(std::string(test.message) == "Extra reverse data.");
	}
}
} // namespace
