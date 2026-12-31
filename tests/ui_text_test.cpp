// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The interface's translation (openrts_text, ui/src/text*.cpp): Russian by
// key, ids kept, English and unknown text passed through, printf formats; the
// Russian texts keep their keys' conversions, and the server's keys all have
// their Russian.
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "../viewer/src/ui_text.hpp"

#include <openrts/anim/schema.hpp>
#include <openrts/assets/import_message.hpp>
#include <openrts/pneumatics/inspect.hpp>

namespace {

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

// A printf format's conversions in order ("%u", "%.0f" -> "f", ...): the
// length modifier and the conversion, flags and widths aside; a % that
// starts no conversion ("100%: ") is text.
std::vector<std::string> conversions(const std::string_view format) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%') continue;
        ++i;
        if (i < format.size() && format[i] == '%') continue;
        while (i < format.size() && std::string_view("-+ #0123456789.*").find(format[i]) != std::string_view::npos) ++i;
        std::string conversion;
        while (i < format.size() && std::string_view("hlzjtL").find(format[i]) != std::string_view::npos) conversion += format[i++];
        if (i >= format.size() || std::string_view("diouxXeEfFgGaAcspn").find(format[i]) == std::string_view::npos) continue;
        conversion += format[i];
        out.push_back(conversion);
    }
    return out;
}

// Letters outside the printf conversions: words to translate.
bool has_words(const std::string_view text) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%') {
            ++i;
            while (i < text.size() && std::string_view("-+ #0123456789.*hlzjtL").find(text[i]) != std::string_view::npos) ++i;
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(text[i]))) return true;
    }
    return false;
}

// The keys of tr("...") and trf("...") in a source file, as the strings
// they are (escapes resolved).
std::vector<std::string> keys_in(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::string> out;
    for (std::size_t at = 0; (at = text.find("tr", at)) != std::string::npos; at += 2) {
        if (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_')) continue;
        std::size_t i = at + 2;
        if (i < text.size() && text[i] == 'f') ++i;
        if (i >= text.size() || text[i] != '(') continue;
        ++i;
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        if (i >= text.size() || text[i] != '"') continue;
        std::string key;
        // Literals side by side are one string ("..." "...").
        while (i < text.size() && text[i] == '"') {
            for (++i; i < text.size() && text[i] != '"'; ++i) {
                if (text[i] != '\\' || i + 1 >= text.size()) {
                    key += text[i];
                    continue;
                }
                const char next = text[++i];
                key += next == 'n' ? '\n' : next == 't' ? '\t' : next;
            }
            ++i;
            while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        }
        out.push_back(key);
    }
    return out;
}

} // namespace

int main() {
    using namespace openrts::viewer;
    set_ui_language(UiLanguage::russian);
    check(std::strcmp(tr("Teleport here"), "Телепортироваться сюда") == 0, "a key gives its Russian text (UTF-8)");
    check(std::strcmp(tr("Track control (Ctrl+Alt+F7)###track_control"), "Трек-контроль (Ctrl+Alt+F7)###track_control") == 0,
          "a window title keeps its ### id");
    check(std::strcmp(tr("Override %s%s##%u"), "Переопределить %s%s##%u") == 0, "a format with an id");
    const char* unknown = "no such text in the table";
    check(tr(unknown) == unknown, "unknown text comes back as it is");
    check(trf("path %s set", "kuban.pat") == "маршрут kuban.pat задан", "trf translates and formats");
    set_ui_language(UiLanguage::english);
    const char* key = "Teleport here";
    check(tr(key) == key, "English: the key itself");
    check(trf("path %s set", "a") == "path a set", "English trf");
    set_ui_language(UiLanguage::russian);
    // The consist search: Cyrillic case and Latin letters for Cyrillic ones.
    const auto finds = [](const char* name, const char* typed) { return search_form(name).find(search_form(typed)) != std::string::npos; };
    check(finds("2ЭС6-114", "2эс6") && finds("2ЭС6-114", "2es6") && finds("2эс6-126 162Б", "2ЭС6-126"), "2ES6 by either case or alphabet");
    check(finds("ВЛ80с-606", "vl80s") && finds("ЧС4т-500", "chs4") && finds("mdd VL80s-606", "vl80"), "VL80s, ChS4t, Latin names");
    check(!finds("2ЭС6-114", "2es5"), "and not another");

    // A long line formatted in full (the server's log lines with lists).
    const std::string many(900, 'x');
    check(trf("other trains stand on the way: %s", many.c_str()).size() > 900, "trf: a line longer than its buffer");

    // Every Russian text keeps its key's printf conversions in their order:
    // trf formats the Russian with the key's arguments.
    for (const auto& [english, russian] : openrts::ui::russian_texts()) {
        if (conversions(english) != conversions(russian))
            check(false, "conversions differ: \"" + std::string(english) + "\" / \"" + std::string(russian) + "\"");
    }

    // Every key the code writes has its Russian text: the server's (its
    // messages and log in Russian, 2026-12-03), the game's (its interface,
    // its log in the console, Ctrl+F2). A "label##id" key needs its label's;
    // a key with no words but its conversions ("%s ×##inc%zu") needs none.
    std::set<std::string_view> known;
    for (const auto& [english, russian] : openrts::ui::russian_texts()) known.insert(english);
    const std::filesystem::path root = OPENRTS_SOURCE_DIR;
    std::size_t missing = 0;
    for (const char* folder : {"server/src", "viewer/src", "ui/src", "platform/src", "renderer/src", "audio/src", "trainplugin/src", "editor/src", "project/src", "mcp/src", "diagram/src", "mods/src",
                               "dispatch/src", "arm/src", "signalling/src", "signalling/sim", "signalling/route", "timetables/src", "tape/src", "tools/tape-view/src", "graph/src", "anim/src"}) {
        for (const auto& entry : std::filesystem::directory_iterator(root / folder)) {
            if (entry.path().extension() != ".cpp") continue;
            for (const auto& written : keys_in(entry.path())) {
                const auto hashes = written.find("##");
                const std::string label = hashes == std::string::npos || hashes == 0 ? written : written.substr(0, hashes);
                if (!has_words(label) || known.contains(written) || known.contains(label)) continue;
                check(false, "no Russian for \"" + written + "\" (" + entry.path().filename().string() + ")");
                ++missing;
            }
        }
    }
    if (missing > 0) std::cerr << missing << " keys with no Russian\n";

    // The pneumatics inspector's parts (their names pass through tr() as
    // variables, so the scan above does not see them), each once; a
    // chamber's "SHORT: description" in Russian too.
    std::set<std::string_view> parts;
    for (const char* name : openrts::pneumatics::part_names()) {
        check(parts.insert(name).second, "a part's name twice: " + std::string(name));
        check(known.contains(name), "no Russian for the part \"" + std::string(name) + "\"");
        const std::string_view english(name);
        const std::string_view russian(openrts::ui::tr(name));
        if (english.find(": ") != std::string_view::npos && russian.find(": ") == std::string_view::npos && known.contains(name))
            check(false, "the part's Russian lost its short name: " + std::string(name));
    }

    // What a model's importer says (its texts pass through tr() as
    // variables too): each once, each in Russian.
    std::set<std::string_view> said;
    for (int i = 0; i < static_cast<int>(openrts::assets::ImportText::count); ++i) {
        const std::string_view text = openrts::assets::import_text(static_cast<openrts::assets::ImportText>(i));
        check(!text.empty() && said.insert(text).second, "an import text empty or twice: " + std::string(text));
        check(known.contains(text), "no Russian for the import text \"" + std::string(text) + "\"");
    }

    // The kinds of an animation graph, for an editor's lists and forms
    // (labels pass through tr() as variables too).
    const auto labelled = [&](const std::string& label) {
        if (!label.empty()) check(known.contains(label), "no Russian for the graph's label \"" + label + "\"");
    };
    const auto properties = [&](const auto& self, const std::vector<openrts::graph::PropertyType>& all) -> void {
        for (const auto& p : all) {
            labelled(p.label);
            for (const auto& [_, label] : p.choices) labelled(label);
            self(self, p.fields);
        }
    };
    const auto& schema = openrts::anim::graph_schema();
    labelled(schema.label);
    properties(properties, schema.properties);
    const auto kind = [&](const openrts::graph::NodeKind& node) {
        labelled(node.label);
        labelled(node.group);
        properties(properties, node.properties);
        properties(properties, node.child_properties);
        if (node.links) {
            labelled(node.links->label);
            properties(properties, node.links->properties);
        }
    };
    kind(schema.top);
    for (const auto& node : schema.nodes) kind(node);

    if (failures == 0) std::cout << "ui text: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
