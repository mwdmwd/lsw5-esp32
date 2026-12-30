// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "esphome/core/defines.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace esphome::deye_firmware_upgrade
{

inline constexpr std::string_view PAGE_FOOTER =
    R"(<nav><p><a href="/">ESPHome</a> | <a href="/firmware">Firmware</a>)"
    R"( | <a href="/memory">Memory console</a> | <a href="/modbus">Modbus console</a>)"
#ifdef USE_DEYE_UART_TEST
    R"( | <a href="/uart-test">UART test</a>)"
#endif
#ifdef USE_DEYE_HMI_RECOVERY
    R"( | <a href="/recovery">MCU1 recovery</a>)"
#endif
    "</p></nav></body></html>";

// Keep each static page in flash as one response buffer, without a trailing NUL.
template<size_t N>
constexpr auto with_page_footer(char const (&html)[N])
{
	std::array<uint8_t, N - 1 + PAGE_FOOTER.size()> page{};
	size_t i = 0;
	for(char c : std::string_view(html, N - 1))
		page[i++] = c;
	for(char c : PAGE_FOOTER)
		page[i++] = c;
	return page;
}

} // namespace esphome::deye_firmware_upgrade
