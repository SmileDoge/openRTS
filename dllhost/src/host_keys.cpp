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

namespace openrts::dllhost {
namespace {

std::atomic<bool> game_keyboard{true};

SHORT WINAPI guarded_get_async_key_state(const int key) {
    if (!game_keyboard.load(std::memory_order_relaxed)) return 0;
    return ::GetAsyncKeyState(key);
}

SHORT WINAPI guarded_get_key_state(const int key) {
    const SHORT state = ::GetKeyState(key);
    // The toggles (Num Lock and the like) stay; only "down" goes.
    return game_keyboard.load(std::memory_order_relaxed) ? state : static_cast<SHORT>(state & 1);
}

bool same_name(const char* a, const char* b) {
    for (; *a && *b; ++a, ++b)
        if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b))) return false;
    return *a == *b;
}

} // namespace

void set_game_keyboard(const bool has) noexcept {
    game_keyboard.store(has, std::memory_order_relaxed);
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
        if (!same_name(reinterpret_cast<const char*>(base + import->Name), "user32.dll")) continue;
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
            if (std::strcmp(name, "GetAsyncKeyState") == 0) {
                replacement = reinterpret_cast<void*>(&guarded_get_async_key_state);
            } else if (std::strcmp(name, "GetKeyState") == 0) {
                replacement = reinterpret_cast<void*>(&guarded_get_key_state);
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
