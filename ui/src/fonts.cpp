// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#include <openrts/ui/fonts.hpp>

#include <openrts/core/system_fonts.hpp>
#include <openrts/ui/text.hpp>

#include <initializer_list>
#include <iostream>

#include <imgui.h>

namespace openrts::ui {

using core::system_font_file;
using core::system_font_files;

// A system monospace font with Cyrillic (content names are often Russian),
// else a proportional one with Cyrillic; ImGui's built-in font, Latin only,
// when none is found (said in the log).
void load_fonts() {
    auto& io = ImGui::GetIO();
    static const ImWchar ranges[] = {
        0x0020, 0x00FF, // Latin + Latin-1
        0x0400, 0x052F, // Cyrillic + supplement
        0x2010, 0x205E, // punctuation (dashes, quotes, ellipsis)
        0x2116, 0x2116, // numero sign
        0x2190, 0x2193, // arrows (→ in the texts: Esc → «Игроки»)
        0x2212, 0x2212, // minus sign (a switch in «−»)
        0,
    };
    // Monospace first (Consolas: by its usual file, then by its family under
    // any file name), else a proportional one with Cyrillic.
    bool loaded = false;
    for (const auto& file :
         system_font_files({"consola.ttf", "Consolas", "lucon.ttf", "Lucida Console", "cour.ttf", "Courier New", "DejaVuSansMono.ttf",
                            "segoeui.ttf", "Segoe UI", "tahoma.ttf", "Tahoma", "arial.ttf", "Arial", "verdana.ttf", "Verdana", "DejaVuSans.ttf"})) {
        if (io.Fonts->AddFontFromFileTTF(file.c_str(), 15.0f, nullptr, ranges)) {
            loaded = true;
            std::cout << trf("fonts: the interface's font is %s", file.c_str()) << std::endl;
            break;
        }
    }
    if (!loaded) {
        io.Fonts->AddFontDefault();
        std::cout << tr("fonts: no system font with Cyrillic found (Consolas, Segoe UI, Arial...); Russian letters show as question marks")
                  << std::endl;
    }
    if (const auto file = system_font_file({"consolab.ttf", "Consolas Bold", "courbd.ttf", "Courier New Bold", "DejaVuSansMono-Bold.ttf"});
        loaded && file) {
        if (auto* font = io.Fonts->AddFontFromFileTTF(file->c_str(), 15.0f, nullptr, ranges)) bold_font() = font;
    }
    // Map labels (Track control station names; RTS: Arial 16, here a little
    // larger for today's screens).
    if (const auto file = system_font_file({"arial.ttf", "Arial", "segoeui.ttf", "Segoe UI", "DejaVuSans.ttf"})) {
        if (auto* font = io.Fonts->AddFontFromFileTTF(file->c_str(), 20.0f, nullptr, ranges)) map_label_font() = font;
    }
    // The start menu's title and large button (Segoe UI Semibold).
    if (const auto file =
            system_font_file({"seguisb.ttf", "Segoe UI Semibold", "segoeui.ttf", "Segoe UI", "arial.ttf", "Arial", "DejaVuSans.ttf"})) {
        title_font() = io.Fonts->AddFontFromFileTTF(file->c_str(), 34.0f, nullptr, ranges);
        large_font() = io.Fonts->AddFontFromFileTTF(file->c_str(), 21.0f, nullptr, ranges);
    }
}

} // namespace openrts::ui
