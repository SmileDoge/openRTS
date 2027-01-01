// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#include <openrts/net/wagon_number.hpp>

#include <cstdio>

namespace openrts::net {

std::uint32_t wagon_check_figure(std::uint32_t first_seven) noexcept {
    std::uint32_t sum = 0;
    for (int place = 0; place < 7; ++place) { // from the seventh back to the first
        const std::uint32_t product = first_seven % 10 * (place % 2 == 0 ? 2 : 1);
        sum += product / 10 + product % 10;
        first_seven /= 10;
    }
    return (10 - sum % 10) % 10;
}

bool wagon_number_ok(const std::uint32_t number) noexcept {
    return number != 0 && number < wagon_number_end && wagon_check_figure(number / 10) == number % 10;
}

std::string wagon_number_text(const std::uint32_t number) {
    if (number == 0 || number >= wagon_number_end) return {};
    char text[16];
    std::snprintf(text, sizeof text, "%08u", static_cast<unsigned>(number));
    return text;
}

std::uint32_t wagon_number_from(const std::string_view text) noexcept {
    if (text.size() != 8) return 0;
    std::uint32_t number = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return 0;
        number = number * 10 + static_cast<std::uint32_t>(c - '0');
    }
    return number;
}

} // namespace openrts::net
