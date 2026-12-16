#pragma once
#include "viewer_state.hpp"
#include <array>
#include <string>
#include <string_view>

namespace openrts::viewer::cab_keys {
enum Action { horn, whistle, left, right, sand, vigilance, headlight, dim, bright, cab_light, desk_light,
              gauges, wiper, door_left, door_right, radio, compressor, fans, heating, corridor, count };
inline constexpr const char* names[] = {"Тифон", "Свисток", "Левый буферный фонарь", "Правый буферный фонарь",
    "Песок", "Рукоятка бдительности", "Прожектор", "Прожектор тускло", "Прожектор ярко", "Освещение кабины",
    "Освещение пульта", "Освещение приборов", "Стеклоочиститель", "Двери слева", "Двери справа", "Радиостанция",
    "Компрессор", "Вентиляторы", "Отопление поезда", "Освещение коридора"};
inline constexpr const char* ids[] = {"horn","whistle","left","right","sand","vigilance","headlight","dim","bright",
    "cab_light","desk_light","gauges","wiper","door_left","door_right","radio","compressor","fans","heating","corridor"};
static_assert(std::size(names) == count && std::size(ids) == count);
inline std::string_view standard(int i) {
    switch (i) {
    case horn: return "Space";
    case whistle: return "B";
    case sand: return "X";
    case vigilance: return "M";
    case door_left: return "Y";
    case door_right: return "U";
    default: return {};
    }
}
struct Setting { std::string key; bool remote = false; };
inline std::string prefix(int i) { return std::string("cab_bind_") + ids[i]; }
struct Profile {
    bool all = remembered("cab_remote_all") == "1";
    bool outside = remembered("cab_keys_outside") != "0";
    std::array<Setting, count> actions{};
    Profile() {
        for (int i = 0; i < count; ++i) {
            actions[i].key = remembered(prefix(i)).value_or("");
            actions[i].remote = remembered(prefix(i) + "_remote") == "1";
        }
    }
    bool used(std::string_view key) const {
        for (const auto& a : actions) if (a.key == key) return true;
        return false;
    }
    bool allowed_outside(Action action) const {
        return outside && action != count && (all || actions[action].remote || !actions[action].key.empty());
    }
};
inline Profile& profile() { static Profile p; return p; }

// Cab IDs differ across rolling stock. Match the UTF-8 labels, including
// the short БФ labels on the ЭП20. Leave unknown switches untouched.
inline Action identify(std::string_view hint) {
    while (!hint.empty() && hint.back() == ' ') hint.remove_suffix(1);
    while (!hint.empty() && hint.front() == ' ') hint.remove_prefix(1);
    for (int i = headlight; i < count; ++i)
        if (hint == names[i]) return static_cast<Action>(i);
    if (hint == "Стеклоочиститель маш." || hint == "Стеклоочиститель машиниста") return wiper;
    if (hint == "Двери левые" || hint == "Управление левыми дверьми: машинист") return door_left;
    if (hint == "Двери правые" || hint == "Управление правыми дверьми: машинист") return door_right;
    if (hint == "Компрессоры") return compressor;
    if (hint == "Радиосвязь") return radio;
    const auto has = [&](std::string_view s) { return hint.find(s) != hint.npos; };
    if (has("ифон") || has("ТИФОН") || hint == "Horn") return horn;
    if (has("висток") || has("СВИСТОК") || hint == "Whistle") return whistle;
    if (has("уферн") || has("БУФЕРН") || has("БФ") || has("бф")) {
        if (has("лев") || has("Лев") || has("ЛЕВ")) return left;
        if (has("прав") || has("Прав") || has("ПРАВ")) return right;
    }
    if (hint == "Песок" || hint == "Песочница" || hint == "Sand") return sand;
    if (hint == "РБ" || hint == "Рукоятка бдительности" || hint == "Бдительность" ||
        hint == "Кнопка бдительности" || hint == "Бдительность АЛСН") return vigilance;
    return count;
}
} // namespace openrts::viewer::cab_keys
