// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The tests made of cases (include/openrts/signalling/signal_test.hpp): each file is a piece of a line,
// what came to it, one signal at the end of it and what it has to show there. Only that signal is checked.
//
//   openrts_signalling_case_test
//       those of the repository, tests/data/signalling/cases: situations of the learning station
//   openrts_signalling_case_test <folder>
//       a developer's own, made of the installed routes' cases (openrts-arm, a case looked at). They are
//       other people's maps and stay out of the repository. No such folder, or none given: skipped.
//       The environment's OPENRTS_SIGNAL_CASES goes before the folder given.

#include <openrts/core/core.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/case_file.hpp>
#include <openrts/signalling/signal_test.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace openrts;
using namespace openrts::signalling;

constexpr int skipped = 77; // ctest's SKIP_RETURN_CODE

[[nodiscard]] std::string utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}
[[nodiscard]] std::string read_file(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
[[nodiscard]] fs::path own_folder(const char* given) {
#if defined(_WIN32)
    wchar_t* value = nullptr;
    std::size_t length = 0;
    fs::path named;
    if (_wdupenv_s(&value, &length, L"OPENRTS_SIGNAL_CASES") == 0 && value) named = value;
    std::free(value);
    if (!named.empty()) return named;
#else
    if (const char* value = std::getenv("OPENRTS_SIGNAL_CASES"); value && *value) return value;
#endif
    const std::string text = given;
    return fs::path(std::u8string(text.begin(), text.end()));
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    ui::set_ui_language(ui::UiLanguage::russian);
    const bool own = argc >= 2;
    const auto folder = own ? own_folder(argv[1]) : fs::path(OPENRTS_SOURCE_DIR) / "tests" / "data" / "signalling" / "cases";
    std::error_code ec;
    std::vector<fs::path> files;
    if (!folder.empty())
        for (const auto& entry : fs::directory_iterator(folder, ec))
            if (entry.path().extension() == ".json5") files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        if (!own) {
            std::fprintf(stderr, "FAIL: no tests in %s\n", utf8(folder).c_str());
            return 1;
        }
        if (folder.empty()) std::printf("signalling cases: no folder of a developer's own tests is given (OPENRTS_SIGNAL_CASES), skipped\n");
        else std::printf("signalling cases: no tests in %s, skipped\n", utf8(folder).c_str());
        return skipped;
    }
    int failures = 0;
    for (const auto& file : files) {
        const auto name = utf8(file.filename());
        SignalTest test;
        if (const auto error = read_signal_test(read_file(file), test); !error.empty()) {
            std::fprintf(stderr, "FAIL: %s: %s\n", name.c_str(), error.c_str());
            ++failures;
            continue;
        }
        const auto shown = run_signal_test(test);
        const std::string about = name + ": " + test.station + ", " + test.name + ", " + test.time;
        if (shown == test.expected) {
            std::printf("%s: %s\n", about.c_str(), aspect_text(shown).c_str());
            continue;
        }
        ++failures;
        std::fprintf(stderr, "FAIL: %s: expected %s (%s), shown %s; when the test was made (rules %d) it showed %s\n", about.c_str(), aspect_text(test.expected).c_str(),
                     test.grounds.c_str(), aspect_text(shown).c_str(), test.rules, aspect_text(test.shown).c_str());
    }
    if (failures == 0) std::printf("signalling cases: %zu tests passed\n", files.size());
    return failures == 0 ? 0 : 1;
}
