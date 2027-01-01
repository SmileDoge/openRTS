// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// A wagon's own number (docs/server.md, "The cars' index"): eight figures the
// server gives a car once, for good, kept with it through couplings, cuts,
// saved placements and the server's runs; not the number its files draw on it,
// which all cars of a model share. The first figure is the car's kind, the
// last the check one. As a number, for a passenger car's begins with 0; 0: none.

#include <cstdint>
#include <string>
#include <string_view>

namespace openrts::net {

inline constexpr std::uint32_t wagon_number_end = 100000000; // the first that is no wagon's

// The check figure of the seven before it: they are multiplied by 2, 1, 2, 1,
// 2, 1, 2, the figures of the products added up, and it makes the sum a whole
// number of tens.
[[nodiscard]] std::uint32_t wagon_check_figure(std::uint32_t first_seven) noexcept;
// Eight figures, the last as it should be.
[[nodiscard]] bool wagon_number_ok(std::uint32_t number) noexcept;
// "61234567", "05123456"; 0 and what is none: empty.
[[nodiscard]] std::string wagon_number_text(std::uint32_t number);
// Back: eight figures and nothing else, whatever the check one (a host may
// write a real car's into his placement); 0: no number.
[[nodiscard]] std::uint32_t wagon_number_from(std::string_view text) noexcept;

} // namespace openrts::net
