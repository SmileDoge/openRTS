# Every source file of openRTS begins with its header: where it is from, whose it is, its licence (GPL v3 asks
# those who pass it on to keep such notices). Run as cmake -DROOT=<source root> -P source_headers.cmake
# `third_party` has its own authors and licences and is left as it is.

set(first "// openRTS: https://github.com/SmileDoge/openRTS")
set(licence "// SPDX-License-Identifier: GPL-3.0-only")
set(folders anim arm assets audio compat core diagram dispatch dllhost editor etsng formats game graph include industry mcp mods net platform
    pneumatics project reflect renderer scene script sdk server signalling simulation tape tests timetables tools track trackmap
    trainplugin ui viewer)
set(without "")
set(count 0)
foreach(folder IN LISTS folders)
    file(GLOB_RECURSE files LIST_DIRECTORIES false "${ROOT}/${folder}/*.c" "${ROOT}/${folder}/*.cpp" "${ROOT}/${folder}/*.h"
        "${ROOT}/${folder}/*.hpp" "${ROOT}/${folder}/*.wgsl")
    foreach(file IN LISTS files)
        file(READ "${file}" head LIMIT 512)
        math(EXPR count "${count} + 1")
        string(FIND "${head}" "${first}" at)
        string(FIND "${head}" "// Copyright (C) " owner)
        string(FIND "${head}" "${licence}" terms)
        string(FIND "${head}" "GPL-3.0-or-later" other) # the project is under version 3
        if(NOT at EQUAL 0 OR owner LESS 0 OR terms LESS 0 OR other GREATER_EQUAL 0)
            file(RELATIVE_PATH name "${ROOT}" "${file}")
            string(APPEND without "\n  ${name}")
        endif()
    endforeach()
endforeach()
if(count LESS 1000)
    message(FATAL_ERROR "only ${count} source files under ${ROOT}")
endif()
if(without)
    message(FATAL_ERROR "no header in:${without}\nPut these lines at the very top:\n${first}\n// Copyright (C) 2026-2027 SmileDoge and openRTS contributors\n${licence}")
endif()
message(STATUS "${count} source files, each with its header")
