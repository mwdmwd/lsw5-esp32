// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "deye_firmware_upgrade.h"
#include "web_footer.h"

#include <iomanip>
#include <sstream>

namespace esphome::deye_firmware_upgrade
{

inline constexpr char UPGRADE_PATH[] = "/firmware";
inline constexpr char UPLOAD_PATH[] = "/firmware/upload";
inline constexpr char START_PATH[] = "/firmware/start";
inline constexpr char CLEAR_PATH[] = "/firmware/clear";

inline char const *target_name(uint8_t target)
{
	switch(target)
	{
		case 1:
			return "MCU1 (HMI)";
		case 2:
			return "MCU2 (DSP)";
		default:
			return "unknown";
	}
}

inline std::string firmware_page(UpgradeSnapshot const &status)
{
	std::string const sha256 = html_escape(status.sha256);
	std::ostringstream page;
	page << R"(<!doctype html><html lang=en><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">)";
	if(status.active)
		page << "<meta http-equiv=refresh content=\"2;url=" << UPGRADE_PATH << "\">";
	page << R"(<title>Inverter firmware upgrade</title>
<style>
body{font:16px system-ui,sans-serif;max-width:52rem;margin:2rem auto;padding:0 1rem;line-height:1.45}
section{border:1px solid #aaa;border-radius:.5rem;padding:1rem;margin:1rem 0}
.danger{border-color:#b00;background:#fee}code{overflow-wrap:anywhere}
button,input{font:inherit;padding:.45rem;margin:.25rem 0}progress{width:100%}
</style></head><body><h1>Inverter firmware upgrade</h1>
<section class=danger>Use firmware for the exact inverter model and processor.
Keep power stable and do not reboot or update the ESP32 during transfer.
A wrong image or interrupted update can leave the inverter unbootable.</section>)";

	page << "<section><h2>Status</h2><p><strong>" << html_escape(status.state_name)
	     << "</strong>: " << html_escape(status.message) << "</p>";
#ifdef USE_DEYE_HMI_RECOVERY
	if(status.recovery_active)
		page << "<p>MCU1 recovery owns the logger UART. See "
		        "<a href=/recovery>MCU1 recovery</a>.</p>";
#endif
	if(status.total_blocks != 0)
		page << "<progress max=" << status.total_blocks << " value=" << status.acknowledged_blocks
		     << "></progress><p>" << status.acknowledged_blocks << " / " << status.total_blocks
		     << " blocks</p>";
	page << "</section>";

	if(status.has_verified_image)
	{
		page << "<section><h2>Verified image</h2><dl><dt>Target</dt><dd>"
		     << target_name(status.target) << "</dd><dt>File</dt><dd>"
		     << html_escape(status.filename) << "</dd><dt>Image / payload size</dt><dd>"
		     << status.image_size << " / " << status.payload_size
		     << " bytes</dd><dt>Selectors</dt><dd><code>" << std::hex << std::setfill('0');
		for(uint8_t selector : status.selectors)
			page << std::setw(2) << static_cast<unsigned>(selector);
		page << "</code></dd><dt>Payload CRC32</dt><dd><code>" << std::setw(8) << status.crc32
		     << "</code></dd><dt>SHA-256</dt><dd><code>" << sha256 << "</code></dd></dl></section>"
		     << std::dec;
	}

	if(!status.active)
	{
		page << "<section><h2>Stage a Deye image</h2><p>Uploading verifies the file in PSRAM. "
		        "It does not start an inverter update. Maximum file size: "
		     << status.max_firmware_size << " bytes.</p>";
		for(uint8_t target : { 1, 2 })
			page << "<form method=post enctype=multipart/form-data action=\"" << UPLOAD_PATH
			     << "?target=" << static_cast<unsigned>(target) << "\"><label>"
			     << target_name(target)
			     << ": <input type=file name=firmware accept=.bin required>"
			        "</label> <button type=submit>Stage image</button></form>";
		page << "</section>";
	}

	// Both forms carry the staging/attempt token, so an old page cannot act on
	// identical bytes staged for another processor or replay a previous start.
	std::string const identity = "<input type=hidden name=sha256 value=\"" +
	                             sha256 +
	                             "\"><input type=hidden name=confirmation_token value=\"" +
	                             html_escape(status.confirmation_token) +
	                             "\">";
	if(status.has_verified_image && !status.active && status.state != UpgradeState::COMPLETE)
	{
		page << "<section class=danger><h2>Confirm transfer</h2>";
		if(status.state == UpgradeState::ERROR)
			page << "<p>The previous transfer failed. Restore the target to a known state "
			        "using its service procedure before retrying.</p>";
		page << "<p>Compare the SHA-256 with your source file, then click Start.</p>"
		     << "<form method=post action=\"" << START_PATH << "\">" << identity
		     << R"(<button type=submit>Start inverter transfer</button></form></section>)";
	}
	if(status.has_verified_image && !status.active)
		page << "<form method=post action=\"" << CLEAR_PATH << "\">" << identity
		     << "<button type=submit>Discard staged image</button></form>";
	page << PAGE_FOOTER;
	return page.str();
}

} // namespace esphome::deye_firmware_upgrade
