// SPDX-License-Identifier: GPL-3.0-or-later
#include "test.h"

#define protected public
#include "esphome/components/deye_firmware_upgrade/deye_firmware_upgrade.h"
#undef protected
#include "esphome/components/deye_firmware_upgrade/hmi_recovery.cpp"

#ifdef USE_DEYE_HMI_RECOVERY
using namespace esphome;
using namespace esphome::deye_firmware_upgrade;

std::vector<uint8_t> image(size_t blocks);

namespace
{
using Phase = HmiRecovery::Phase;
bool spawn_ok = true;

// Transcribed from the bootloader.
constexpr char PROMPT[] =
    "\r\n[Inverter@HMI]# >\xca\xc7\xb7\xf1\xb2\xc1\xb3\xfd\xd3\xc3\xbb\xa7\xc7\xf8"
    "FLASH\xa1\xbeYES/NO\xa1\xbf\r\n\r\n"; // 是否擦除用户区FLASH【YES/NO】
constexpr char READY[] = "\r\n[Inverter@HMI]# >\xc7\xeb\xb7\xa2\xcb\xcd\xb8\xfc"
                         "\xd0\xc2\xb9\xcc\xbc\xfe\xa3\xa1\r\n"; // 请发送更新固件！
constexpr char SUCCESS[] = "\r\n[Inverter@HMI]# >\xc9\xfd\xbc\xb6\xb3\xc9\xb9\xa6\r\n"; // 升级成功

struct Port
{
	std::vector<uint8_t> firmware = image(32);
	std::vector<uint8_t> sent;
	std::deque<uint8_t> rx;
	uint32_t ticks = UINT32_MAX - 1000, baud = 9600;
	unsigned resets = 0;
	bool erase = false, declined = false, silent = false, no_ready = false, bad_speed = false;
	bool in_receiver = false, already_prompted = false, no_base = false;
	bool short_write = false, no_success = false, stall = false;
	bool early_result = false, no_count = false, expired = false;
	std::string report;

	uint32_t now() const
	{
		return ticks;
	}

	void pause(unsigned ms)
	{
		ticks += ms;
	}

	void clear()
	{
		rx.clear();
	}

	bool drain()
	{
		return true;
	}

	void reply(std::string const &text)
	{
		rx.insert(rx.end(), text.begin(), text.end());
	}

	bool speed(uint32_t rate, uint32_t &actual)
	{
		baud = actual = rate;
		clear();
		if(baud == 115200 && in_receiver)
			reply(READY);
		if(baud == 115200 && already_prompted)
			reply(PROMPT);
		return baud == 9600 ? !no_base : !bad_speed;
	}

	size_t read(uint8_t *data, size_t size, uint32_t timeout)
	{
		CHECK(baud == 115200);
		size_t const count = std::min(size, rx.size());
		for(size_t i = 0; i < count; ++i)
		{
			data[i] = rx.front();
			rx.pop_front();
		}
		if(count == 0)
			pause(timeout);
		return count;
	}

	bool write(uint8_t const *data, size_t n)
	{
		CHECK(baud == 115200);
		if(erase)
		{
			CHECK(!no_ready && !declined);
			if(short_write && !sent.empty())
				return false;
			sent.insert(sent.end(), data, data + n);
			pause(45);
			if(sent.size() == 512 && stall)
				pause(1000);
			if(sent.size() == firmware.size() || (early_result && sent.size() == 4096))
			{
				if(!no_count)
					reply("\r\n[Inverter@HMI]# >SIZE=" +
					      (report.empty() ? std::to_string(sent.size()) : report) +
					      "\n[Inverter@HMI]# >Byte\r\n");
				if(!no_success)
					reply(SUCCESS);
			}
			else if(sent.size() % 8192 == 0)
				reply(READY);
			return true;
		}
		std::string cmd(reinterpret_cast<char const *>(data), n);
		if(cmd == "RESET")
		{
			++resets;
			if(resets == 1)
				reply("\r\nYES/NO\r\n[Inverter@HMI]# >YES/NO\r\n");
			else if(!silent)
			{
				if(expired)
					pause(HmiRecovery::ARM_MS);
				reply(PROMPT);
			}
		}
		else if(cmd == "NO")
			declined = true;
		else
		{
			CHECK(cmd == "YES" && !silent && resets == 2 && !declined);
			erase = true;
			reply("\r\n[Inverter@HMI]# >EraseSector7:\r\n[Inverter@HMI]# >Done!\r\n");
			if(!no_ready)
				reply(READY);
		}
		return true;
	}

	HmiRecovery run(bool restore = true, Phase cancel_at = Phase::IDLE)
	{
		HmiRecovery job;
		job.restore = restore;
		job.run(*this, restore ? firmware.data() : nullptr, restore ? firmware.size() : 0,
		        [=](auto const &progress) { return progress.phase != cancel_at; });
		CHECK(baud == 9600);
		return job;
	}
};

struct Device
{
	modbus::Modbus bus;
	modbus_controller::ModbusController controller;
	PollingComponent monitor;
	DeyeFirmwareUpgrade u;
	AsyncWebHandler *firmware_web;
	AsyncWebHandler *web;

	Device()
	{
		u.set_modbus(&bus);
		u.set_modbus_controller(&controller);
		u.set_event_monitor(&monitor);
		auto &handlers = web_server_base::test_base.handlers;
		handlers.clear();
		u.setup();
		firmware_web = handlers.front().get();
		web = handlers.back().get();
	}

	UpgradeSnapshot stage(uint8_t target = 1)
	{
		auto bytes = image(32);
		CHECK(u.begin_upload(this, "<hmi>.bin", target, bytes.size() + 200));
		CHECK(u.append_upload(this, 0, bytes.data(), bytes.size()));
		CHECK(u.finish_upload(this));
		return u.snapshot();
	}

	bool request(std::string const &action, UpgradeSnapshot const &s,
	             std::string const &confirm = "")
	{
		return u.request_recovery(action, s.recovery_token, s.sha256, s.confirmation_token,
		                          confirm) == nullptr;
	}
};
}

bool DeyeFirmwareUpgrade::start_recovery_worker_()
{
	return spawn_ok;
}

TEST(recovery_test_run_never_erases)
{
	Port p;
	auto job = p.run(false);
	CHECK(job.phase == Phase::PASSED && p.resets == 2 && !p.erase && p.declined && p.sent.empty());
	Port noise;
	noise.silent = true;
	CHECK(noise.run().phase == Phase::FAILED);
	CHECK(noise.resets > 2 && noise.resets <= 40 && !noise.erase && noise.sent.empty());
	Port cancel;
	CHECK(cancel.run(true, Phase::ERASING).phase == Phase::FAILED &&
	      cancel.declined &&
	      !cancel.erase);
	Port expiry;
	expiry.expired = true;
	CHECK(expiry.run().phase == Phase::FAILED && expiry.declined && !expiry.erase);
	Port fail;
	fail.bad_speed = true;
	CHECK(fail.run().phase == Phase::FAILED && !fail.erase && !fail.resets);
	Port automatic;
	automatic.already_prompted = true;
	CHECK(automatic.run(false).phase == Phase::PASSED && automatic.declined && !automatic.resets);
	Port active;
	active.in_receiver = true;
	CHECK(active.run(false).phase == Phase::HELD && !active.resets && active.sent.empty());
	Port driver;
	driver.no_base = true;
	CHECK(driver.run(false).phase == Phase::HELD && !driver.erase);
}

TEST(recovery_streams_mcu1_images_up_to_the_partition_limit)
{
	for(unsigned blocks : { 32, 246, 443, 464 })
	{
		Port p;
		p.firmware = image(blocks);
		auto result = p.run();
		CHECK(result.phase == Phase::PASSED && p.sent == p.firmware);
		CHECK(result.reported == p.firmware.size());
	}

	Port p;
	CHECK(!HmiRecovery::compatible(p.firmware.data(), p.firmware.size(), 2));
	CHECK(!HmiRecovery::compatible(nullptr, 0, 1));
	p.firmware = image(465);
	CHECK(p.run().phase == Phase::FAILED && !p.resets && !p.erase);
}

TEST(recovery_incomplete_does_not_resume_polling)
{
	for(auto const &count : { "4096", "327680", "32768x", "99999999999" })
	{
		Port p;
		p.report = count;
		CHECK(p.run().phase == Phase::HELD && p.erase);
	}

	Port interrupted;
	interrupted.short_write = true;
	CHECK(interrupted.run().phase == Phase::HELD);
	Port early;
	early.early_result = true;
	auto short_result = early.run();
	CHECK(short_result.phase == Phase::HELD &&
	      short_result.reported == 4096 &&
	      early.sent.size() == 4096);
	Port omitted;
	omitted.no_count = true;
	CHECK(omitted.run().phase == Phase::HELD);
	Port stall;
	stall.stall = true;
	CHECK(stall.run().phase == Phase::HELD && stall.sent.size() == 512);
	Port missing;
	missing.no_ready = true;
	CHECK(missing.run().phase == Phase::HELD && missing.erase && missing.sent.empty());
	Port end;
	end.no_success = true;
	CHECK(end.run().phase == Phase::HELD);
}

TEST(recovery_web_staging_and_test_run_do_not_program_the_hmi)
{
	Device d;
	AsyncWebServerRequest req;
	req.verb = HTTP_POST;
	req.url = "/recovery/upload";
	req.args.clear();
	auto bytes = image(32);
	req.content_length = bytes.size() + 256;
	CHECK(!d.firmware_web->canHandle(&req));
	CHECK(d.web->canHandle(&req));
	d.web->handleUpload(&req, "HMI.bin", 0, nullptr, 0, false);
	d.web->handleUpload(&req, "HMI.bin", 0, bytes.data(), bytes.size(), true);
	d.web->handleRequest(&req);
	CHECK(req.response->status == 200);
	CHECK(req.response->body.find("Arm test run") != std::string::npos);
	CHECK(req.response->body.find("ERASE MCU1") != std::string::npos);
	CHECK(req.response->body.find("Start inverter transfer") == std::string::npos);
	auto s = d.u.snapshot();
	CHECK(!s.active && s.recovery_compatible && d.u.tx.empty());
	CHECK(d.u.request_recovery("probe", "", "", "", "") != nullptr);
	CHECK(d.u.request_recovery("probe", s.recovery_token, "", "", "") == nullptr);
	d.u.loop();
	CHECK(!d.bus.enabled && !d.u.snapshot().recovery.restore);
	d.u.recovery_.phase = Phase::PASSED;
	d.u.loop();
	CHECK(d.bus.enabled && d.controller.enabled && d.controller.polling && d.monitor.polling);
	CHECK(d.u.snapshot().has_verified_image);

	bytes.back() ^= 1;
	d.web->handleUpload(&req, "bad.bin", 0, nullptr, 0, false);
	d.web->handleUpload(&req, "bad.bin", 0, bytes.data(), bytes.size(), true);
	d.web->handleRequest(&req);
	CHECK(req.response->status == 409);
	CHECK(req.response->body.find("CRC32") != std::string::npos);
	CHECK(req.response->body.find("ERASE MCU1") == std::string::npos);
	CHECK(!d.u.snapshot().has_verified_image && !d.u.snapshot().active);
}

TEST(recovery_web_confirmation_and_exclusive_uart)
{
	Device d;
	auto first = d.stage(2);
	CHECK(!first.recovery_compatible && !d.request("restore", first, "ERASE MCU1"));
	auto stale = d.stage();
	auto s = d.stage();
	CHECK(s.recovery_compatible && !d.request("restore", stale, "ERASE MCU1"));
	CHECK(!d.request("restore", s, "YES"));
	AsyncWebServerRequest req;
	req.verb = HTTP_GET;
	req.url = "/recovery";
	req.args = { { "action", "restore" },
	             { "confirm", "ERASE MCU1" },
	             { "sha256", s.sha256 },
	             { "confirmation_token", s.confirmation_token },
	             { "recovery_token", s.recovery_token } };
	CHECK(!d.firmware_web->canHandle(&req));
	CHECK(d.web->canHandle(&req));
	d.web->handleRequest(&req);
	CHECK(!d.u.snapshot().active && req.response->body.find("&lt;hmi&gt;") != std::string::npos);
	req.verb = HTTP_POST;
	d.web->handleRequest(&req);
	CHECK(req.response->status == 200 && d.u.snapshot().active);
	d.web->handleRequest(&req);
	CHECK(req.response->status == 409);
	d.bus.blocked = true;
	d.u.loop();
	CHECK(!d.monitor.polling && d.bus.enabled);
	d.bus.blocked = false;
	d.u.loop();
	CHECK(!d.bus.enabled && !d.controller.enabled && !d.controller.polling);
	s = d.u.snapshot();
	CHECK(!d.u.clear_staged(s.sha256, s.confirmation_token));
	CHECK(!d.u.request_start(s.sha256, s.confirmation_token));
	CHECK(!d.u.begin_upload(&d, "other", 1, 8192));
	d.u.abort_upload(nullptr);
	d.u.abort_upload(&req);
	CHECK(d.u.snapshot().recovery_compatible);
	CHECK(d.u.request_memory_read(0x0800c000, 8) != nullptr);
	CHECK(d.u.request_raw_modbus("01", true, 1000) != nullptr);
	auto job = s.recovery;
	job.phase = Phase::ERASING;
	CHECK(d.u.publish_recovery_(job));
	CHECK(!d.request("cancel", s));
	job.phase = Phase::HELD;
	CHECK(d.u.publish_recovery_(job));
	d.u.loop();
	CHECK(!d.bus.enabled && !d.monitor.polling && !d.request("resume", s));
	CHECK(d.request("resume", s, "RESUME"));
	d.u.loop();
	CHECK(!d.u.snapshot().active && d.bus.enabled && d.monitor.polling && d.controller.enabled);
}

TEST(recovery_cancel_and_quiesce_failure)
{
	Device d;
	auto s = d.u.snapshot();
	CHECK(d.request("probe", s));
	CHECK(!d.request("cancel", s));
	d.u.loop();
	CHECK(d.request("cancel", d.u.snapshot()));
	HmiRecovery job;
	job.phase = Phase::ERASING;
	CHECK(!d.u.publish_recovery_(job));
	d.u.recovery_.phase = Phase::FAILED;
	d.u.loop();
	CHECK(d.bus.enabled && d.controller.polling && !d.u.snapshot().active);
	d.bus.empty = false;
	CHECK(d.request("probe", d.u.snapshot()));
	d.u.loop();
	test_now += 60001;
	d.u.loop();
	CHECK(!d.u.snapshot().active && d.bus.enabled && d.monitor.polling);
	d.bus.empty = true;
	CHECK(d.request("probe", d.u.snapshot()));
	spawn_ok = false;
	d.u.loop();
	spawn_ok = true;
	CHECK(!d.u.snapshot().active && d.bus.enabled && d.controller.enabled && d.monitor.polling);
}
#endif
