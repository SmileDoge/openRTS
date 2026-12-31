// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The system's file and folder dialogs (viewer/src/file_dialog.hpp) opened
// from the thread of a window where COM already runs multi-threaded, as the
// sound's library leaves it (a tester, 2026-12-29: "Browse..." of the map
// editor stopped the game for good). The dialogs are on a desktop of the
// test's own: a second process started there, so that neither the user's
// screen nor the mouse is touched.
#include <iostream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>

#include "file_dialog.hpp"

namespace {

int failures = 0;
void check(const bool condition, const std::string& what) {
    if (condition) return;
    ++failures;
    std::cout << "FAIL: " << what << std::endl;
}

using Clock = std::chrono::steady_clock;

constexpr int no_desktop = 77; // CTest's SKIP_RETURN_CODE
constexpr int stuck = 3;

std::atomic<int> closed{0};

// The dialogs of this process that are open: closed with IDCANCEL, as the
// player's "Cancel" does.
BOOL CALLBACK cancel(const HWND window, LPARAM) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    wchar_t name[64]{};
    GetClassNameW(window, name, 64);
    if (process == GetCurrentProcessId() && std::wstring_view(name) == L"#32770" && IsWindowVisible(window)) {
        ++closed;
        PostMessageW(window, WM_COMMAND, IDCANCEL, 0);
    }
    return TRUE;
}

// On the test's desktop: the three dialogs, each to open and to come back.
int inside(const bool multithreaded) {
    if (multithreaded) check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)), "COM multi-threaded");
    WNDCLASSW type{};
    type.lpfnWndProc = DefWindowProcW;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"openRTS file dialog test";
    RegisterClassW(&type);
    const HWND window = CreateWindowExW(0, type.lpszClassName, L"openRTS", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 900, 600, nullptr, nullptr, type.hInstance, nullptr);
    check(window != nullptr, "the window");
    SetActiveWindow(window);

    std::atomic<bool> done{false};
    std::atomic<int> step{0};
    std::thread hand([&] {
        auto from = Clock::now();
        int now = 0;
        while (!done) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            if (step != now) {
                now = step;
                from = Clock::now();
            }
            EnumWindows(cancel, 0);
            if (Clock::now() - from > std::chrono::seconds(15)) {
                std::cout << "FAIL: the dialog " << now << " does not come back in 15 s; dialogs seen: " << closed << std::endl;
                std::_Exit(stuck);
            }
        }
    });
    const auto temp = std::filesystem::temp_directory_path();
    using namespace openrts::viewer;
    const auto opened = [&](const char* what) {
        check(closed > 0, std::string(what) + ": opened");
        check(IsWindowEnabled(window) != FALSE, std::string(what) + ": the window takes the mouse again");
        closed = 0;
        ++step;
    };
    check(!open_folder_dialog(temp, L"Folder"), "a folder: cancelled, none");
    opened("the folder's dialog");
    check(!open_file_dialog(temp, L"Consists (*.con)", L"*.con"), "a file: cancelled, none");
    opened("the file's dialog");
    check(open_files_dialog({}, L"Models", L"*.gltf;*.obj").empty(), "files: cancelled, none");
    opened("the files' dialog");
    done = true;
    hand.join();
    DestroyWindow(window);
    return failures == 0 ? 0 : 1;
}

int on_desktop(const std::wstring& name, const wchar_t* how) {
    wchar_t self[MAX_PATH * 4]{};
    GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
    std::wstring command = L"\"" + std::wstring(self) + L"\" " + how;
    std::wstring desktop = name;
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    start.lpDesktop = desktop.data();
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    start.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    start.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &start, &process)) return no_desktop;
    if (WaitForSingleObject(process.hProcess, 90'000) != WAIT_OBJECT_0) TerminateProcess(process.hProcess, stuck);
    DWORD code = 1;
    WaitForSingleObject(process.hProcess, 5'000);
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<int>(code);
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1) return inside(std::string_view(argv[1]) == "--multithreaded");
    const std::wstring name = L"openRTS file dialog test " + std::to_wstring(GetCurrentProcessId());
    const HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) {
        std::cout << "no desktop of the test's own here: skipped\n";
        return no_desktop;
    }
    int plain = 0;
    std::thread first([&] { plain = on_desktop(name, L"--plain"); });
    const int multithreaded = on_desktop(name, L"--multithreaded");
    first.join();
    CloseDesktop(desktop);
    if (plain == no_desktop || multithreaded == no_desktop) return no_desktop;
    check(plain == 0, "COM not begun: " + std::to_string(plain));
    check(multithreaded == 0, "COM multi-threaded: " + std::to_string(multithreaded));
    if (failures == 0) std::cout << "file dialog: ok\n";
    return failures == 0 ? 0 : 1;
}

#else
int main() {
    std::cout << "file dialog: Windows only\n";
    return 0;
}
#endif
