cmake_minimum_required(VERSION 3.20)
# A game's own repository adds this directory and then calls
# portablekit_add_game(); building this directory on its own gives the
# recompiler, the tools and the framework's tests, which is what a framework
# change is checked with.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(PortableKit VERSION 0.1.0 LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(cmake/BuildLock.cmake)
include(cmake/PortableKit.cmake)

# A compiler cache turns a lost .ninja_deps, a clean or a regenerated corpus
# into seconds of cache hits instead of a full rebuild of the generated units.
option(PSPRECOMP_CCACHE "Compile through ccache when it is installed" ON)
if(PSPRECOMP_CCACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
    find_program(PSPRECOMP_CCACHE_PROGRAM ccache)
    if(PSPRECOMP_CCACHE_PROGRAM)
        set(CMAKE_CXX_COMPILER_LAUNCHER "${PSPRECOMP_CCACHE_PROGRAM}")
        # Hash paths inside the checkout relative to it, so checkouts at other
        # paths share cache entries (ccache 4.8+ reads settings given this way).
        execute_process(COMMAND "${PSPRECOMP_CCACHE_PROGRAM}" --version
            OUTPUT_VARIABLE _psprecomp_ccache_version ERROR_QUIET)
        if(_psprecomp_ccache_version MATCHES "version ([0-9]+\\.[0-9]+)"
           AND CMAKE_MATCH_1 VERSION_GREATER_EQUAL "4.8")
            list(APPEND CMAKE_CXX_COMPILER_LAUNCHER "base_dir=${PROJECT_SOURCE_DIR}")
        endif()
        message(STATUS "Compiling through ${PSPRECOMP_CCACHE_PROGRAM}")
    endif()
endif()

# Each generated AOT unit takes well over a gigabyte to compile. Ninja runs the
# compiles of targets in this pool at most this many at a time, whatever -j
# the build was started with. The default allows one per 4 GiB of memory.
cmake_host_system_information(RESULT _psprecomp_memory_mib QUERY TOTAL_PHYSICAL_MEMORY)
math(EXPR _psprecomp_default_jobs "${_psprecomp_memory_mib} / 4096")
if(_psprecomp_default_jobs LESS 1)
    set(_psprecomp_default_jobs 1)
endif()
set(PSPRECOMP_GENERATED_JOBS "${_psprecomp_default_jobs}" CACHE STRING
    "Maximum concurrent compiles of generated AOT code (Ninja generators only)")
if(NOT PSPRECOMP_GENERATED_JOBS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "PSPRECOMP_GENERATED_JOBS must be a positive integer")
endif()
set_property(GLOBAL APPEND PROPERTY JOB_POOLS psprecomp_generated=${PSPRECOMP_GENERATED_JOBS})

option(PSPRECOMP_BUILD_TESTS "Build reusable PSPRecomp tests" ON)

# Extra code-generation options for the generated units (e.g. -mtune=cortex-a9:
# instruction scheduling for the Vita's core; the code's meaning unchanged).
set(PSPRECOMP_GENERATED_TUNE "" CACHE STRING "Extra code-generation options for generated units (e.g. -mtune=cortex-a9)")
# One more (a single option): how the compiler schedules the generated code
# (e.g. -fsched-pressure: instructions reordered without raising register
# pressure past the core's registers; the code's meaning unchanged).
set(PSPRECOMP_GENERATED_SCHED "" CACHE STRING "Instruction scheduling option for generated units (e.g. -fsched-pressure)")
set(PSPRECOMP_GENERATED_OPT_LEVEL "2" CACHE STRING
    "Optimization level for generated AOT units (0, 1, 2 or 3)")
set_property(CACHE PSPRECOMP_GENERATED_OPT_LEVEL PROPERTY STRINGS 0 1 2 3 s)
# GCC's vectorizers on the generated units: on a Cortex-A9 the SLP vectorizer
# turns the stores of guest registers to ctx at every call into NEON moves fed
# by core-register stores (a stall each: no forwarding from core stores to NEON
# loads). Float results do not change either way: GCC never vectorizes float
# arithmetic it could reassociate without -funsafe-math-optimizations.
option(PSPRECOMP_GENERATED_NO_VECTORIZE "Build generated units with -fno-tree-vectorize -fno-tree-slp-vectorize" ON)
# (Applied where the generated units' options are set, cmake/PortableKit.cmake.)
if(NOT PSPRECOMP_GENERATED_OPT_LEVEL MATCHES "^[0-3s]$")
    message(FATAL_ERROR "PSPRECOMP_GENERATED_OPT_LEVEL must be 0, 1, 2, 3 or s")
endif()

option(PSPRECOMP_LTO "Enable link-time/whole-program optimization" OFF)
option(PSPRECOMP_NATIVE_AVX2 "Use AVX2 code generation for optimized MSVC builds" OFF)
option(PSPRECOMP_HOST_AVX "Use AVX for host-side scalar floor/ceil hot paths on MSVC" ON)
option(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH
    "Remove per-store write-watch branch from production AOT fast memory" OFF)
option(PSPRECOMP_AOT_PRODUCTION_FASTPATHS
    "Compile out AOT chain diagnostic/counter branches for production builds" OFF)
set(PSPRECOMP_MSVC_CGTHREADS "0" CACHE STRING
    "MSVC LTCG code-generation threads (0 = compiler default)")
if(NOT PSPRECOMP_MSVC_CGTHREADS MATCHES "^[0-9]+$")
    message(FATAL_ERROR "PSPRECOMP_MSVC_CGTHREADS must be a non-negative integer")
endif()

# Bare /MP lets cl.exe spawn one front-end per logical core, and MSBuild /m
# multiplies that by the number of projects it builds in parallel.  On the VCS
# profile each generated AOT unit costs well over a gigabyte at /Ox /Ob3, so the
# unbounded product exhausts physical memory.  Cap the per-cl.exe degree here and
# let the build scripts pick a memory-aware value.
set(PSPRECOMP_MSVC_MP_JOBS "0" CACHE STRING
    "Max cl.exe front-ends (0 = logical-core default, 1 = disable /MP)")
if(NOT PSPRECOMP_MSVC_MP_JOBS MATCHES "^[0-9]+$")
    message(FATAL_ERROR "PSPRECOMP_MSVC_MP_JOBS must be a non-negative integer")
endif()
if(PSPRECOMP_MSVC_MP_JOBS STREQUAL "0")
    set(PSPRECOMP_MSVC_MP_FLAG "/MP")
elseif(PSPRECOMP_MSVC_MP_JOBS STREQUAL "1")
    # Omitting /MP is materially different from /MP1: the latter still creates
    # and communicates with a child compiler process and can fail with D8040.
    set(PSPRECOMP_MSVC_MP_FLAG "")
else()
    set(PSPRECOMP_MSVC_MP_FLAG "/MP${PSPRECOMP_MSVC_MP_JOBS}")
endif()

if(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
    add_compile_definitions(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH=1)
endif()
if(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
    add_compile_definitions(PSPRECOMP_AOT_PRODUCTION_FASTPATHS=1)
endif()

if(PSPRECOMP_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT PSPRECOMP_LTO_SUPPORTED OUTPUT PSPRECOMP_LTO_REASON)
    if(PSPRECOMP_LTO_SUPPORTED)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)
    else()
        message(WARNING "Whole-program optimization unavailable: ${PSPRECOMP_LTO_REASON}")
    endif()
endif()

# A port calls portablekit_add_game() from its own directory, which is a
# sibling of this one, so none of the directory settings above reach its
# targets: not the compiler cache, not the AOT switches, not whole-program
# optimization. Record them for portablekit_add_game() to apply.
get_directory_property(_portablekit_definitions COMPILE_DEFINITIONS)
get_directory_property(_portablekit_options COMPILE_OPTIONS)
set_property(GLOBAL PROPERTY PORTABLEKIT_CXX_COMPILER_LAUNCHER "${CMAKE_CXX_COMPILER_LAUNCHER}")
set_property(GLOBAL PROPERTY PORTABLEKIT_COMPILE_DEFINITIONS "${_portablekit_definitions}")
set_property(GLOBAL PROPERTY PORTABLEKIT_COMPILE_OPTIONS "${_portablekit_options}")
if(PSPRECOMP_LTO AND PSPRECOMP_LTO_SUPPORTED)
    set_property(GLOBAL PROPERTY PORTABLEKIT_IPO ON)
endif()

# HLE extension modules (docs/HLE_EXTENSIONS.md): directories built apart from
# the framework, each with a CMakeLists.txt that calls
# portablekit_add_hle_extension(). Every program built here links them all.
# Empty, the default, builds exactly what the framework is on its own.
set(PORTABLEKIT_HLE_EXTENSION_DIRS "" CACHE STRING
    "Directories of HLE extension modules to build into every program (a list)")
set(_portablekit_extension_index 0)
foreach(_extension_dir IN LISTS PORTABLEKIT_HLE_EXTENSION_DIRS)
    get_filename_component(_extension_dir "${_extension_dir}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    if(NOT EXISTS "${_extension_dir}/CMakeLists.txt")
        message(FATAL_ERROR "PORTABLEKIT_HLE_EXTENSION_DIRS: ${_extension_dir} has no CMakeLists.txt")
    endif()
    get_filename_component(_extension_leaf "${_extension_dir}" NAME)
    string(MAKE_C_IDENTIFIER "${_extension_leaf}" _extension_leaf)
    add_subdirectory("${_extension_dir}"
        "${CMAKE_CURRENT_BINARY_DIR}/hle_extensions/${_portablekit_extension_index}_${_extension_leaf}")
    math(EXPR _portablekit_extension_index "${_portablekit_extension_index} + 1")
endforeach()

# Keep the runtime as an object library so profile executables own its objects.
# On Windows this also lets WINDOWS_EXPORT_ALL_SYMBOLS include runtime symbols
# in the executable's import library for separately linked overlay modules.
add_library(psprecomp_core OBJECT
    "${PORTABLEKIT_ROOT}/src/decoder.cpp"
    "${PORTABLEKIT_ROOT}/src/extra_instructions.cpp"
    "${PORTABLEKIT_ROOT}/src/deflate.cpp"
    "${PORTABLEKIT_ROOT}/src/elf32.cpp"
    "${PORTABLEKIT_ROOT}/src/guest_memory.cpp"
    "${PORTABLEKIT_ROOT}/src/interpreter.cpp"
    "${PORTABLEKIT_ROOT}/src/nid_registry.cpp"
    "${PORTABLEKIT_ROOT}/src/program_analysis.cpp"
    "${PORTABLEKIT_ROOT}/src/runtime.cpp"
    "${PORTABLEKIT_ROOT}/src/sha256.cpp"
)
target_include_directories(psprecomp_core PUBLIC ${PORTABLEKIT_ROOT}/include)
target_compile_features(psprecomp_core PUBLIC cxx_std_20)
target_compile_definitions(psprecomp_core PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:_CRT_SECURE_NO_WARNINGS>)
    target_compile_options(psprecomp_core PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow
        # GCC's notes that the ARM calling convention for some types changed in
        # GCC 7.1: only of interest when linking with code built by GCC 6 or older.
        $<$<CXX_COMPILER_ID:GNU>:-Wno-psabi>)

add_executable(psp_analyze "${PORTABLEKIT_ROOT}/tools/analyzer_main.cpp")
target_link_libraries(psp_analyze PRIVATE psprecomp_core)
target_compile_definitions(psp_analyze PRIVATE
    PSPRECOMP_DEFAULT_NIDS_CSV="${PORTABLEKIT_ROOT}/configs/nids.csv")

add_executable(psp_recomp "${PORTABLEKIT_ROOT}/tools/codegen_main.cpp")
target_link_libraries(psp_recomp PRIVATE psprecomp_core)

add_executable(dump_function "${PORTABLEKIT_ROOT}/tools/dump_function.cpp")
target_link_libraries(dump_function PRIVATE psprecomp_core)

function(psprecomp_enable_host_avx target)
    # /arch:AVX appears after the directory-wide /arch:AVX2 option in MSVC's
    # command line and therefore silently downgrades the whole target. AVX2
    # already includes the AVX scalar instructions this compatibility switch
    # was introduced for, so do not emit the weaker override in an AVX2 build.
endfunction()

# The console's keys for the framework's own programs: compiled in when the
# tree has crypto_keys_builtin.cpp, else read from a keys file at run time.
if(EXISTS "${PORTABLEKIT_ROOT}/host/crypto_keys_builtin.cpp")
    set(PORTABLEKIT_KEYS_SOURCE "${PORTABLEKIT_ROOT}/host/crypto_keys_builtin.cpp")
else()
    set(PORTABLEKIT_KEYS_SOURCE "${PORTABLEKIT_ROOT}/host/crypto_keys_file.cpp")
endif()

if(PSPRECOMP_BUILD_TESTS)
    enable_testing()
    add_executable(psprecomp_tests "${PORTABLEKIT_ROOT}/tests/test_main.cpp")
    target_link_libraries(psprecomp_tests PRIVATE psprecomp_core)
    add_dependencies(psprecomp_tests psp_recomp)
    target_compile_definitions(psprecomp_tests PRIVATE
        PSPRECOMP_CODEGEN_PATH="$<TARGET_FILE:psp_recomp>")
    add_test(NAME psprecomp_tests COMMAND psprecomp_tests)

    # LWL/LWR/SWL/SWR: the generated code's inline forms against GuestMemory's.
    add_executable(psprecomp_unaligned_tests "${PORTABLEKIT_ROOT}/tests/unaligned_tests.cpp")
    target_link_libraries(psprecomp_unaligned_tests PRIVATE psprecomp_core)
    add_test(NAME psprecomp_unaligned_tests COMMAND psprecomp_unaligned_tests)

    # The SELECT menu's timed tests (host/bench) on a simulated clock.
    add_executable(portablekit_timed_tests "${PORTABLEKIT_ROOT}/tests/timed_tests_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/bench/timed_tests.cpp")
    target_include_directories(portablekit_timed_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    target_link_libraries(portablekit_timed_tests PRIVATE psprecomp_core)
    add_test(NAME portablekit_timed_tests COMMAND portablekit_timed_tests)

    # The generator's register-locals modes, loop regions and hooks, run and
    # compared with the interpreter (tests/loop_locals/run.py). It compiles the
    # generated code itself with a GCC-style compiler.
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND AND NOT MSVC)
        add_test(NAME psprecomp_loop_locals
            COMMAND "${Python3_EXECUTABLE}" "${PORTABLEKIT_ROOT}/tests/loop_locals/run.py"
                    --psp-recomp "$<TARGET_FILE:psp_recomp>" --cases 150)
        set_tests_properties(psprecomp_loop_locals PROPERTIES
            ENVIRONMENT "CXX=${CMAKE_CXX_COMPILER}" TIMEOUT 900)
    endif()
endif()

# Save-data checks that need no game data: crypto test vectors and round trips,
# and the ad hoc server against the client, a raw protocol peer and local
# network discovery, all over the loopback address. Both link a stand-in
# profile, because they exercise host code that asks the profile for names.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_savedata_tests
        "${PORTABLEKIT_ROOT}/tests/savedata_tests.cpp"
        "${PORTABLEKIT_ROOT}/tests/test_profile.cpp"
        "${PORTABLEKIT_ROOT}/host/profile.cpp"
        "${PORTABLEKIT_ROOT}/host/save_data/aes128.cpp"
        "${PORTABLEKIT_ROOT}/host/save_data/param_sfo.cpp"
        "${PORTABLEKIT_ROOT}/host/save_data/savedata_crypto.cpp"
        "${PORTABLEKIT_KEYS_SOURCE}"
        "${PORTABLEKIT_ROOT}/host/save_data/savedata_store.cpp"
        "${PORTABLEKIT_ROOT}/host/save_data/save_transfer.cpp"
        "${PORTABLEKIT_ROOT}/third_party/tiny_aes/aes.c")
    set_source_files_properties("${PORTABLEKIT_ROOT}/third_party/tiny_aes/aes.c" PROPERTIES LANGUAGE CXX)
    target_include_directories(portablekit_savedata_tests PRIVATE
        "${PORTABLEKIT_ROOT}/host" "${PORTABLEKIT_ROOT}/third_party" "${PORTABLEKIT_ROOT}/include")
    set_target_properties(portablekit_savedata_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_savedata_tests COMMAND portablekit_savedata_tests)

    add_executable(portablekit_adhoc_tests
        "${PORTABLEKIT_ROOT}/tests/adhoc_tests.cpp"
        "${PORTABLEKIT_ROOT}/tests/test_profile.cpp"
        "${PORTABLEKIT_ROOT}/host/profile.cpp"
        "${PORTABLEKIT_ROOT}/host/adhoc/client.cpp"
        "${PORTABLEKIT_ROOT}/host/adhoc/discovery.cpp"
        "${PORTABLEKIT_ROOT}/host/adhoc/matching.cpp"
        "${PORTABLEKIT_ROOT}/host/adhoc/port_mapping.cpp"
        "${PORTABLEKIT_ROOT}/host/adhoc/server.cpp")
    target_include_directories(portablekit_adhoc_tests PRIVATE
        "${PORTABLEKIT_ROOT}/host" "${PORTABLEKIT_ROOT}/include")
    find_package(Threads REQUIRED)
    target_link_libraries(portablekit_adhoc_tests PRIVATE Threads::Threads)
    set_target_properties(portablekit_adhoc_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_adhoc_tests COMMAND portablekit_adhoc_tests)
endif()

# Fixed-size memory pools (sceKernel*Fpl): their bookkeeping, with no kernel.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_pool_tests
        "${PORTABLEKIT_ROOT}/tests/pool_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/kernel/fixed_pool.cpp")
    target_include_directories(portablekit_pool_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    set_target_properties(portablekit_pool_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_pool_tests COMMAND portablekit_pool_tests)
endif()

# Message pipes (sceKernel*MsgPipe): their bookkeeping, with no kernel.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_pipe_tests
        "${PORTABLEKIT_ROOT}/tests/pipe_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/kernel/message_pipe.cpp")
    target_include_directories(portablekit_pipe_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    set_target_properties(portablekit_pipe_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_pipe_tests COMMAND portablekit_pipe_tests)

    # The GXM renderer's index lists and the drawer's handoff of a draw
    # (host/gpu/gxm_geometry.hpp, host/gpu/draw_geometry_loan.hpp).
    add_executable(portablekit_gxm_geometry_tests "${PORTABLEKIT_ROOT}/tests/gxm_geometry_tests.cpp")
    target_include_directories(portablekit_gxm_geometry_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    target_link_libraries(portablekit_gxm_geometry_tests PRIVATE psprecomp_core)
    set_target_properties(portablekit_gxm_geometry_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_gxm_geometry_tests COMMAND portablekit_gxm_geometry_tests)

    # The list reader's state versions (host/gpu/ge_state.cpp): a draw that
    # keeps the draw before's version must keep its state (random display
    # lists through the real GeState; stand-ins for env and the timing splits).
    add_executable(portablekit_ge_version_tests "${PORTABLEKIT_ROOT}/tests/ge_version_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/gpu/ge_state.cpp" "${PORTABLEKIT_ROOT}/host/gpu/ge_census.cpp")
    target_include_directories(portablekit_ge_version_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    target_link_libraries(portablekit_ge_version_tests PRIVATE psprecomp_core)
    set_target_properties(portablekit_ge_version_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_ge_version_tests COMMAND portablekit_ge_version_tests)
    # The display-list compiler's shadow run (tests 126-129).
    add_executable(portablekit_compiler_shadow_tests "${PORTABLEKIT_ROOT}/tests/compiler_shadow_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/gpu/ge_state.cpp" "${PORTABLEKIT_ROOT}/host/gpu/ge_census.cpp")
    target_include_directories(portablekit_compiler_shadow_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    target_link_libraries(portablekit_compiler_shadow_tests PRIVATE psprecomp_core)
    set_target_properties(portablekit_compiler_shadow_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_compiler_shadow_tests COMMAND portablekit_compiler_shadow_tests)
    # A model list's draws merged (test 135).
    add_executable(portablekit_merge_draws_tests "${PORTABLEKIT_ROOT}/tests/merge_draws_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/gpu/ge_state.cpp" "${PORTABLEKIT_ROOT}/host/gpu/ge_census.cpp")
    target_include_directories(portablekit_merge_draws_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    target_link_libraries(portablekit_merge_draws_tests PRIVATE psprecomp_core)
    set_target_properties(portablekit_merge_draws_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_merge_draws_tests COMMAND portablekit_merge_draws_tests)
    # The texture decoder, against a reference (test 136).
    add_executable(portablekit_texture_decode_tests "${PORTABLEKIT_ROOT}/tests/texture_decode_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/gpu/texture_decode.cpp")
    target_include_directories(portablekit_texture_decode_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    target_link_libraries(portablekit_texture_decode_tests PRIVATE psprecomp_core)
    set_target_properties(portablekit_texture_decode_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_texture_decode_tests COMMAND portablekit_texture_decode_tests)
endif()

# The PSMF header as scePsmf reads it.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_psmf_tests
        "${PORTABLEKIT_ROOT}/tests/psmf_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/movie/psmf_header.cpp")
    target_include_directories(portablekit_psmf_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    set_target_properties(portablekit_psmf_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_psmf_tests COMMAND portablekit_psmf_tests)
endif()


# CWCheat files and codes, against a stand-in memory.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_cwcheat_tests
        "${PORTABLEKIT_ROOT}/tests/cwcheat_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/cheats/cwcheat.cpp")
    target_include_directories(portablekit_cwcheat_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    set_target_properties(portablekit_cwcheat_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_cwcheat_tests COMMAND portablekit_cwcheat_tests)
endif()

# sceRtc's calendar arithmetic.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_rtc_tests
        "${PORTABLEKIT_ROOT}/tests/rtc_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/kernel/rtc_time.cpp")
    target_include_directories(portablekit_rtc_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    set_target_properties(portablekit_rtc_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_rtc_tests COMMAND portablekit_rtc_tests)
endif()

# PGD containers with dummy keys: no console key and no game data.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_pgd_tests
        "${PORTABLEKIT_ROOT}/tests/pgd_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/crypto/pgd.cpp"
        "${PORTABLEKIT_ROOT}/host/save_data/aes128.cpp"
        "${PORTABLEKIT_ROOT}/host/save_data/savedata_crypto.cpp"
        "${PORTABLEKIT_ROOT}/tests/pgd_test_keys.cpp"
        "${PORTABLEKIT_ROOT}/third_party/tiny_aes/aes.c")
    set_source_files_properties("${PORTABLEKIT_ROOT}/third_party/tiny_aes/aes.c" PROPERTIES LANGUAGE CXX)
    target_include_directories(portablekit_pgd_tests PRIVATE "${PORTABLEKIT_ROOT}/host" "${PORTABLEKIT_ROOT}/third_party" "${PORTABLEKIT_ROOT}/include")
    target_link_libraries(portablekit_pgd_tests PRIVATE psprecomp_core)
    set_target_properties(portablekit_pgd_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_pgd_tests COMMAND portablekit_pgd_tests)
endif()

# Each platform's settings defaults.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_settings_tests
        "${PORTABLEKIT_ROOT}/tests/settings_defaults_tests.cpp"
        "${PORTABLEKIT_ROOT}/tests/test_profile.cpp"
        "${PORTABLEKIT_ROOT}/host/profile.cpp"
        "${PORTABLEKIT_ROOT}/host/settings/settings.cpp"
        "${PORTABLEKIT_ROOT}/host/install/user_data.cpp"
        "${PORTABLEKIT_ROOT}/host/input/bindings.cpp")
    target_include_directories(portablekit_settings_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    target_link_libraries(portablekit_settings_tests PRIVATE psprecomp_core)
    set_target_properties(portablekit_settings_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_settings_tests COMMAND portablekit_settings_tests)
endif()

# The on-screen touch controls: layout, fingers and the stick's maths.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_touch_tests
        "${PORTABLEKIT_ROOT}/tests/touch_controls_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/input/touch_controls.cpp")
    target_include_directories(portablekit_touch_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    set_target_properties(portablekit_touch_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_touch_tests COMMAND portablekit_touch_tests)
endif()

# Editions of a game (ProfileVariant) against the stand-in profile.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_profile_tests
        "${PORTABLEKIT_ROOT}/tests/profile_tests.cpp"
        "${PORTABLEKIT_ROOT}/tests/test_profile.cpp"
        "${PORTABLEKIT_ROOT}/host/profile.cpp")
    target_include_directories(portablekit_profile_tests PRIVATE "${PORTABLEKIT_ROOT}/host" "${PORTABLEKIT_ROOT}/include")
    set_target_properties(portablekit_profile_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_profile_tests COMMAND portablekit_profile_tests)
endif()

# Tilt controls: the device's roll from its motion sensors as a game's tilt
# buttons, with synthetic sensor readings.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_tilt_tests
        "${PORTABLEKIT_ROOT}/tests/tilt_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/input/tilt.cpp")
    target_include_directories(portablekit_tilt_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    set_target_properties(portablekit_tilt_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_tilt_tests COMMAND portablekit_tilt_tests)
endif()





# Keyboard and mouse bindings: names, settings.ini spelling, the menu's
# assignment rules and what held keys press; and the stick's mapping to the
# PSP nub. No SDL or game data.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_input_tests
        "${PORTABLEKIT_ROOT}/tests/input_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/input/bindings.cpp"
        "${PORTABLEKIT_ROOT}/host/input/stick.cpp")
    target_include_directories(portablekit_input_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    set_target_properties(portablekit_input_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_input_tests COMMAND portablekit_input_tests)
endif()

# Fast loading's decision: when a load runs ahead of real time.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_fast_loading_tests
        "${PORTABLEKIT_ROOT}/tests/fast_loading_tests.cpp"
        "${PORTABLEKIT_ROOT}/host/kernel/load_detector.cpp")
    target_include_directories(portablekit_fast_loading_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    set_target_properties(portablekit_fast_loading_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_fast_loading_tests COMMAND portablekit_fast_loading_tests)
endif()

# HLE extension modules: filling in and overriding against a runtime with no
# kernel, with the example module in examples/hle_extension/.
if(PSPRECOMP_BUILD_TESTS)
    add_executable(portablekit_hle_extension_tests
        "${PORTABLEKIT_ROOT}/tests/hle_extension_tests.cpp"
        "${PORTABLEKIT_ROOT}/tests/hle_extension_test_host.cpp"
        "${PORTABLEKIT_ROOT}/host/hle/hle_extensions.cpp"
        "${PORTABLEKIT_ROOT}/host/extension_keys.cpp"
        "${PORTABLEKIT_ROOT}/examples/hle_extension/example_extension.cpp")
    target_include_directories(portablekit_hle_extension_tests PRIVATE "${PORTABLEKIT_ROOT}/host")
    target_link_libraries(portablekit_hle_extension_tests PRIVATE psprecomp_core)
    set_target_properties(portablekit_hle_extension_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_hle_extension_tests COMMAND portablekit_hle_extension_tests)
endif()

# The system layer belongs to a game's target, so nothing above compiles
# host/main.cpp or most of host/. That let two compile errors through until a
# second game was built. This target builds the whole backend-independent
# system layer against the stand-in profile and links it, so a framework build
# catches them on its own. It is not a port: no renderer, no FFmpeg, no game,
# and it is never meant to be run.
if(PSPRECOMP_BUILD_TESTS)
    set(_check_nids "${CMAKE_CURRENT_BINARY_DIR}/host_check_nids/nid_table.inc")
    add_custom_command(
        OUTPUT "${_check_nids}"
        COMMAND ${CMAKE_COMMAND} "-DINPUT=${PORTABLEKIT_ROOT}/configs/nids.csv" -DOUTPUT=${_check_nids}
                -P "${PORTABLEKIT_ROOT}/tools/embed_nids.cmake"
        DEPENDS "${PORTABLEKIT_ROOT}/configs/nids.csv" "${PORTABLEKIT_ROOT}/tools/embed_nids.cmake"
        COMMENT "Embedding the NID table for the host check")

    set(_check_sources
        "${PORTABLEKIT_ROOT}/host/main.cpp"
        "${PORTABLEKIT_ROOT}/host/generated_stub.cpp"
        "${PORTABLEKIT_ROOT}/tests/test_profile.cpp"
        "${PORTABLEKIT_KEYS_SOURCE}"
        "${_check_nids}")
    foreach(_source IN LISTS PORTABLEKIT_HOST_SOURCES)
        list(APPEND _check_sources "${PORTABLEKIT_ROOT}/${_source}")
    endforeach()

    # tiny-AES-c is C; the project only enables C++, which compiles it unchanged.
    set_source_files_properties("${PORTABLEKIT_ROOT}/third_party/tiny_aes/aes.c" PROPERTIES LANGUAGE CXX)
    add_executable(portablekit_host_check ${_check_sources})
    target_compile_features(portablekit_host_check PRIVATE cxx_std_20)
    target_include_directories(portablekit_host_check PRIVATE
        "${PORTABLEKIT_ROOT}/host" "${PORTABLEKIT_ROOT}/third_party"
        "${CMAKE_CURRENT_BINARY_DIR}/host_check_nids")
    target_link_libraries(portablekit_host_check PRIVATE psprecomp_core ${CMAKE_DL_LIBS})
    _portablekit_link_hle_extensions(portablekit_host_check)
    find_package(Threads REQUIRED)
    target_link_libraries(portablekit_host_check PRIVATE Threads::Threads)
    set_target_properties(portablekit_host_check PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

# A read filter on an open file, through the real IoFileMgrForUser handlers:
# the system layer the check above builds, with a test's main.
if(PSPRECOMP_BUILD_TESTS)
    set(_io_test_sources ${_check_sources})
    list(REMOVE_ITEM _io_test_sources "${PORTABLEKIT_ROOT}/host/main.cpp")
    add_executable(portablekit_io_filter_tests "${PORTABLEKIT_ROOT}/tests/io_filter_tests.cpp" ${_io_test_sources})
    target_compile_features(portablekit_io_filter_tests PRIVATE cxx_std_20)
    target_compile_definitions(portablekit_io_filter_tests PRIVATE
        PORTABLEKIT_NIDS_CSV="${PORTABLEKIT_ROOT}/configs/nids.csv")
    target_include_directories(portablekit_io_filter_tests PRIVATE
        "${PORTABLEKIT_ROOT}/host" "${PORTABLEKIT_ROOT}/third_party"
        "${CMAKE_CURRENT_BINARY_DIR}/host_check_nids")
    target_link_libraries(portablekit_io_filter_tests PRIVATE psprecomp_core Threads::Threads ${CMAKE_DL_LIBS})
    _portablekit_link_hle_extensions(portablekit_io_filter_tests)
    set_target_properties(portablekit_io_filter_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME portablekit_io_filter_tests COMMAND portablekit_io_filter_tests)
endif()

