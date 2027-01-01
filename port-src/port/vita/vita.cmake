# The PS Vita build of D012Native: see the top-level README.md, "Building".
set(d012_vita "${CMAKE_CURRENT_SOURCE_DIR}/vita")
target_include_directories(D012Native BEFORE PRIVATE "${d012_vita}/compat/include")
target_compile_options(D012Native PRIVATE -include "${d012_vita}/compat/include/vita_compat.hpp")

# PortableKit's main() is renamed to this; the Vita's real main() is in host/platform/vita_platform.cpp.
target_sources(D012Native PRIVATE "${D012_PORTABLEKIT_DIR}/host/platform/vita_platform.cpp"
    "${D012_PORTABLEKIT_DIR}/host/gpu/gxm_renderer.cpp"
    "${D012_PORTABLEKIT_DIR}/host/platform/vita_settings.cpp"
    "${D012_PORTABLEKIT_DIR}/host/platform/screen_text.cpp"
    "${D012_PORTABLEKIT_DIR}/host/fonts/vita_pgf_font.cpp")
# The game code's optimization level, printed in the log at start ("Game code compiled at -O3"). Defined
# for this one host file only, so changing the level doesn't recompile the rest of the host.
set_property(SOURCE "${D012_PORTABLEKIT_DIR}/host/platform/vita_platform.cpp" APPEND PROPERTY
             COMPILE_DEFINITIONS "D012_GENERATED_OPT_LEVEL=${PSPRECOMP_GENERATED_OPT_LEVEL}")
set_property(SOURCE "${D012_PORTABLEKIT_DIR}/host/main.cpp" APPEND PROPERTY COMPILE_DEFINITIONS
    PORTABLEKIT_HOST_MAIN_NAME=portablekit_host_main)
target_link_libraries(D012Native PRIVATE
    SceCtrl_stub SceDisplay_stub ScePower_stub SceRtc_stub SceAppUtil_stub SceAppMgr_stub SceSysmodule_stub
    SceNet_stub SceNetCtl_stub SceKernelThreadMgr_stub SceKernelModulemgr_stub
    SceGxm_stub SceShaccCg_stub ScePgf_stub SceAudio_stub SceLibKernel_stub
    # Movies use the hardware H.264 decoder (host/movie/avc_decoder_vita.inc).
    SceVideodec_stub)
# Silence GCC's note that the ARM calling convention changed in GCC 7.1 (only matters when linking GCC 6
# code), and the linker's note about VitaSDK's crtn.o lacking .note.GNU-stack (the stack isn't executable).
target_compile_options(D012Native PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-psabi>)
target_link_options(D012Native PRIVATE -Wl,-z,noexecstack)
# vita-elf-create appends about 3 KB of SCE data (module info, imports, exports) right after the code, and
# VitaSDK's link script starts the data at the next 64 KiB boundary. If the code happens to end within those
# few KB of a boundary, the conversion fails ("Cannot allocate N bytes for SCE data at end of segment 0;
# segment 1 overlaps"). __sce_headroom is the link script's hook for this: 16 KiB always leaves room, at a
# cost of at most 64 KiB of address space.
target_link_options(D012Native PRIVATE -Wl,--defsym=__sce_headroom=0x4000)
# libstdc++ checks for threads through a weak reference to pthread_cancel, which doesn't pull anything out of
# a static library. Without all of libpthread linked in, std::thread says "Enable multithreading".
target_link_libraries(D012Native PRIVATE -Wl,--whole-archive pthread -Wl,--no-whole-archive)
# No guarded statics in the renderer's hot files. Otherwise every function-local static costs an acquire load
# and a barrier per call, twice per GE command. Their statics are first touched on the renderer's thread or
# are flags read from the environment, so the guards aren't needed.
set_property(SOURCE "${D012_PORTABLEKIT_DIR}/host/gpu/ge_state.cpp" "${D012_PORTABLEKIT_DIR}/host/gpu/gxm_renderer.cpp"
    "${D012_PORTABLEKIT_DIR}/host/gpu/texture_decode.cpp" "${D012_PORTABLEKIT_DIR}/host/gpu/ge_census.cpp"
    "${D012_PORTABLEKIT_DIR}/host/audio/sas_core.cpp"
    APPEND PROPERTY COMPILE_OPTIONS -fno-threadsafe-statics)
# ATRAC3/ATRAC3plus (music and voice) via FFmpeg's decoders (LGPL 2.1), built for the Vita with only those
# decoders by vita/build_ffmpeg.sh.
set(D012_VITA_FFMPEG_DIR "" CACHE PATH "Prefix of the Vita build of FFmpeg (libavcodec, libavutil)")
if(D012_VITA_FFMPEG_DIR)
    set_property(SOURCE "${D012_PORTABLEKIT_DIR}/host/audio/atrac_decoder.cpp" APPEND PROPERTY
        COMPILE_DEFINITIONS PORTABLEKIT_HAS_FFMPEG=1)
    set_property(SOURCE "${D012_PORTABLEKIT_DIR}/host/audio/atrac_decoder.cpp" APPEND PROPERTY
        INCLUDE_DIRECTORIES "${D012_VITA_FFMPEG_DIR}/include")
    target_link_libraries(D012Native PRIVATE "${D012_VITA_FFMPEG_DIR}/lib/libavcodec.a"
        "${D012_VITA_FFMPEG_DIR}/lib/libavutil.a" m)
endif()

include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
set(VITA_APP_NAME "Dissidia 012 Native")
set(VITA_TITLEID "DISS00012")
set(VITA_VERSION "00.01")
# Extended memory mode: more of the console's RAM for the program.
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
# Copy the program next to the build's other files; some VitaSDK releases look for it there.
set_target_properties(D012Native PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
vita_create_self(eboot.bin D012Native UNSAFE)
# Overlays built as modules (PORTABLEKIT_OVERLAY_MODULE_MIN_SIZE) go in overlays/.
get_property(d012_overlay_modules GLOBAL PROPERTY PORTABLEKIT_OVERLAY_MODULE_FILES)
set(d012_vpk_module_files)
foreach(module IN LISTS d012_overlay_modules)
    get_filename_component(module_name "${module}" NAME)
    list(APPEND d012_vpk_module_files "${module}" "overlays/${module_name}")
endforeach()
# Shaders compiled on a console earlier (ux0:data/D012/shaders, copied into D012_VITA_SHADER_DIR) ship in
# shaders/, so the console only compiles the ones that aren't there.
set(D012_VITA_SHADER_DIR "" CACHE PATH "Folder of compiled shaders (.gxp) to put in the VPK")
if(D012_VITA_SHADER_DIR)
    file(GLOB d012_shaders "${D012_VITA_SHADER_DIR}/*.gxp")
    foreach(shader IN LISTS d012_shaders)
        get_filename_component(shader_name "${shader}" NAME)
        list(APPEND d012_vpk_module_files "${shader}" "shaders/${shader_name}")
    endforeach()
endif()
# The LiveArea pictures: the plain ones in sce_sys/, or your own folder with icon0.png (128x128), bg.png
# (840x500), startup.png (280x158) and optionally pic0.png (960x544), all 8-bit indexed PNGs.
set(D012_VITA_LIVEAREA_DIR "" CACHE PATH "Folder with the LiveArea pictures to pack instead of the plain ones")
set(d012_icon "${d012_vita}/sce_sys/icon0.png")
set(d012_bg "${d012_vita}/sce_sys/livearea/contents/bg.png")
set(d012_startup "${d012_vita}/sce_sys/livearea/contents/startup.png")
# Your own cheat file to pack, if any (checked, and copied to ux0:data/D012/cheats once).
set(D012_VITA_CHEATS "" CACHE FILEPATH "Cheat file to pack into the VPK")
if(D012_VITA_CHEATS)
    list(APPEND d012_vpk_module_files "${D012_VITA_CHEATS}" cheats/ULUS10566.ini)
endif()
if(D012_VITA_LIVEAREA_DIR)
    set(d012_icon "${D012_VITA_LIVEAREA_DIR}/icon0.png")
    set(d012_bg "${D012_VITA_LIVEAREA_DIR}/bg.png")
    set(d012_startup "${D012_VITA_LIVEAREA_DIR}/startup.png")
    if(EXISTS "${D012_VITA_LIVEAREA_DIR}/pic0.png")
        # The Vita shows it while the program starts, the program until the game's first picture.
        list(APPEND d012_vpk_module_files "${D012_VITA_LIVEAREA_DIR}/pic0.png" sce_sys/pic0.png
             "${D012_VITA_LIVEAREA_DIR}/pic0.png" loading.png)
    endif()
endif()
vita_create_vpk(D012Native.vpk ${VITA_TITLEID} eboot.bin
    VERSION ${VITA_VERSION}
    NAME ${VITA_APP_NAME}
    FILE "${d012_icon}" sce_sys/icon0.png
         "${d012_bg}" sce_sys/livearea/contents/bg.png
         "${d012_startup}" sce_sys/livearea/contents/startup.png
         "${d012_vita}/sce_sys/livearea/contents/template.xml" sce_sys/livearea/contents/template.xml
    ${d012_vpk_module_files})

# PortableKit links CMAKE_DL_LIBS (-ldl), which the Vita doesn't have, so an empty archive stands in.
# dlopen itself comes from compat/include/dlfcn.h.
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/vita_libs")
if(NOT EXISTS "${CMAKE_BINARY_DIR}/vita_libs/libdl.a")
    execute_process(COMMAND "${CMAKE_AR}" rc "${CMAKE_BINARY_DIR}/vita_libs/libdl.a")
endif()
target_link_directories(D012Native PRIVATE "${CMAKE_BINARY_DIR}/vita_libs")
# Warn about shadowed names in the port's own C++ (PortableKit's host and runtime, the D012 host code). A
# shadowed name once hid a renderer bug for months: two variables called `sampler` with different encodings
# stopped every textured draw from batching. Not applied to generated game code, third-party libraries or
# the C decomp sources. Runs at the end of the directory, once every source is known.
function(d012_shadow_warnings)
    get_target_property(sources D012Native SOURCES)
    set(count 0)
    foreach(source IN LISTS sources)
        if(source MATCHES "\\.cpp$" AND source MATCHES "/(host|src)/" AND
           NOT source MATCHES "third_party|/generated/|/work/|/overlays/")
            set_property(SOURCE "${source}" APPEND PROPERTY COMPILE_OPTIONS -Wshadow)
            math(EXPR count "${count} + 1")
        endif()
    endforeach()
    message(STATUS "D012Native: -Wshadow on ${count} of the port's own source files")
endfunction()
cmake_language(DEFER CALL d012_shadow_warnings)

# Line tables (-g1) on every target, when build.sh sets D012_LINE_TABLES. They map the Vita's code back to
# the generated C++ and only add sections to the ELF; the code is unchanged.
option(D012_LINE_TABLES "Line tables (-g1) in every target" OFF)
function(d012_line_tables)
    if(NOT D012_LINE_TABLES)
        return()
    endif()
    get_property(targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    set(count 0)
    foreach(target IN LISTS targets)
        get_target_property(type ${target} TYPE)
        if(type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|OBJECT_LIBRARY|MODULE_LIBRARY|SHARED_LIBRARY)$")
            set_property(TARGET ${target} APPEND PROPERTY COMPILE_OPTIONS -g1)
            math(EXPR count "${count} + 1")
        endif()
    endforeach()
    message(STATUS "D012: line tables (-g1) on ${count} targets")
endfunction()
cmake_language(DEFER CALL d012_line_tables)
