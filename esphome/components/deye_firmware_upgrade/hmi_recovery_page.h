// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "deye_firmware_upgrade.h"
#include "web_footer.h"

#ifdef USE_DEYE_HMI_RECOVERY
#include <sstream>

namespace esphome::deye_firmware_upgrade
{

inline std::string recovery_page(UpgradeSnapshot const &s, std::string const &escaped_filename,
                                 std::string const &escaped_error)
{
	using Phase = HmiRecovery::Phase;
	auto const &job = s.recovery;
	bool const held = job.phase == Phase::HELD;
	std::ostringstream page;
	page << R"(<!doctype html><html lang=en><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">)";
	if(s.active && !held)
		page << R"(<meta http-equiv=refresh content="2;url=/recovery">)";
	page << R"(<title>MCU1 bootloader recovery</title>
<style>
body{font:16px system-ui,sans-serif;max-width:52rem;margin:2rem auto;padding:0 1rem;line-height:1.45}
section{border:1px solid #aaa;border-radius:.5rem;padding:1rem;margin:1rem 0}
.danger{border-color:#b00;background:#fee}code{overflow-wrap:anywhere}
button,input{font:inherit;padding:.45rem;margin:.25rem 0}progress{width:100%}
</style></head><body><h1>MCU1 bootloader recovery</h1>
<section class=danger>Emergency 115200 baud recovery for the 512 KiB HMI bootloader.
Use <a href=/firmware>normal firmware upload</a> while the application works.
Erase runs before data is sent, with no rollback or CRC check in the loader; keep power stable and do not reboot or update the ESP32.</section>)";

	if(!escaped_error.empty())
		page << "<section class=danger role=alert>" << escaped_error << "</section>";

	page << "<section><h2>Status</h2><p><strong>";
	if(job.phase != Phase::IDLE)
		page << (job.restore ? "Restore — " : "Test run — ");
	page << HmiRecovery::phase_name(job.phase) << "</strong>: " << job.message << "</p>";
	if(job.sent != 0)
	{
		page << "<progress max=" << s.image_size << " value=" << job.sent << "></progress><p>"
		     << job.sent << " / " << s.image_size << " bytes sent";
		if(job.reported != 0)
			page << " (loader reported " << job.reported << ")";
		page << "</p>";
	}
	if(s.active && !s.recovery_active)
		page << "<p>Another operation owns the inverter UART or upload slot.</p>";
	page << "<p><a href=/recovery>Refresh</a></p></section>";

	std::string const form = "<form method=post action=/recovery>"
	                         "<input type=hidden name=recovery_token value=\"" +
	                         s.recovery_token +
	                         "\">";
	if(held)
	{
		page
		    << R"(<section class=danger><h2>Modbus polling paused</h2>
<p>The loader may still treat UART traffic as firmware. Confirm MCU1 has reset out of the raw receiver before releasing polling.</p>)"
		    << form
		    << R"(<label>Type <code>RESUME</code>: <input name=confirm required autocomplete=off></label>
<button name=action value=resume>Resume polling</button></form></section>)";
	}
	else if(s.recovery_active && job.cancellable())
	{
		page << "<section>" << form << "<button name=action value=cancel>Disarm</button></form>";
		if(job.phase == Phase::ARMED)
			page << "<p>Hold the physical <strong>Back</strong> key until the HMI resets.</p>";
		page << "</section>";
	}
	else if(!s.active)
	{
		page << R"(<section><h2>Test run</h2>
<p>Listen for up to 30 s, answer <code>NO</code> to the erase prompt, and return to 9600 baud. No image needed.</p>)"
		     << form << "<button name=action value=probe>Arm test run</button></form></section>";

		page << R"(<section><h2>Stage MCU1 image</h2>
<p>Uploads a 1 KiB-aligned MCU1 package (at most 464 KiB) into PSRAM without touching the HMI.</p>
<form method=post enctype=multipart/form-data action=/recovery/upload>
<input type=file name=firmware accept=.bin required>
<button type=submit>Stage image</button></form></section>)";

		if(s.has_verified_image)
		{
			page << "<section><h2>Staged image</h2><dl><dt>File</dt><dd>" << escaped_filename
			     << "</dd><dt>Size</dt><dd>" << s.image_size
			     << " bytes</dd><dt>SHA-256</dt><dd><code>" << s.sha256 << "</code></dd></dl>";
			if(!s.recovery_compatible)
				page << "<p>Recovery requires an MCU1 image (target 1) of at most 464 KiB.</p>";
			page << "</section>";
		}

		if(s.recovery_compatible)
			page
			    << R"(<section class=danger><h2>Erase and restore</h2>
<p>Arming answers <code>YES</code> automatically to the next prompt. Compare the SHA-256 above with your file before arming.</p>)"
			    << form << "<input type=hidden name=sha256 value=\"" << s.sha256
			    << "\"><input type=hidden name=confirmation_token value=\"" << s.confirmation_token
			    << R"("><label>Type <code>ERASE MCU1</code>: <input name=confirm required autocomplete=off></label>
<button name=action value=restore>Arm restore</button></form></section>)";
	}

	page << PAGE_FOOTER;
	return page.str();
}

} // namespace esphome::deye_firmware_upgrade
#endif
