cmake_minimum_required(VERSION 3.20)
# The native PC port of Dissidia 012 Duodecim Final Fantasy (ULUS10566), on
# PortableKit. See README.md for the build and run steps.
project(D012Port VERSION 0.1.0 LANGUAGES C CXX)

get_filename_component(D012_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
# PortableKit is not a submodule here: it is a local clone (on its local
# "dissidia" branch), named by this cache variable.
set(D012_PORTABLEKIT_DIR "${D012_REPO_ROOT}/tools/local/port/PortableKit" CACHE PATH
    "PortableKit checkout to build against")
# Everything derived from the game stays out of port/: the AOT corpus
# (generated/), the overlay corpora (overlays/) and the game directory
# (game/) live here, under the repository's ignored build/.
set(D012_WORK_DIR "${D012_REPO_ROOT}/build/port" CACHE PATH
    "Directory for generated/, overlays/ and game/ (never committed)")

# The installer build: the program without the game's code, which the
# installer compiles on the player's PC from their disc into game-code/ beside
# the program (host/d012_game_code.cpp). It reads no generated/ or overlays/,
# so it builds without the game. Build it with llvm-mingw, the compiler the
# installer ships, so the program and the game code share one C++ runtime.
option(D012_INSTALLER_BUILD "Build the program without the game's code, for the installer" OFF)

set(PSPRECOMP_BUILD_TESTS OFF CACHE BOOL "Build reusable PSPRecomp tests")
# The sources are UTF-8 (PortableKit's menus and font samples have Japanese
# text). MSVC otherwise reads them in the PC's ANSI code page, and on a Windows
# set to Chinese, Japanese or Korean that stops the build (C2001). Set before
# PortableKit so its targets get it too.
if(MSVC)
    add_compile_options(/utf-8)
endif()
add_subdirectory("${D012_PORTABLEKIT_DIR}" portablekit)

# portablekit_add_game() reads <profile>/config/nids.csv for NIDs the
# framework does not name; the profile keeps its copy in port/config. The
# installer build's profile directory holds only that file, so a developer's
# corpus and overlays in D012_WORK_DIR are never built into it.
if(D012_INSTALLER_BUILD)
    set(d012_profile_dir "${CMAKE_BINARY_DIR}/installer-profile")
    # PortableKit's main() becomes d012_portablekit_main, behind the port's
    # own, which adds --compile-game (host/d012_compile_game.cpp).
    set(d012_corpus NO_CORPUS HOST_MAIN_NAME d012_portablekit_main)
    set(d012_game_code "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_game_code.cpp"
                       "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_compile_game.cpp")
else()
    set(d012_profile_dir "${D012_WORK_DIR}")
    set(d012_corpus)
    set(d012_game_code)
endif()
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/config/nids.csv" "${d012_profile_dir}/config/nids.csv" COPYONLY)

portablekit_add_game(D012Native ${d012_corpus}
    PROFILE_DIR "${d012_profile_dir}"
    SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_profile.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_hle.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_prx.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_dlc.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_decomp_harness.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_decomp_pad.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_camera.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_costume.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_replay_maths.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_sync.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_input.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_net.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_comm_battle.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_brave_pool_guard.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_heap_overflow.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_math_check.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_math.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_crash_report.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_test_switches.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_portable.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_dialogs.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_cheats.cpp"
            ${d012_game_code})
target_include_directories(D012Native PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/host")
# stb_image for the save icons the dialogs draw (host/d012_dialogs.cpp), from PortableKit.
target_include_directories(D012Native PRIVATE "${D012_PORTABLEKIT_DIR}/third_party")
# d012::kVersion, the release's number (tools/port/release-version.txt, which
# both setups read too), for the menu's About section; kFromSource for a build
# that is not the setup's.
set(d012_version_file "${D012_REPO_ROOT}/tools/port/release-version.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${d012_version_file}")
file(READ "${d012_version_file}" d012_version)
string(STRIP "${d012_version}" d012_version)
if(NOT d012_version MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+(-[a-z0-9.]+)?$")
    message(FATAL_ERROR "${d012_version_file} holds \"${d012_version}\", not a version like 0.5.4")
endif()
if(D012_INSTALLER_BUILD)
    set(d012_from_source false)
else()
    set(d012_from_source true)
endif()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/d012_version.hpp" CONTENT
"#pragma once

// Generated by port/CMakeLists.txt from tools/port/release-version.txt.
namespace d012 {
inline constexpr const char *kVersion = \"${d012_version}\";
// True unless this is the setup's build (D012_INSTALLER_BUILD): a copy built
// from source updates with git, not with a setup.
inline constexpr bool kFromSource = ${d012_from_source};
}
")
target_include_directories(D012Native PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
# The dialogs' page titles' serif (host/d012_dialogs.cpp), compiled into the
# program so every copy has it: Goudy Bookletter 1911 by Barry Schwartz, SIL
# Open Font License 1.1 (fonts/GoudyBookletter1911-OFL.txt, which both setups
# ship with their licences).
set(d012_title_font "${CMAKE_CURRENT_SOURCE_DIR}/fonts/GoudyBookletter1911.ttf")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${d012_title_font}")
file(READ "${d012_title_font}" d012_title_font_hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," d012_title_font_bytes "${d012_title_font_hex}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/d012_title_font.cpp" CONTENT
"// Generated by port/CMakeLists.txt from fonts/GoudyBookletter1911.ttf.
#include <cstddef>

namespace d012 {
extern const unsigned char kTitleFont[];
extern const std::size_t kTitleFontSize;
const unsigned char kTitleFont[] = {${d012_title_font_bytes}};
const std::size_t kTitleFontSize = sizeof(kTitleFont);
}
")
target_sources(D012Native PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/d012_title_font.cpp")
# d012::source_hash(), the port's own source hashed (cmake/source_hash.cmake):
# online play checks both players run the same program. Remade whenever one of
# those files changes; only the one generated file is compiled again.
file(GLOB_RECURSE d012_hashed CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/host/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/host/*.hpp"
     "${CMAKE_CURRENT_SOURCE_DIR}/decomp/*.c" "${CMAKE_CURRENT_SOURCE_DIR}/decomp/*.h"
     "${CMAKE_CURRENT_SOURCE_DIR}/config/*" "${CMAKE_CURRENT_SOURCE_DIR}/portablekit-patches/*.patch")
set(d012_source_hash "${CMAKE_CURRENT_BINARY_DIR}/generated/d012_source_hash.cpp")
add_custom_command(OUTPUT "${d012_source_hash}"
    COMMAND ${CMAKE_COMMAND} "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}" "-DOUT=${d012_source_hash}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/source_hash.cmake"
    DEPENDS ${d012_hashed} "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/source_hash.cmake"
    COMMENT "Hashing the port's source for online play"
    VERBATIM)
target_sources(D012Native PRIVATE "${d012_source_hash}")
# A release build (tools/local/port/build-d012-release, for the packaged
# folder of tools/port/package_deck.py) runs its recompiled code only, with no
# interpreter fallback unless D012_INTERPRETER is set (host/d012_portable.cpp).
if(PORTABLEKIT_RELEASE)
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_portable.cpp" APPEND PROPERTY
        COMPILE_DEFINITIONS D012_RELEASE_BUILD=1)
endif()
if(D012_INSTALLER_BUILD)
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_portable.cpp" APPEND PROPERTY
        COMPILE_DEFINITIONS D012_INSTALLER_BUILD=1)
    # A windowed program: started from a shortcut, no console opens behind the
    # game. What it prints goes to data/logs/ then (host/d012_portable.cpp).
    set_target_properties(D012Native PROPERTIES WIN32_EXECUTABLE TRUE)
    # What --compile-game needs beside the program, so bin/ is laid out as an
    # installation (the toolchain aside: D012_TOOLCHAIN_DIR, or toolchain/):
    # the recompiler, and in sdk/ the three headers the game's code includes,
    # the two entry-point templates, the dispatch calls and host/d012_math.cpp,
    # which --compile-game builds into each library of the game's code.
    # A target of its own, so a new psp_recomp is copied whether or not the
    # program relinks.
    set(d012_sdk "${CMAKE_BINARY_DIR}/bin/sdk")
    add_custom_target(D012Native_installer_files ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:psp_recomp>" "${CMAKE_BINARY_DIR}/bin"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${d012_sdk}/include/psprecomp"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${D012_PORTABLEKIT_DIR}/include/psprecomp/corpus_abi.hpp"
                "${D012_PORTABLEKIT_DIR}/include/psprecomp/allegrex_context.hpp" "${d012_sdk}/include/psprecomp"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${D012_PORTABLEKIT_DIR}/host/overlay_module.hpp" "${d012_sdk}/include"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${D012_PORTABLEKIT_DIR}/host/corpus_module.cpp.in" "${D012_PORTABLEKIT_DIR}/host/overlay_module.cpp.in"
                "${CMAKE_CURRENT_SOURCE_DIR}/config/dispatch-calls.txt"
                "${CMAKE_CURRENT_SOURCE_DIR}/host/d012_math.cpp" "${d012_sdk}"
        VERBATIM)
    add_dependencies(D012Native_installer_files psp_recomp D012Native)
endif()

# PS Vita (vita/): headers the platform lacks, forced into every host file,
# and the platform layer itself (the top-level README.md).
if(VITA)
    include(vita/vita.cmake)
endif()

# Decompiled game functions (C), run as native overrides (port/decomp/). C is
# enabled in project() above: SDL3's CMake package compiles a C test program
# when PortableKit looks for it, under MinGW.
add_library(d012_decomp STATIC "${CMAKE_CURRENT_SOURCE_DIR}/decomp/battle_camera.c"
                               "${CMAKE_CURRENT_SOURCE_DIR}/decomp/pad.c"
                               "${CMAKE_CURRENT_SOURCE_DIR}/decomp/pad_walk.c")
target_link_libraries(D012Native PRIVATE d012_decomp)
if(WIN32)
    target_link_libraries(D012Native PRIVATE ws2_32)  # online play (host/d012_net.cpp)
endif()

