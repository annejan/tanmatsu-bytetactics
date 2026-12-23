# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
#
# Total Annihilation as an ESP-IDF component.
#
# The two sides are in port/ta_port.h. The native side is compiled here, by
# ESP-IDF's GCC. The game side is a library that clang compiles, made by
# tools/host/gen_build.py with TA_TARGET=badge: build/ta_game/libta_game.a.
# With TA_GAME_STUB=1 (make build STUB=1) a stand-in takes its place.

set(T ${CMAKE_CURRENT_LIST_DIR})
set(ROOT ${T}/../..)
set(TA_GAME_DIR ${ROOT}/build/ta_game)
get_filename_component(TA_GAME_DIR ${TA_GAME_DIR} ABSOLUTE)

if(NOT EXISTS ${T}/btm/interfaces/host.h)
    message(FATAL_ERROR "The game's source is missing. Run: git submodule update --init components/totala/btm")
endif()

# ESP-IDF also runs this file as a script, which knows no CONFIGURE_DEPENDS.
if(NOT CMAKE_SCRIPT_MODE_FILE)
    set(TA_WATCH CONFIGURE_DEPENDS)
endif()
file(GLOB TA_SRCS ${TA_WATCH}
    ${T}/crt/src/*.c
    ${T}/port/host_common/*.c
    ${T}/port/host_audio/*.c
    ${T}/port/host_tanmatsu/*.c
    ${T}/port/render/*.c
    ${T}/port/rt/*.c)
# The badge has its own memory and crash files (port/host_tanmatsu).
list(FILTER TA_SRCS EXCLUDE REGEX "/host_common/host_(mem|crash)_posix\\.c$")
# The files of the PC's presentation layer that use no SDL.
list(APPEND TA_SRCS
    ${T}/port/host_sdl/ta_events.c
    ${T}/port/host_sdl/ta_frames.c
    ${T}/port/host_sdl/ta_service.c)
if(TA_GAME_STUB)
    list(APPEND TA_SRCS ${T}/port/host_tanmatsu/stub/ta_game_stub.c)
    # Everything in the link, so that a missing function shows.
    set(TA_WHOLE WHOLE_ARCHIVE)
endif()

idf_component_register(
    SRCS ${TA_SRCS}
    INCLUDE_DIRS
        port/host_tanmatsu
    PRIV_INCLUDE_DIRS
        port
        port/host_common
        port/host_audio
        port/host_sdl
        crt/src
    PRIV_REQUIRES
        badge-bsp
        esp_app_format
        esp_driver_dma
        esp_driver_ppa
        esp_lcd
        esp_mm
        esp_pm
        esp_timer
        espressif__zlib
        heap
        pax-gfx
        pthread
        tpk_audio
        tpk_audio_ring
        tpk_badge_hid
        tpk_crashlog
        tpk_display
        tpk_profiler
        tpk_sdlog
        vfs
    LDFRAGMENTS linker.lf
    ${TA_WHOLE}
)

# -iquote: the fork has a features.h that must not hide the C library's.
# -fsigned-char: the native side was written for x86, where char is signed.
target_compile_options(${COMPONENT_LIB} PRIVATE
    "SHELL:-iquote ${T}/btm/interfaces" "SHELL:-iquote ${T}/btm"
    -fsigned-char -Wall -Wextra)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    _GNU_SOURCE
    TA_FIXED_DATA_DIR="/sd/totala"
    TA_FIXED_HOME_DIR="/sd/totala")

# tan_float.c stands before ESP-IDF's handler of exceptions.
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=xt_unhandled_exception"
    "-Wl,-u,__wrap_xt_unhandled_exception")

if(NOT TA_GAME_STUB)
    # The game's library has a build of its own (ninja), which knows what
    # changed. It is asked at every build. TA_BADGE=1 selects the sizes for
    # the badge's memory in tools/host/overlay.py.
    set(TA_JOBS $ENV{TA_JOBS})
    if(NOT TA_JOBS)
        set(TA_JOBS 5)
    endif()
    add_custom_target(ta_game_build
        COMMAND ${CMAKE_COMMAND} -E env TA_TARGET=badge TA_BADGE=1 TA_OUT=${TA_GAME_DIR}
            python3 ${ROOT}/tools/host/gen_build.py
        COMMAND ninja -C ${TA_GAME_DIR} -j ${TA_JOBS}
        BYPRODUCTS ${TA_GAME_DIR}/libta_game.a
        WORKING_DIRECTORY ${ROOT}
        USES_TERMINAL
        VERBATIM)
    add_prebuilt_library(ta_game ${TA_GAME_DIR}/libta_game.a)
    add_dependencies(ta_game ta_game_build)
    # Each side calls the other: the linker must look at both twice.
    target_link_libraries(${COMPONENT_LIB} PRIVATE ta_game)
    set_property(TARGET ta_game APPEND PROPERTY INTERFACE_LINK_LIBRARIES ${COMPONENT_LIB})
endif()
