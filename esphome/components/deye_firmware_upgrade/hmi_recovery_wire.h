// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "protocol.h"

#include <algorithm>
#include <string_view>

namespace esphome::deye_firmware_upgrade
{

// The shared uploader has already checked the Deye trailer and CRC32.
struct HmiRecovery
{
	static constexpr size_t CAPACITY = 464 * 1024; // 512 KiB flash less the 48 KiB bootloader.
	static constexpr uint32_t LOADER_BAUD = 115200;
	static constexpr uint32_t BASE_BAUD = 9600;
	static constexpr uint32_t ARM_MS = 30000;
	static constexpr uint32_t RESET_PERIOD_MS = 750;
	static constexpr uint32_t PROMPT_SETTLE_MS = 500;
	static constexpr uint32_t ERASE_TIMEOUT_MS = 60000;
	static constexpr uint32_t STREAM_GAP_MS = 500;
	static constexpr size_t STREAM_CHUNK = 512;
	static constexpr size_t PROGRESS_STEP = 8192;
	static constexpr uint32_t RESULT_TIMEOUT_MS = 10000;

	enum class Phase : uint8_t
	{
		IDLE,
		QUEUED,
		QUIESCING,
		PREPARING,
		ARMED,
		DECLINING,
		ERASING,
		SENDING,
		WAIT_RESULT,
		PASSED,
		FAILED,
		HELD,
	};

	Phase phase{ Phase::IDLE };
	bool restore{ false };
	bool baud_restored{ false };
	uint32_t sent{ 0 };
	uint32_t reported{ 0 };
	char const *message{ "Idle." };

	static char const *phase_name(Phase phase)
	{
		switch(phase)
		{
			case Phase::IDLE:
				return "Idle";
			case Phase::QUEUED:
				return "Queued";
			case Phase::QUIESCING:
				return "Quiescing";
			case Phase::PREPARING:
				return "Preparing";
			case Phase::ARMED:
				return "Armed";
			case Phase::DECLINING:
				return "Declining";
			case Phase::ERASING:
				return "Erasing";
			case Phase::SENDING:
				return "Sending";
			case Phase::WAIT_RESULT:
				return "Waiting for result";
			case Phase::PASSED:
				return "Passed";
			case Phase::FAILED:
				return "Failed";
			case Phase::HELD:
				return "Held";
		}
		return "Unknown";
	}

	bool cancellable() const
	{
		return this->phase >= Phase::QUEUED && this->phase <= Phase::ARMED;
	}

	static bool compatible(uint8_t const *image, size_t size, uint8_t target)
	{
		return target == 1 &&
		       image != nullptr &&
		       size != 0 &&
		       size <= CAPACITY &&
		       size % XMODEM_BLOCK_SIZE == 0;
	}

	// Bootloader messages use GBK. Match whole lines including its shell prefix so an
	// isolated "YES/NO", echo, or Modbus reply fragment cannot trigger an erase.
	struct Console
	{
		static constexpr std::string_view PREFIX = "[Inverter@HMI]# >";
		static constexpr std::string_view PROMPT =
		    "\xca\xc7\xb7\xf1\xb2\xc1\xb3\xfd\xd3\xc3\xbb\xa7\xc7\xf8"
		    "FLASH\xa1\xbeYES/NO\xa1\xbf"; // 是否擦除用户区FLASH【YES/NO】
		static constexpr std::string_view READY =
		    "\xc7\xeb\xb7\xa2\xcb\xcd\xb8\xfc\xd0\xc2\xb9\xcc\xbc\xfe\xa3\xa1"; // 请发送更新固件！
		static constexpr std::string_view SUCCESS = "\xc9\xfd\xbc\xb6\xb3\xc9\xb9\xa6"; // 升级成功

		char buffer[80];
		size_t used{ 0 };

		std::string_view accept(uint8_t byte)
		{
			if(byte != '\n')
			{
				if(this->used < sizeof(this->buffer))
					this->buffer[this->used++] = static_cast<char>(byte);
				return {};
			}
			std::string_view line(this->buffer, this->used);
			this->used = 0;
			if(line.substr(0, PREFIX.size()) != PREFIX)
				return {};
			line.remove_prefix(PREFIX.size());
			if(!line.empty() && line.back() == '\r')
				line.remove_suffix(1);
			return line;
		}

		template<class Port>
		std::string_view next(Port &port, uint32_t timeout)
		{
			uint32_t const start = port.now();
			while(port.now() - start < timeout)
			{
				uint8_t byte;
				if(!port.read(&byte, 1, 25))
					continue;
				auto line = this->accept(byte);
				if(!line.empty())
					return line;
			}
			return {};
		}
	};

	template<class Port>
	static bool command(Port &port, std::string_view text)
	{
		return port.write(reinterpret_cast<uint8_t const *>(text.data()), text.size()) &&
		       port.drain();
	}

	bool record_size(std::string_view count)
	{
		// Keep an early or short count for diagnosis without accepting it as complete.
		if(count.empty() || count.size() > 6 || this->reported != 0)
			return false;
		uint32_t n = 0;
		for(char c : count)
		{
			if(c < '0' || c > '9')
				return false;
			n = n * 10 + unsigned(c - '0');
		}
		this->reported = n;
		return n != 0 && n <= CAPACITY;
	}

	template<class Port, class Publish>
	char const *transfer(Port &port, uint8_t const *image, size_t size, Publish &publish)
	{
		Console console;
		this->phase = Phase::ARMED;
		this->message = "Armed for 30 s. Restart the HMI now.";
		uint32_t const start = port.now();
		uint32_t last_reset = start;
		bool sent_reset = false;
		bool cancelled = false;

		for(;;)
		{
			cancelled = cancelled || !publish(*this);
			uint32_t const now = port.now();
			// A RESET already on the wire may still elicit a prompt; allow one period to
			// catch and decline it even after disarming or expiry.
			if((cancelled || now - start >= ARM_MS) &&
			   (!sent_reset || now - last_reset >= RESET_PERIOD_MS))
				return cancelled ? "Cancelled before erase."
				                 : "No loader prompt within 30 s. No erase requested.";
			// Space RESET requests so the loader parser resets between attempts.
			if(now - last_reset >= RESET_PERIOD_MS)
			{
				if(!command(port, "RESET"))
					return "Could not request the bootloader prompt.";
				last_reset = port.now();
				sent_reset = true;
			}
			auto const line = console.next(port, 50);
			if(line == Console::READY || line.substr(0, 11) == "EraseSector")
			{
				this->phase = Phase::ERASING;
				return "Loader already erasing or receiving. No new erase requested.";
			}
			if(line == Console::PROMPT)
				break;
		}

		// The parser still holds RESET when it first prints the prompt.
		port.pause(PROMPT_SETTLE_MS);
		port.clear();
		if(cancelled || port.now() - start >= ARM_MS)
		{
			command(port, "NO");
			return "Arming cancelled or expired. No erase requested.";
		}

		this->phase = this->restore ? Phase::ERASING : Phase::DECLINING;
		this->message = this->restore ? "Erasing MCU1. Keep power stable." : "Declining erase.";

		// Publication and cancellation are serialized under the admission lock.
		// After entering ERASING there is no cancel, retransmit, or retry.
		if(!publish(*this) || port.now() - start >= ARM_MS)
		{
			this->phase = Phase::DECLINING;
			command(port, "NO");
			return "Arming cancelled or expired. No erase requested.";
		}

		if(!this->restore)
			return command(port, "NO") ? nullptr : "Failed to decline erase.";

		if(!command(port, "YES"))
			return "Erase confirmation transmission failed.";

		uint32_t const erase_start = port.now();
		while(console.next(port, 100) != Console::READY)
		{
			if(port.now() - erase_start >= ERASE_TIMEOUT_MS)
				return "Loader did not request the image after erase.";
		}

		port.pause(100);
		this->phase = Phase::SENDING;
		this->message = "Streaming staged MCU1 image at 115200 baud.";
		publish(*this);
		uint32_t submitted = port.now();
		while(this->sent < size)
		{
			uint8_t rx[128];
			size_t const got = port.read(rx, sizeof(rx), 0);
			for(size_t i = 0; i < got; ++i)
			{
				auto const line = console.accept(rx[i]);
				if(line.substr(0, 5) == "SIZE=")
				{
					this->record_size(line.substr(5));
					return "Loader reported a byte count before the end of the image.";
				}
				if(line == Console::SUCCESS || line == Console::PROMPT)
					return "Loader left the receiver before the end of the image.";
			}
			// About one second of silence ends the stream, even after a short prefix.
			if(port.now() - submitted > STREAM_GAP_MS)
				return "Excessive gap in image stream.";
			size_t const count = std::min<size_t>(STREAM_CHUNK, size - this->sent);
			submitted = port.now();
			if(!port.write(image + this->sent, count))
				return "UART write failed during programming.";
			this->sent += count;
			if((this->sent % PROGRESS_STEP) == 0)
				publish(*this);
		}

		if(!port.drain())
			return "UART did not finish transmitting the image.";

		this->phase = Phase::WAIT_RESULT;
		this->message = "Waiting for loader byte count and handoff.";
		publish(*this);
		uint32_t const end = port.now();
		while(port.now() - end < RESULT_TIMEOUT_MS)
		{
			auto const line = console.next(port, 100);
			if(line.substr(0, 5) == "SIZE=")
			{
				if(!this->record_size(line.substr(5)))
					return "Missing, invalid, or duplicate byte count.";

				if(this->reported != size)
					return "Loader byte count differs from staged image.";
			}

			if(line == Console::SUCCESS)
				return this->reported == size ? nullptr : "Loader omitted the byte count.";
		}
		return "Missing loader completion message.";
	}

	template<class Port, class Publish>
	void run(Port &port, uint8_t const *image, size_t size, Publish publish)
	{
		if(this->restore && !compatible(image, size, 1))
		{
			this->phase = Phase::FAILED;
			this->message = "Missing MCU1 image or invalid image size.";
			return;
		}

		uint32_t actual = 0;
		char const *error = nullptr;

		if(!port.drain() || !port.speed(LOADER_BAUD, actual))
			error = "Could not select 115200 baud.";
		else
			error = this->transfer(port, image, size, publish);

		port.pause(250);
		this->baud_restored = port.speed(BASE_BAUD, actual);
		if(!this->baud_restored)
		{
			this->phase = Phase::HELD;
			this->message = "Could not restore 9600 baud.";
			return;
		}

		if(error != nullptr)
		{
			this->phase = this->phase >= Phase::ERASING ? Phase::HELD : Phase::FAILED;
			this->message = error;
			return;
		}
		this->phase = Phase::PASSED;
		this->message = this->restore ? "Bootloader reported success and the expected byte count. "
		                                "Check that the HMI boots."
		                              : "Sent NO to the bootloader's erase prompt.";
	}
};

} // namespace esphome::deye_firmware_upgrade
