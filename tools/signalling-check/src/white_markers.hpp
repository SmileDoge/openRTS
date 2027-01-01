// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <openrts/signalling/infrastructure.hpp>

#include <string>

namespace openrts::tools {

// --white-markers: the stations' tracks the map's markers «always white» leave without a code (Section::white), and the
// train routes with such a marker in the throat; `list`: each of them.
void white_markers_report(const signalling::Infrastructure& in, std::size_t taken, const std::string& route, bool list);

} // namespace openrts::tools
