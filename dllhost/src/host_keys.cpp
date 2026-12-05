// The keyboard the locomotives' DLLs read themselves. Some poll keys with
// USER32's GetAsyncKeyState (the MaDaDev er9p.dll its horn on Space,
// Brakes.dll its handles' springs), which answers whatever window has the
// keyboard: the ЭР9П's horn blew with the game minimised (testers
// 2026-11-30). Their imports of it (and of GetKeyState) are pointed here:
// while the game has not got the keyboard (StepRequest::keyboard) no key is
// down; otherwise Windows answers.
#include "host.hpp"

#include <atomic>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace openrts::dllhost {
namespace {

std::atomic<bool> game_keyboard{true};
// The game has had the keyboard at some time. A server's host never has
// (it runs the trains for players elsewhere): no key there at all, not even
// the toggles (2026-11-30: a server on the player's computer, its ЭД9М's
// DLL took the T and L toggles of his typing for presses).
std::atomic<bool> ever_keyboard{false};

SHORT WINAPI guarded_get_async_key_state(const int key) {
    if (!game_keyboard.load(std::memory_order_relaxed)) return 0;
    return ::GetAsyncKeyState(key);
}

SHORT WINAPI guarded_get_key_state(const int key) {
    if (!ever_keyboard.load(std::memory_order_relaxed)) return 0;
    const SHORT state = ::GetKeyState(key);
    // The toggles (Num Lock and the like) stay; only "down" goes.
    return game_keyboard.load(std::memory_order_relaxed) ? state : static_cast<SHORT>(state & 1);
}

// SHELL32's ShellExecuteA / W (2026-11-30): a DLL opening a link or a
// program never does it here. What it asked goes to the game (the log's
// "openrts-open:" lines), which opens it when the player allows it (a
// server never does).
std::mutex shell_mutex;
std::vector<std::wstring> shell_asked;

void shell_note(std::wstring what) {
    std::lock_guard lock(shell_mutex);
    if (shell_asked.size() < 16) shell_asked.push_back(std::move(what));
}

HINSTANCE WINAPI guarded_shell_execute_a(HWND, LPCSTR, const LPCSTR file, LPCSTR, LPCSTR, INT) {
    if (file) {
        const int n = MultiByteToWideChar(CP_ACP, 0, file, -1, nullptr, 0);
        std::wstring wide(n > 0 ? static_cast<std::size_t>(n - 1) : 0, L' ');
        if (n > 1) MultiByteToWideChar(CP_ACP, 0, file, -1, wide.data(), n);
        shell_note(std::move(wide));
    }
    return reinterpret_cast<HINSTANCE>(static_cast<INT_PTR>(42)); // above 32: "done"
}

HINSTANCE WINAPI guarded_shell_execute_w(HWND, LPCWSTR, const LPCWSTR file, LPCWSTR, LPCWSTR, INT) {
    if (file) shell_note(file);
    return reinterpret_cast<HINSTANCE>(static_cast<INT_PTR>(42));
}

bool same_name(const char* a, const char* b) {
    for (; *a && *b; ++a, ++b)
        if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b))) return false;
    return *a == *b;
}

} // namespace

std::wstring take_shell_asked() {
    std::lock_guard lock(shell_mutex);
    std::wstring out;
    for (const auto& what : shell_asked) out += L"openrts-open: " + what + L"\n";
    shell_asked.clear();
    return out;
}

void set_game_keyboard(const bool has) noexcept {
    game_keyboard.store(has, std::memory_order_relaxed);
    if (has) ever_keyboard.store(true, std::memory_order_relaxed);
}

int guard_keyboard(const HMODULE module) {
    if (!module) return 0;
    auto* base = reinterpret_cast<std::uint8_t*>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (directory.VirtualAddress == 0 || directory.Size == 0) return 0;
    int patched = 0;
    for (auto* import = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress); import->Name != 0; ++import) {
        const bool user32 = same_name(reinterpret_cast<const char*>(base + import->Name), "user32.dll");
        const bool shell32 = same_name(reinterpret_cast<const char*>(base + import->Name), "shell32.dll");
        if (!user32 && !shell32) continue;
        // The names from the lookup table (bound or not), the addresses in
        // the address table at the same places.
        const auto names_rva = import->OriginalFirstThunk != 0 ? import->OriginalFirstThunk : import->FirstThunk;
        auto* names = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + names_rva);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->FirstThunk);
        for (; names->u1.AddressOfData != 0; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            const auto* by_name = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            const char* name = reinterpret_cast<const char*>(by_name->Name);
            void* replacement = nullptr;
            if (user32 && std::strcmp(name, "GetAsyncKeyState") == 0) {
                replacement = reinterpret_cast<void*>(&guarded_get_async_key_state);
            } else if (user32 && std::strcmp(name, "GetKeyState") == 0) {
                replacement = reinterpret_cast<void*>(&guarded_get_key_state);
            } else if (shell32 && std::strcmp(name, "ShellExecuteA") == 0) {
                replacement = reinterpret_cast<void*>(&guarded_shell_execute_a);
            } else if (shell32 && std::strcmp(name, "ShellExecuteW") == 0) {
                replacement = reinterpret_cast<void*>(&guarded_shell_execute_w);
            }
            if (!replacement) continue;
            DWORD old = 0;
            if (!VirtualProtect(&slots->u1.Function, sizeof(slots->u1.Function), PAGE_READWRITE, &old)) continue;
            slots->u1.Function = reinterpret_cast<decltype(slots->u1.Function)>(replacement);
            VirtualProtect(&slots->u1.Function, sizeof(slots->u1.Function), old, &old);
            ++patched;
        }
    }
    return patched;
}

} // namespace openrts::dllhost
