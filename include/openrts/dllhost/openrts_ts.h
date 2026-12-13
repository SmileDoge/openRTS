/*
 * openRTS's extension of the RTS locomotive DLL interface (ts.h).
 *
 * A DLL finds these functions as it finds RTS's own host functions: with
 * GetProcAddress on the program's module (the program the DLL is loaded
 * into: openRTS's DLL host). rts1.exe has none of them, so a DLL that checks
 * for NULL runs in RTS as before and shows its displays only in openRTS.
 *
 * The displays are documents in RML and RCSS (RmlUi) that a shape names in
 * its `<shape>.s.openrts` (Display ( ... )): a destination board on the body, a
 * screen in the cab. A DLL sets their variables ("Value" in the shape's
 * file); the document shows them through data bindings ({{Destination}}).
 * docs/train-displays.md.
 *
 * This header is self-contained (C or C++, x86 or x64) and may be copied
 * into a DLL's sources.
 */
#ifndef OPENRTS_TS_H
#define OPENRTS_TS_H

#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The extension's version (OpenRTS_ExtensionVersion's answer). */
#define OPENRTS_TS_EXTENSION 1

/* Which displays a value is for. */
#define OPENRTS_DISPLAY_CAR 0   /* the displays of the calling DLL's car: its body and its cab */
#define OPENRTS_DISPLAY_TRAIN 1 /* the displays of every car of its train (a destination on all of them) */

/*
 * Each function takes the Locomotive the DLL was given (Init, Run), the
 * scope (OPENRTS_DISPLAY_*), the display's name as its Display ( "name" )
 * gives it (case not minded) and the variable's name (case minded, as in
 * the document). A value is kept till it is set again, also before the
 * display is first drawn. They answer 1 when taken, 0 when not (an unknown
 * locomotive, a name missing).
 */
typedef int(__cdecl* OpenRTS_ExtensionVersion_t)(void);
/* A text in UTF-8. */
typedef int(__cdecl* OpenRTS_SetDisplayText_t)(const void* loco, int scope, const char* display, const char* variable,
                                               const char* utf8);
/* A text in UTF-16 (wchar_t of Windows), as RTS's own names are. */
typedef int(__cdecl* OpenRTS_SetDisplayTextW_t)(const void* loco, int scope, const wchar_t* display, const wchar_t* variable,
                                                const wchar_t* text);
/* A number. */
typedef int(__cdecl* OpenRTS_SetDisplayNumber_t)(const void* loco, int scope, const char* display, const char* variable, double value);

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

typedef struct OpenRTS_TS {
    OpenRTS_ExtensionVersion_t ExtensionVersion;
    OpenRTS_SetDisplayText_t SetDisplayText;
    OpenRTS_SetDisplayTextW_t SetDisplayTextW;
    OpenRTS_SetDisplayNumber_t SetDisplayNumber;
} OpenRTS_TS;

/* Looks the functions up; each is NULL where the program lacks it (RTS). */
static __inline void OpenRTS_LoadTS(OpenRTS_TS* api) {
    HMODULE program = GetModuleHandleW(NULL);
    api->ExtensionVersion = (OpenRTS_ExtensionVersion_t)(void*)GetProcAddress(program, "OpenRTS_ExtensionVersion");
    api->SetDisplayText = (OpenRTS_SetDisplayText_t)(void*)GetProcAddress(program, "OpenRTS_SetDisplayText");
    api->SetDisplayTextW = (OpenRTS_SetDisplayTextW_t)(void*)GetProcAddress(program, "OpenRTS_SetDisplayTextW");
    api->SetDisplayNumber = (OpenRTS_SetDisplayNumber_t)(void*)GetProcAddress(program, "OpenRTS_SetDisplayNumber");
}
#endif

#ifdef __cplusplus
}
#endif

#endif /* OPENRTS_TS_H */
