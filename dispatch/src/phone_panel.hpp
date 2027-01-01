// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// What the windows of the selector and the radio are drawn of: a dark
// housing, a display, keys with caps and lamps. A look of openRTS's own.

#include <openrts/dispatch/console.hpp>
#include <openrts/dispatch/phone_desk.hpp>

#include <string>
#include <vector>

#include <imgui.h>

namespace openrts::dispatch {

// The housing round what is drawn between the two, as wide as the room (or `width`), as high as it needs.
void begin_housing(const char* id, float width = 0.0f);
void end_housing();

struct DisplayLine {
    std::string text;
    bool strong = false;
};
// The display: its lines wrap; the same height with fewer of them (`least` lines).
void phone_display(const Fonts& fonts, const std::vector<DisplayLine>& lines, int least);

enum class Cap { plain, blue, red };
enum class Lamp { none, off, green, amber, blinking };
struct PhoneKey {
    std::string label;
    std::string sub; // under it, smaller
    Cap cap = Cap::plain;
    Lamp lamp = Lamp::none;
    bool enabled = true;
    bool down = false; // drawn pressed: held by its key, chosen
};
struct KeyState {
    bool pressed = false; // let go over it
    bool held = false;
};
// A key at the cursor; its texts wrap within `width` (0: the room), it grows with them. A plain one is a line's: a
// small cap with its lamp and a plate beside it; a blue or red one is coloured whole.
KeyState phone_key(const char* id, const PhoneKey& key, const Fonts& fonts, float width, float least_height, double time);

// The red plate of a microphone that is on with no button held.
void microphone_plate(const Fonts& fonts, const std::string& to, float level, float width);
// «Клавиша: F12», its button that chooses another one, and the one that takes it off.
void talk_key_row(TalkBoard& board, TalkBoard::Button button);

} // namespace openrts::dispatch
