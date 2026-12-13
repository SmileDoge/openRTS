// The 11 host functions a legacy DLL looks up in InitRTSLibrary with
// GetProcAddress(module, "_RTS...") (docs/reverse/train-dll.md section 7).
// exports.def gives them the exact underscored names rts1.exe exports.
// After them openRTS's own extension (include/openrts/dllhost/openrts_ts.h),
// which rts1.exe lacks.

#include "host.hpp"

#include <string>

using namespace openrts::dllhost;

namespace {

Host* host() { return Host::current(); }
const Module* caller(void* dll) { return host() ? host()->module_of(dll) : nullptr; }

// UTF-16 (wchar_t of Windows) to UTF-8; a lone surrogate becomes U+FFFD.
std::string utf8_of(const wchar_t* text) {
    std::string out;
    if (!text) return out;
    for (const wchar_t* p = text; *p; ++p) {
        std::uint32_t c = static_cast<std::uint16_t>(*p);
        if (c >= 0xD800 && c < 0xDC00 && p[1] >= 0xDC00 && p[1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<std::uint16_t>(p[1]) - 0xDC00);
            ++p;
        } else if (c >= 0xD800 && c < 0xE000) {
            c = 0xFFFD;
        }
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
        if (out.size() > 4096) break;
    }
    return out;
}

} // namespace

extern "C" {

// --- openRTS's extension (openrts_ts.h) --------------------------------------

int __cdecl OpenRTS_ExtensionVersion() { return 1; }

int __cdecl OpenRTS_SetDisplayText(const void* loco, int scope, const char* display, const char* variable, const char* utf8) {
    if (!host() || !display || !variable) return 0;
    return host()->set_display_variable(loco, scope, display, variable, utf8 ? utf8 : "", 0.0, false);
}

int __cdecl OpenRTS_SetDisplayTextW(const void* loco, int scope, const wchar_t* display, const wchar_t* variable, const wchar_t* text) {
    if (!host() || !display || !variable) return 0;
    return host()->set_display_variable(loco, scope, utf8_of(display), utf8_of(variable), utf8_of(text), 0.0, false);
}

int __cdecl OpenRTS_SetDisplayNumber(const void* loco, int scope, const char* display, const char* variable, double value) {
    if (!host() || !display || !variable) return 0;
    return host()->set_display_variable(loco, scope, display, variable, {}, value, true);
}

// --- RTS's own ----------------------------------------------------------------

int __cdecl RTSGetInteger(const abi::Locomotive* loco, unsigned code, int index) {
    return host() ? host()->get_integer(loco, code, index) : 0;
}

int __cdecl RTSSetIntegerG(const abi::Locomotive* loco, unsigned code, int value) {
    return host() ? host()->set_integer(loco, code, value) : 0;
}

void* __cdecl RTSGetLocoObject(void* dll, const abi::Locomotive* loco, int code, int index, int sub) {
    return host() ? host()->loco_object(caller(dll), loco, code, index, sub) : nullptr;
}

void* __cdecl RTSGetLocoObjectByName(void* dll, const abi::Locomotive* loco, int code, const wchar_t* name, int sub) {
    return host() ? host()->loco_object_by_name(caller(dll), loco, code, name, sub) : nullptr;
}

void* __cdecl RTSGetCabObject(void* dll, const abi::Cabin* cab, int code, int index, int sub) {
    return host() ? host()->cab_object(caller(dll), cab, code, index, sub) : nullptr;
}

void* __cdecl RTSGetCabObjectByName(void* dll, const abi::Cabin* cab, int code, const wchar_t* name, int sub) {
    return host() ? host()->cab_object_by_name(caller(dll), cab, code, name, sub) : nullptr;
}

// RTSGetObject / ByName: `where` is RTSOAL_* (1 loco, 2 cabin, 4 aux library).
void* __cdecl RTSGetObject(void* dll, const void* obj, short where, int code, int index, int sub) {
    if (!host()) return nullptr;
    switch (where) {
    case abi::at_loco: return host()->loco_object(caller(dll), static_cast<const abi::Locomotive*>(obj), code, index, sub);
    case abi::at_cabin: return host()->cab_object(caller(dll), static_cast<const abi::Cabin*>(obj), code, index, sub);
    case abi::at_auxlib: return host()->aux_object(static_cast<const abi::AuxLibrary*>(obj), code, index, sub);
    default: return nullptr;
    }
}

void* __cdecl RTSGetObjectByName(void* dll, const void* obj, short where, int code, const wchar_t* name, int sub) {
    if (!host()) return nullptr;
    switch (where) {
    case abi::at_loco: return host()->loco_object_by_name(caller(dll), static_cast<const abi::Locomotive*>(obj), code, name, sub);
    case abi::at_cabin: return host()->cab_object_by_name(caller(dll), static_cast<const abi::Cabin*>(obj), code, name, sub);
    case abi::at_auxlib: return host()->aux_object_by_name(static_cast<const abi::AuxLibrary*>(obj), code, name, sub);
    default: return nullptr;
    }
}

int __cdecl RTSGetTrackItems(void* dll, const abi::Locomotive* loco, unsigned code, float distance,
                             abi::TrackItemsItem*& items, unsigned& count) {
    (void)dll;
    if (!host()) {
        items = nullptr;
        count = 0;
        return 0;
    }
    std::uint32_t n = 0;
    const int r = host()->track_items(loco, code, distance, items, n);
    count = n;
    return r;
}

// RTSGetNamedInteger(sms, RTS_TRIGGERID, name): the script's
// NamedTriggersTable, the name compared without case (RTS 0x4394F4); 0 for
// any other code or an unknown name.
int __cdecl RTSGetNamedInteger(const void* obj, unsigned code, wchar_t* name) {
    if (!host() || code != 5) return 0;
    return host()->named_integer(obj, name);
}

// RTSIsSMSTriggerOn: whether the trigger pair with this On code is on (RTS
// 0x439548; host.cpp).
int __cdecl RTSIsSMSTriggerOn(const abi::SMSObject* sound, unsigned short trigger) {
    if (!host()) return -3;
    return host()->trigger_on(sound, trigger);
}

} // extern "C"
