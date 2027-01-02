# Citadel: the PC port of Shadow Tower Abyss, the sta-decomp game code compiled for the PC with the PS2 side
# (port/) under it. Modelled on Holyland, the King's Field IV port.
#
# Layout:
#   decomp/          git submodule of sta-decomp, pinned to one commit. Never edited here.
#   patches/         the PC edits to the decomp, as git diffs with paths relative to the decomp root
#                    (patches/game/<folder>.patch, patches/game/_top.patch, patches/include.patch).
#   port/            the PS2 side: libraries, SDK stand-ins and the host's main.
# At configure time the decomp's src/game and include/ are copied, the patches are applied to the copy, and
# the copy (out/<preset>/decomp_src/) is compiled.
cmake_minimum_required(VERSION 3.21)
if(NOT DEFINED CMAKE_C_COMPILER AND NOT DEFINED ENV{CC})
    find_program(STA_DEFAULT_CC clang)
    if(STA_DEFAULT_CC)
        set(CMAKE_C_COMPILER ${STA_DEFAULT_CC})
    endif()
endif()
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "The build type (the presets': RelWithDebInfo)" FORCE)
endif()
project(citadel C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "The PC port is 64-bit only")
endif()
if(MSVC AND NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "The game code is GNU C: build it with clang or gcc")
endif()

# ---- How the game code is compiled ---------------------------------------------------------------
# What the PS2 compilers (CodeWarrior, and ee-gcc for src/game/ee) did that the game may depend on: no
# type-based alias analysis, wrapping signed overflow, no fused multiply-add, signed char, GCC's bit-field
# layout (also on Windows). No stack protector: a save state puts back EE thread stacks from another process.
set(STA_GAME_FLAGS
    -fno-strict-aliasing -fwrapv -ffp-contract=off -fno-fast-math -fsigned-char -fno-common
    -fgnu89-inline -fno-delete-null-pointer-checks -fno-stack-protector)
if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    list(APPEND STA_GAME_FLAGS -fno-aggressive-loop-optimizations -fno-toplevel-reorder)
endif()
if(WIN32)
    list(APPEND STA_GAME_FLAGS -mno-ms-bitfields)
endif()
# The 64-bit rules as errors: nothing may squeeze a 64-bit pointer into 32 bits or call a function it has
# not declared (tools/port_abi_check.py checks what the compiler cannot: declarations against definitions).
set(STA_GAME_ERRORS
    -Werror=pointer-to-int-cast -Werror=int-to-pointer-cast -Werror=implicit-function-declaration
    -Werror=implicit-int -Werror=int-conversion -Werror=return-type)
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    list(APPEND STA_GAME_ERRORS -Werror=incompatible-function-pointer-types -Werror=shorten-64-to-32
         -Wno-unused-but-set-variable -Wno-unused-variable -Wno-unused-function
         -Wno-missing-braces -Wno-parentheses-equality -Wno-format-security -Wno-pointer-sign -Wno-comment
         -Wno-array-bounds -Wno-pointer-bool-conversion -Wno-tautological-pointer-compare -Wno-unused-value)
endif()

# ---- Sanitizers ----------------------------------------------------------------------------------
# -DSTA_SANITIZE=address,undefined builds everything with those sanitizers (the linux-clang-asan preset).
set(STA_SANITIZE "" CACHE STRING "Build with these sanitizers (-fsanitize=...), e.g. address,undefined")
if(STA_SANITIZE)
    add_compile_options(-fsanitize=${STA_SANITIZE} -fsanitize-recover=all -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=${STA_SANITIZE})
    message(STATUS "Sanitizers: ${STA_SANITIZE}")
endif()

# ---- Frame pointers --------------------------------------------------------------------------------
# The function profiler (Shift+P's profile run, port/include/port/sampler.h) walks the stacks by frame pointers: kept
# everywhere by default on Linux (a percent or two of speed), as -DSTA_FRAME_POINTERS=OFF leaves to the compiler.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option(STA_FRAME_POINTERS "Keep frame pointers everywhere, for the function profiler" ON)
else()
    option(STA_FRAME_POINTERS "Keep frame pointers everywhere, for the function profiler" OFF)
endif()
if(STA_FRAME_POINTERS)
    add_compile_options(-fno-omit-frame-pointer -mno-omit-leaf-frame-pointer)
endif()

# ---- The decomp's game code, patched --------------------------------------------------------------
# Everything below compiles the copy in decomp_src/, never decomp/ itself. Each configure builds the patched
# decomp in a staging directory, then copies into decomp_src/ only the files whose content changed.
set(STA_DECOMP ${CMAKE_SOURCE_DIR}/decomp)
set(STA_STAGE ${CMAKE_BINARY_DIR}/decomp_stage)
set(STA_SRC ${CMAKE_BINARY_DIR}/decomp_src)
# (tools/patches.py's COPIED: the game, the headers, and the SDK libraries built from the decomp's C)
set(STA_SCE_LIBS libdma libgraph)
set(STA_COPIED src/game include src/sce/libdma src/sce/libgraph)
if(NOT EXISTS ${STA_DECOMP}/src/game)
    message(FATAL_ERROR "decomp/src/game is missing: run git submodule update --init")
endif()
find_package(Git REQUIRED)
file(GLOB_RECURSE STA_PATCHES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/patches/*.patch)
list(SORT STA_PATCHES)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${STA_PATCHES})
# moving the decomp pin re-runs configure: git's HEAD file of the submodule changes with it
execute_process(COMMAND ${GIT_EXECUTABLE} -C ${STA_DECOMP} rev-parse --git-path HEAD
    OUTPUT_VARIABLE STA_DECOMP_HEAD OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rc)
if(rc EQUAL 0)
    get_filename_component(STA_DECOMP_HEAD ${STA_DECOMP_HEAD} ABSOLUTE BASE_DIR ${STA_DECOMP})
    if(EXISTS ${STA_DECOMP_HEAD})
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${STA_DECOMP_HEAD})
    endif()
endif()
# decomp/ must be at its pin, unedited: an edit there would be compiled without being in a patch
execute_process(COMMAND ${GIT_EXECUTABLE} -C ${STA_DECOMP} status --porcelain -- ${STA_COPIED}
    OUTPUT_VARIABLE STA_DECOMP_EDITS OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_VARIABLE out RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "git status failed in ${STA_DECOMP}:\n${out}")
endif()
if(NOT "${STA_DECOMP_EDITS}" STREQUAL "")
    message(FATAL_ERROR "decomp/ has local changes:\n${STA_DECOMP_EDITS}\n"
        "decomp/ must stay at its pin, unedited. PC edits go in patches/ (tools/patches.py).")
endif()
file(REMOVE_RECURSE ${STA_STAGE})
file(MAKE_DIRECTORY ${STA_STAGE}/src)
foreach(dir ${STA_COPIED})
    get_filename_component(parent ${STA_STAGE}/${dir} DIRECTORY)
    file(MAKE_DIRECTORY ${parent})
    file(COPY ${STA_DECOMP}/${dir} DESTINATION ${parent} NO_SOURCE_PERMISSIONS)
endforeach()
execute_process(COMMAND ${GIT_EXECUTABLE} init -q WORKING_DIRECTORY ${STA_STAGE} RESULT_VARIABLE rc
    OUTPUT_VARIABLE out ERROR_VARIABLE out)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "git init failed in ${STA_STAGE}:\n${out}")
endif()
foreach(patch ${STA_PATCHES})
    execute_process(COMMAND ${GIT_EXECUTABLE} apply --whitespace=nowarn ${patch}
        WORKING_DIRECTORY ${STA_STAGE} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "patch ${patch} does not apply to decomp/ at its pin:\n${out}")
    endif()
endforeach()
# The VU1 microprogram is data in a MIPS assembly file (vu1_program.s): its .word lines become a C array
# for the PC, whose assembler would read .word as 16 bits. The entry points are gfx.h's #defines.
set(vu1_s ${STA_STAGE}/src/game/gfx/vu1_program.s)
file(STRINGS ${vu1_s} vu1_lines REGEX "^[ \t]*\\.word[ \t]")
set(vu1_words "")
foreach(line ${vu1_lines})
    string(REGEX REPLACE "^[ \t]*\\.word[ \t]+" "    " line "${line}")
    string(APPEND vu1_words "${line},\n")
endforeach()
string(REGEX MATCHALL "0x[0-9A-Fa-f]+" vu1_values "${vu1_words}")
list(LENGTH vu1_values vu1_count)
if(NOT vu1_count EQUAL 3904)
    message(FATAL_ERROR "${vu1_s}: ${vu1_count} words, gfx.h's vu1_program[0xf40] wants 3904")
endif()
file(WRITE ${STA_STAGE}/src/game/gfx/vu1_program.c
    "/* Generated by CMakeLists.txt from vu1_program.s's .word lines: the VU1 microprogram. */\n"
    "#include \"game/gfx.h\"\n\nu32 vu1_program[0xf40] = {\n${vu1_words}};\n")
# and the words alone, for tests/vu1_programs_test.c
file(WRITE ${CMAKE_BINARY_DIR}/generated/vu1_program_words.inc "${vu1_words}")
# sync the staging copy into decomp_src/, leaving unchanged files (and their objects) alone
foreach(dir ${STA_COPIED})
    if(EXISTS ${STA_SRC}/${dir})
        file(CHMOD_RECURSE ${STA_SRC}/${dir}
            FILE_PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
            DIRECTORY_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    endif()
endforeach()
file(GLOB_RECURSE STA_STAGED LIST_DIRECTORIES false RELATIVE ${STA_STAGE} ${STA_STAGE}/src/* ${STA_STAGE}/include/*)
foreach(rel ${STA_STAGED})
    get_filename_component(dir ${STA_SRC}/${rel} DIRECTORY)
    file(MAKE_DIRECTORY ${dir})
    file(COPY_FILE ${STA_STAGE}/${rel} ${STA_SRC}/${rel} ONLY_IF_DIFFERENT)
endforeach()
file(GLOB_RECURSE STA_OLD LIST_DIRECTORIES true RELATIVE ${STA_SRC} ${STA_SRC}/src/* ${STA_SRC}/include/*)
foreach(rel ${STA_OLD})
    if(NOT EXISTS ${STA_STAGE}/${rel})
        file(REMOVE_RECURSE ${STA_SRC}/${rel})
    endif()
endforeach()
file(REMOVE_RECURSE ${STA_STAGE})
# decomp_src/ is generated: an edit there is lost at the next configure, so its files are read-only.
# Edit work/ instead (tools/patches.py).
foreach(dir ${STA_COPIED})
    file(CHMOD_RECURSE ${STA_SRC}/${dir}
        FILE_PERMISSIONS OWNER_READ GROUP_READ WORLD_READ
        DIRECTORY_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
endforeach()

# ---- The game, one object library per folder of src/game ------------------------------------------
# port/include comes first: its sdk/ headers stand in for the decomp's PS2 SDK headers on the PC.
file(GLOB STA_GAME_FOLDERS LIST_DIRECTORIES true RELATIVE ${STA_SRC}/src/game ${STA_SRC}/src/game/*)
set(STA_GAME_TARGETS)
foreach(folder ${STA_GAME_FOLDERS})
    if(IS_DIRECTORY ${STA_SRC}/src/game/${folder})
        file(GLOB sources CONFIGURE_DEPENDS ${STA_SRC}/src/game/${folder}/*.c)
        if(sources)
            set(target game_${folder})
            add_library(${target} OBJECT ${sources})
            list(APPEND STA_GAME_TARGETS ${target})
        endif()
    endif()
endforeach()
foreach(target ${STA_GAME_TARGETS})
    target_compile_options(${target} PRIVATE ${STA_GAME_FLAGS} ${STA_GAME_ERRORS})
    target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/port/include ${STA_SRC}/include)
    # the PS2 runtime's names, pointed at the port's (port/include/port/game_names.h)
    target_compile_options(${target} PRIVATE -include ${CMAKE_SOURCE_DIR}/port/include/port/game_names.h)
endforeach()
add_custom_target(game_code DEPENDS ${STA_GAME_TARGETS})

# ---- The SDK libraries built from the decomp's own C (patches/sce/) ---------------------------------
# They include the SDK's headers as <libgraph.h>, from include/sdk.
set(STA_SDK_TARGETS)
foreach(lib ${STA_SCE_LIBS})
    file(GLOB sources CONFIGURE_DEPENDS ${STA_SRC}/src/sce/${lib}/*.c)
    add_library(sdk_${lib} OBJECT ${sources})
    target_compile_options(sdk_${lib} PRIVATE ${STA_GAME_FLAGS} ${STA_GAME_ERRORS})
    target_include_directories(sdk_${lib} PRIVATE ${CMAKE_SOURCE_DIR}/port/include ${STA_SRC}/include/sdk
        ${STA_SRC}/include)
    list(APPEND STA_SDK_TARGETS sdk_${lib})
endforeach()

# ---- The PS2 side (port/) -------------------------------------------------------------------------
# VU1's arithmetic rounds as the mode it sets says (vu1_internal.h)
set(vu1_sources port/platform/vu1.c port/platform/vu1_programs.c port/platform/vu1_mesh.c port/platform/vu1_billboard.c
    port/platform/vu1_screen_model.c port/platform/vu1_prim.c)
set_source_files_properties(${vu1_sources} PROPERTIES COMPILE_OPTIONS "-frounding-math")
add_library(sta_port STATIC
    port/platform/memory.c
    port/platform/ee_address.c
    port/platform/ee_heap.c
    port/platform/fiber.c
    port/platform/host_time.c
    port/platform/int_divide.c
    port/platform/kernel.c
    port/platform/dmac.c
    port/platform/draw_census.c
    port/platform/draw_layers.c
    port/platform/draw_record.c
    port/platform/draw_record_check.c
    port/platform/ui_record.c
    port/platform/disc.c
    port/platform/language.c
    port/platform/disc_image.c
    port/platform/iso9660.c
    port/platform/gs.c
    port/platform/vif1.c
    ${vu1_sources}
    port/platform/png.c
    port/platform/vblank_list.c
    port/platform/picture_shrink.c
    port/platform/settings.c
    port/platform/settings_json.c
    port/platform/settings_file.c
    port/platform/controls_json.c
    port/platform/play_controls.c
    port/platform/play_input.c
    port/platform/mouse_look.c
    port/platform/widescreen.c
    port/platform/fov.c
    port/platform/pacing.c
    port/platform/auto_scale.c
    port/platform/game_speed.c
    port/platform/hud_fade.c
    port/platform/stats.c
    port/platform/automap.c
    port/platform/automap_files.c
    port/platform/automap_disc.c
    port/platform/arc_file.c
    port/platform/adaptive_sync.c
    port/platform/refresh_clock.c
    port/platform/vertex_slots.c
    port/platform/gs_squeeze.c
    port/platform/data_dir.c
    port/platform/crash_note.c
    port/platform/file_replace.c
    port/platform/lz4_block.c
    port/platform/savestate.c
    port/platform/quicksave.c
    port/platform/teleport.c
    port/platform/cheats.c
    port/platform/difficulty.c
    port/platform/quick_info.c
    port/platform/quick_load_rules.c
    port/platform/save_file.c
    port/platform/save_import.c
    port/platform/save_picture.c
    port/platform/save_slots.c
    port/platform/saves.c
    port/platform/saves_text.c
    ${CMAKE_BINARY_DIR}/version.c
    third_party/cjson/cJSON.c
    port/platform/input.c
    port/platform/key_script.c
    port/platform/key_hints.c
    port/platform/menu_mouse.c
    port/platform/stat_tips.c
    port/platform/stat_tips_text.c
    port/platform/pickup_card.c
    port/platform/dev_events.c
    port/platform/log_ring.c
    port/platform/captures.c
    port/platform/debug_at.c
    port/platform/flash_ring.c
    port/platform/flash_recorder.c
    port/platform/host_load.c
    port/platform/profile_run.c
    port/math/libvu0.c
    port/sdk/libc_ps2.c
    port/sdk/libcdvd.c
    port/sdk/stubs.c
    port/sdk/sif.c
    port/sdk/libpad.c
    port/sdk/libmc.c
    port/sdk/mc_path.c
    port/audio/ads.c
    port/audio/audio_dump.c
    port/audio/audio_feed.c
    port/audio/bgm_player.c
    port/audio/envelope.c
    port/audio/music_stream.c
    port/audio/reverb.c
    port/audio/se_bank.c
    port/audio/se_player.c
    port/audio/spu_adpcm.c
    port/audio/sound_driver.c
    port/audio/volume.c
    port/movie/mpeg2.c
    port/movie/movie_player.c
    port/movie/pss.c)
target_include_directories(sta_port PUBLIC port/include)
# The build's version (port/include/port/version.h): the release's from STA_VERSION, and the source's git commit
# written into build_rev.h at every build (tools/build_rev.cmake), as Holyland's
set(STA_VERSION "" CACHE STRING "The release's version (0.1.0); empty for a developer's build")
if(NOT STA_VERSION MATCHES "^([0-9]+(\\.[0-9]+)*)?$")
    message(FATAL_ERROR "STA_VERSION must be dotted numbers (0.1.0), not '${STA_VERSION}'")
endif()
configure_file(port/platform/version.c.in ${CMAKE_BINARY_DIR}/version.c @ONLY)
add_custom_target(sta_build_rev
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${CMAKE_BINARY_DIR}/build_rev.h -DVERSION=${STA_VERSION}
        -P ${CMAKE_SOURCE_DIR}/tools/build_rev.cmake
    BYPRODUCTS ${CMAKE_BINARY_DIR}/build_rev.h)
add_dependencies(sta_port sta_build_rev)
target_include_directories(sta_port PRIVATE ${CMAKE_BINARY_DIR})
target_include_directories(sta_port PRIVATE third_party/cjson) # settings.json (port/platform/settings_json.c)
find_package(Threads REQUIRED)
target_link_libraries(sta_port PRIVATE Threads::Threads) # the flash recorder's writer (port/platform/flash_recorder.c)
target_link_libraries(sta_port PUBLIC sta_mouse_lead)
# The profiler (docs/PROFILING.md), as Holyland's: its counters and the zones' rings (port/include/port/profile.h,
# zones.h) a library of their own, which the native renderer adds to as well; the frames worked out from the rings on
# a thread of their own (port/include/port/zone_record.hpp, frame_profiler.h); the function profiler
# (port/include/port/sampler.h), with liblzma naming the functions of stripped libraries.
add_library(sta_profile STATIC port/platform/profile.c port/platform/zones.c port/platform/thread_name.c
    port/platform/play_priority.c)
target_include_directories(sta_profile PUBLIC port/include)
target_compile_options(sta_profile PRIVATE -Wall -Wextra -Wshadow)
add_library(sta_zone_record STATIC port/platform/zone_record.cpp port/platform/frame_profiler.cpp)
target_include_directories(sta_zone_record PUBLIC port/include)
set_target_properties(sta_zone_record PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(sta_zone_record PRIVATE -Wall -Wextra -Wshadow)
target_link_libraries(sta_zone_record PUBLIC sta_profile Threads::Threads)
add_library(sta_sampler STATIC port/platform/sampler.c port/platform/sample_table.c port/platform/elf_symbols.c)
target_include_directories(sta_sampler PUBLIC port/include)
target_compile_options(sta_sampler PRIVATE -Wall -Wextra -Wshadow)
target_link_libraries(sta_sampler PUBLIC Threads::Threads)
find_package(LibLZMA QUIET)
if(LibLZMA_FOUND)
    target_compile_definitions(sta_sampler PRIVATE STA_HAVE_LZMA)
    target_link_libraries(sta_sampler PRIVATE LibLZMA::LibLZMA)
else()
    message(STATUS "liblzma not found: the profiler names only the exported functions of stripped libraries")
endif()
target_link_libraries(sta_port PUBLIC sta_profile sta_zone_record sta_sampler)
# the port's SDK stand-ins implement the decomp's SDK headers (sdk/libcdvd.h and the rest)
target_include_directories(sta_port PRIVATE ${STA_SRC}/include)
include(cmake/libchdr.cmake) # CHD disc images (port/platform/disc_image.c)
sta_add_libchdr(${CMAKE_CURRENT_SOURCE_DIR})
# paraLLEl-GS (third_party/parallel-gs, on Granite): --renderer gs
set(PARALLEL_GS_STANDALONE ON CACHE BOOL "" FORCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
add_subdirectory(third_party/parallel-gs EXCLUDE_FROM_ALL)
unset(CMAKE_POLICY_VERSION_MINIMUM)
add_library(sta_gs STATIC port/gs/gs_parallel.cpp)
target_include_directories(sta_gs PRIVATE port/include)
target_link_libraries(sta_gs PRIVATE parallel-gs)
set_target_properties(sta_gs PROPERTIES CXX_STANDARD 14)

# the native renderer (port/gs/native: Vulkan 1.1 compute, no Granite; volk loads Vulkan): --renderer native.
# Its shaders are compiled to SPIR-V headers here.
find_program(STA_GLSLANG NAMES glslangValidator glslang)
if(NOT STA_GLSLANG)
    message(FATAL_ERROR "the native renderer's shaders need glslangValidator (Fedora: glslang; Ubuntu: glslang-tools; "
                        "Windows: the Vulkan SDK), or pass -DSTA_GLSLANG=PATH")
endif()
set(native_shader_dir ${CMAKE_SOURCE_DIR}/port/gs/native/shaders)
set(native_shader_headers)
foreach(shader raster upload copy clut scanout)
    set(header ${CMAKE_BINARY_DIR}/native_shaders/${shader}_spv.h)
    add_custom_command(OUTPUT ${header}
        COMMAND ${STA_GLSLANG} -V --target-env vulkan1.1 --vn ${shader}_spv -o ${header}
            ${native_shader_dir}/${shader}.comp
        DEPENDS ${native_shader_dir}/${shader}.comp ${native_shader_dir}/common.glsl
        COMMENT "native renderer: ${shader}.comp")
    list(APPEND native_shader_headers ${header})
endforeach()
add_library(sta_native STATIC port/gs/native/gs_vulkan.c port/gs/native/gs_front.c port/gs/native/gs_swizzle.c
    port/gs/native/gs_gpu_time.c ${native_shader_headers})
target_include_directories(sta_native PRIVATE port/include port/gs/native ${CMAKE_BINARY_DIR}/native_shaders)
target_link_libraries(sta_native PRIVATE granite-volk granite-volk-headers sta_profile)

# the scene renderer (port/gs/scene, docs/SCENE_RENDERER.md: Vulkan 1.3's graphics pipeline): --renderer scene. It
# uses the native renderer's front end, memory layout, GPU timing and its upload and copy shaders.
set(scene_shader_dir ${CMAKE_SOURCE_DIR}/port/gs/scene/shaders)
set(scene_shader_headers)
foreach(shader scn_draw.vert scn_mesh.vert scn_draw.frag scn_fill.vert scn_fill.frag scn_shadow_depth.frag scn_shadow_count.vert scn_shadow_count.frag scn_shadow_apply.frag scn_spill.comp scn_decode.comp scn_scan.comp scn_fxaa.comp
               scn_smaa_edges.comp scn_smaa_weights.comp scn_smaa_blend.comp scn_levels.comp scn_filter_check.comp
               scn_screen_scanlines.comp scn_screen_crt.comp scn_screen_crt_curved.comp scn_screen_hyllian_lines.comp
               scn_screen_hyllian.comp scn_screen_retro.comp scn_model.vert scn_model.geom scn_model.frag scn_model_check.comp)
    string(REPLACE "." "_" name ${shader})
    set(header ${CMAKE_BINARY_DIR}/scene_shaders/${name}_spv.h)
    add_custom_command(OUTPUT ${header}
        COMMAND ${STA_GLSLANG} -V --target-env vulkan1.3 -I${CMAKE_SOURCE_DIR}/third_party/smaa --vn ${name}_spv -o ${header}
                ${scene_shader_dir}/${shader}
        DEPENDS ${scene_shader_dir}/${shader} ${scene_shader_dir}/scn_constants.glsl ${scene_shader_dir}/scn_filter.glsl ${scene_shader_dir}/scn_fxaa.glsl
                ${scene_shader_dir}/scn_smaa.glsl ${CMAKE_SOURCE_DIR}/third_party/smaa/SMAA.hlsl
                ${scene_shader_dir}/screen.glsl ${scene_shader_dir}/screen_main.glsl
                ${scene_shader_dir}/screen_crt_lottes.glsl ${scene_shader_dir}/screen_hyllian.glsl
                ${scene_shader_dir}/scn_model.glsl ${scene_shader_dir}/scn_surface.glsl
                ${native_shader_dir}/common.glsl
        COMMENT "scene renderer: ${shader}")
    list(APPEND scene_shader_headers ${header})
endforeach()
# instant mouse look (port/include/port/mouse_lead.h): fed by the port's mouse look and the game, read by the scene
# renderer's pictures
# the draw records' maths (native renderer step 2b): model vertices converted once, placed as VU1 would, made-up draws
# to check them by. Read by the game's record check and the scene renderer's GPU check (STA_SCENE_MODEL_CHECK).
add_library(sta_model_maths STATIC port/platform/model_maths.c port/platform/model_vertices.c
    port/platform/model_samples.c port/platform/model_texture.c
    port/platform/texture_layer.c)
target_include_directories(sta_model_maths PUBLIC port/include)
target_compile_options(sta_model_maths PRIVATE -Wall -Wextra -Wshadow)
target_link_libraries(sta_model_maths PUBLIC m)
target_link_libraries(sta_port PUBLIC sta_model_maths)
add_library(sta_mouse_lead STATIC port/platform/mouse_lead.c port/platform/world_move.c)
target_include_directories(sta_mouse_lead PUBLIC port/include)
target_link_libraries(sta_mouse_lead PUBLIC m Threads::Threads)
add_library(sta_scene_core STATIC port/gs/scene/scn_memory.cpp port/gs/scene/scn_blocks.cpp
    port/gs/scene/scn_model_motion.cpp port/gs/scene/scn_pose.cpp port/gs/scene/scn_skeleton.cpp port/gs/scene/scn_motion_check.cpp
    port/gs/scene/scn_model_mips.cpp port/gs/scene/scn_ui_motion.cpp
    port/gs/scene/scn_blend.cpp port/gs/scene/scn_build.cpp port/gs/scene/scn_between.cpp port/gs/scene/scn_shadow.cpp port/gs/native/gs_front.c port/gs/native/gs_swizzle.c
    port/platform/screen_shader.c)
target_include_directories(sta_scene_core PUBLIC port/gs/scene port/gs/native port/include)
target_link_libraries(sta_scene_core PUBLIC sta_mouse_lead sta_model_maths)
set_target_properties(sta_scene_core PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(sta_scene_core PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wshadow>)
add_library(sta_scene STATIC port/gs/scene/scn_vulkan.cpp ${scene_shader_headers})
target_include_directories(sta_scene PRIVATE port/include port/gs/native ${CMAKE_BINARY_DIR}/native_shaders
    ${CMAKE_BINARY_DIR}/scene_shaders)
target_include_directories(sta_scene SYSTEM PRIVATE third_party/smaa) # (SMAA's lookup textures)
set_target_properties(sta_scene PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(sta_scene PRIVATE -Wall -Wextra -Wshadow -Wno-missing-field-initializers) # ({sType} structs)
add_dependencies(sta_scene sta_native)
target_link_libraries(sta_scene PRIVATE sta_scene_core sta_model_maths granite-volk granite-volk-headers sta_profile)

# the GS stream's recordings (port/include/port/gs_stream.h): --record-gs, and the tools that read them
add_library(sta_gs_stream STATIC port/platform/gs_stream.c)
target_include_directories(sta_gs_stream PUBLIC port/include)
target_compile_options(sta_gs_stream PRIVATE -Wall -Wextra -Wshadow)
add_executable(gs_census tools/gs_census.c port/gs/native/gs_front.c port/gs/native/gs_swizzle.c)
target_include_directories(gs_census PRIVATE port/gs/native port/include)
target_link_libraries(gs_census PRIVATE sta_gs_stream)

target_link_libraries(sta_port PRIVATE sta_chdr sta_gs sta_native sta_scene sta_gs_stream)
# the problem report (port/include/port/problem_report.h, docs/PROBLEM_REPORTS.md): Holyland's port/report, its zip
# deflated by libchdr's miniz
add_library(sta_report STATIC port/report/problem_report.cpp port/report/system_facts.cpp port/report/pc_facts.cpp
    port/report/report_bundle.cpp port/report/report_text.cpp port/report/zip_archive.cpp)
target_include_directories(sta_report PRIVATE port/include port/report third_party/libchdr)
set_target_properties(sta_report PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(sta_report PRIVATE -Wall -Wextra -Wshadow)
# (it calls back into the port: the facts, the log, the window; CMake repeats the two static libraries)
target_link_libraries(sta_report PRIVATE sta_chdr sta_port)
if(WIN32)
    target_link_libraries(sta_report PRIVATE psapi)
endif()
target_link_libraries(sta_port PRIVATE sta_report)
if(WIN32)
    target_link_libraries(sta_port PRIVATE winmm pdh powrprof) # timeBeginPeriod (host_time.c); pdh, powrprof (host_load.c)
endif()
# the window, keyboard and gamepad on SDL3 (without it: headless only)
find_package(SDL3 CONFIG)
# The movie player and the overlay share the bundled font, including in headless tests.
include(cmake/freetype.cmake)
set(STA_UI_RES ${CMAKE_SOURCE_DIR}/port/ui/res)
if(SDL3_FOUND)
    file(GLOB_RECURSE STA_UI_FILES CONFIGURE_DEPENDS RELATIVE ${STA_UI_RES} ${STA_UI_RES}/*.rml ${STA_UI_RES}/*.rcss
         ${STA_UI_RES}/*.ttf)
else()
    set(STA_UI_FILES fonts/BarlowSemiCondensed-SemiBold.ttf)
endif()
list(TRANSFORM STA_UI_FILES PREPEND ${STA_UI_RES}/ OUTPUT_VARIABLE STA_UI_FILE_PATHS)
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/ui_assets.cpp
    COMMAND ${CMAKE_COMMAND} -DROOT=${STA_UI_RES} "-DFILES=${STA_UI_FILES}" -DOUT=${CMAKE_BINARY_DIR}/ui_assets.cpp
            -P ${CMAKE_SOURCE_DIR}/cmake/ui_assets.cmake
    DEPENDS ${STA_UI_FILE_PATHS} ${CMAKE_SOURCE_DIR}/cmake/ui_assets.cmake
    COMMENT "the overlays' files (port/ui/res)" VERBATIM)
add_library(sta_subtitles STATIC port/movie/subtitles.cpp ${CMAKE_BINARY_DIR}/ui_assets.cpp)
target_include_directories(sta_subtitles PRIVATE port/ui port/movie)
target_link_libraries(sta_subtitles PRIVATE sta_freetype)
set_target_properties(sta_subtitles PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_link_libraries(sta_port PRIVATE sta_subtitles)

if(SDL3_FOUND)
    target_sources(sta_port PRIVATE port/platform/window_sdl.c port/platform/controls_sdl.c port/audio/audio_out_sdl.c)
    target_link_libraries(sta_port PRIVATE SDL3::SDL3)
    # the F1 developer menu (port/ui, docs/DEV_MENU.md): Dear ImGui (third_party/imgui, as released) with its SDL3
    # and SDL_Renderer backends, over the window's picture
    add_library(sta_imgui STATIC
        third_party/imgui/imgui.cpp
        third_party/imgui/imgui_draw.cpp
        third_party/imgui/imgui_tables.cpp
        third_party/imgui/imgui_widgets.cpp
        third_party/imgui/backends/imgui_impl_sdl3.cpp
        third_party/imgui/backends/imgui_impl_sdlrenderer3.cpp)
    target_include_directories(sta_imgui PUBLIC third_party/imgui)
    target_link_libraries(sta_imgui PUBLIC SDL3::SDL3)
    set_target_properties(sta_imgui PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON)
    add_library(sta_ui STATIC port/ui/dev_menu.cpp port/ui/dev_menu_tabs.cpp)
    target_include_directories(sta_ui PRIVATE port/include)
    target_link_libraries(sta_ui PRIVATE sta_imgui)
    set_target_properties(sta_ui PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    target_compile_options(sta_ui PRIVATE -Wall -Wextra)
    target_link_libraries(sta_port PRIVATE sta_ui)
    # the overlays (port/ui, port/include/port/overlay.h): the player menu (F1), the profiler (Shift+P) and the
    # notices, in RmlUi
    # (third_party/rmlui, with FreeType) drawn on the window's SDL_Renderer, their files (port/ui/res) carried inside
    include(cmake/rmlui.cmake)
    # The keyboard's keys and the mouse's buttons as pictures, as Holyland's (port/ui/key_pictures.h, key_glyphs.hpp)
    add_library(sta_key_pictures STATIC port/ui/key_pictures.cpp port/ui/key_letters.cpp port/ui/key_glyphs.cpp)
    target_include_directories(sta_key_pictures PUBLIC port/ui)
    set_target_properties(sta_key_pictures PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    add_library(sta_overlay STATIC port/ui/overlay.cpp port/ui/ui_render.cpp port/ui/ui_ties.cpp
        port/ui/profiler_overlay.cpp port/ui/profiler_charts.cpp port/ui/frame_snapshot.cpp port/ui/run_snapshot.cpp
        port/ui/player_menu.cpp port/ui/menu_model.cpp port/ui/settings_rows.cpp port/ui/setting_row.cpp
        port/ui/setup_model.cpp port/ui/setup_pages.cpp port/ui/setup_view.cpp
        port/ui/rows_rml.cpp port/ui/stats_overlay.cpp port/ui/stats_text.cpp
        port/ui/automap_view.cpp port/ui/automap_draw.cpp port/ui/automap_chart.cpp port/ui/automap_places.cpp port/ui/pad_glyphs.cpp port/ui/menu_hint.cpp port/ui/overlay_check.cpp)
    target_include_directories(sta_overlay PRIVATE port/include port/ui)
    # (it calls back into the port: the host's load, the profile run, the log; CMake repeats the two static libraries)
    target_link_libraries(sta_overlay PRIVATE sta_subtitles sta_rmlui SDL3::SDL3 sta_zone_record sta_sampler sta_port sta_key_pictures)
    set_target_properties(sta_overlay PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON) # (the menu's std::span)
    target_compile_options(sta_overlay PRIVATE -Wall -Wextra -Wshadow)
    target_link_libraries(sta_port PRIVATE sta_overlay)
else()
    message(STATUS "SDL3 not found: no window (headless only)")
    target_sources(sta_port PRIVATE port/platform/window_none.c port/platform/controls_none.c
                   port/audio/audio_out_none.c)
endif()

# ---- The program --------------------------------------------------------------------------------
# the game's main is the EE main thread's entry (port/platform/main_host.c runs it)
set_source_files_properties(${STA_SRC}/src/game/core/game_main.c PROPERTIES
    COMPILE_DEFINITIONS "main=sta_game_main")
set(STA_OBJECTS)
foreach(target ${STA_GAME_TARGETS} ${STA_SDK_TARGETS})
    list(APPEND STA_OBJECTS $<TARGET_OBJECTS:${target}>)
endforeach()
# Save states (port/platform/savestate.c) copy the globals of the game and of the SDK built from the decomp as one
# block of the program's image: their objects are linked between two markers, which the linker keeps in that order.
# The program is linked at a fixed address (no ASLR), so that a state's pointers to the program's code and data hold
# in the next run of the same build.
add_library(sta_state_begin OBJECT port/platform/state_begin.c)
add_library(sta_state_end OBJECT port/platform/state_end.c)
add_executable(citadel port/platform/main_host.c $<TARGET_OBJECTS:sta_state_begin> ${STA_OBJECTS}
    $<TARGET_OBJECTS:sta_state_end>)
if(WIN32)
    target_link_options(citadel PRIVATE -Wl,--disable-dynamicbase)
else()
    target_link_options(citadel PRIVATE -no-pie)
endif()
target_link_libraries(citadel PRIVATE sta_port m)
if(SDL3_FOUND AND WIN32)
    # the SDL3.dll of the MinGW package beside the programs, by one rule (as Zeptar's): citadel and the tests that
    # link SDL3 (ui_pad_glyphs, ui_menu_hint, settings) then start without it on the PATH. Without it CI's ctest
    # stopped at ui_pad_glyphs, the first of them, for hours (Windows's missing-DLL error box, which nobody closes).
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/SDL3.dll
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3> ${CMAKE_BINARY_DIR}/SDL3.dll
        DEPENDS $<TARGET_FILE:SDL3::SDL3>
        COMMENT "Copying SDL3.dll")
    add_custom_target(sta_sdl3_dll ALL DEPENDS ${CMAKE_BINARY_DIR}/SDL3.dll)
    add_dependencies(citadel sta_sdl3_dll)
endif()

# ---- Tests ------------------------------------------------------------------------------------------
enable_testing()
add_executable(ads_test tests/ads_test.c port/audio/ads.c)
target_include_directories(ads_test PRIVATE port/include)
add_test(NAME ads COMMAND ads_test)
add_executable(file_replace_test tests/file_replace_test.c port/platform/file_replace.c)
target_include_directories(file_replace_test PRIVATE port/include)
add_test(NAME file_replace COMMAND file_replace_test)
add_executable(widescreen_test tests/widescreen_test.c)
target_include_directories(widescreen_test PRIVATE port/include)
add_test(NAME widescreen COMMAND widescreen_test)
add_executable(mouse_look_test tests/mouse_look_test.c port/platform/mouse_look.c port/platform/mouse_lead.c)
target_include_directories(mouse_look_test PRIVATE port/include)
target_link_libraries(mouse_look_test PRIVATE m Threads::Threads)
add_test(NAME mouse_look COMMAND mouse_look_test)
add_executable(gs_squeeze_test tests/gs_squeeze_test.c port/platform/gs_squeeze.c)
target_include_directories(gs_squeeze_test PRIVATE port/include)
add_test(NAME gs_squeeze COMMAND gs_squeeze_test)
add_executable(fov_test tests/fov_test.c port/platform/fov.c)
target_include_directories(fov_test PRIVATE port/include)
target_link_libraries(fov_test PRIVATE m)
add_test(NAME fov COMMAND fov_test)
add_executable(screen_shader_test tests/screen_shader_test.c port/platform/screen_shader.c)
target_include_directories(screen_shader_test PRIVATE port/include)
add_test(NAME screen_shader COMMAND screen_shader_test)
add_executable(pacing_test tests/pacing_test.c port/platform/pacing.c port/platform/adaptive_sync.c)
target_include_directories(pacing_test PRIVATE port/include)
target_link_libraries(pacing_test PRIVATE m)
add_test(NAME pacing COMMAND pacing_test)
add_executable(auto_scale_test tests/auto_scale_test.c port/platform/auto_scale.c)
target_include_directories(auto_scale_test PRIVATE port/include)
add_test(NAME auto_scale COMMAND auto_scale_test)
add_executable(game_speed_test tests/game_speed_test.c port/platform/game_speed.c tests/game_speed_stubs.c)
target_include_directories(game_speed_test PRIVATE port/include)
target_link_libraries(game_speed_test PRIVATE m)
add_test(NAME game_speed COMMAND game_speed_test)
add_executable(hud_fade_test tests/hud_fade_test.c port/platform/hud_fade.c)
target_include_directories(hud_fade_test PRIVATE port/include)
target_link_libraries(hud_fade_test PRIVATE m)
add_test(NAME hud_fade COMMAND hud_fade_test)
add_executable(volume_test tests/volume_test.c port/audio/volume.c)
target_include_directories(volume_test PRIVATE port/include)
target_link_libraries(volume_test PRIVATE m)
add_test(NAME volume COMMAND volume_test)
add_executable(stats_test tests/stats_test.c port/platform/stats.c)
target_include_directories(stats_test PRIVATE port/include)
add_test(NAME stats COMMAND stats_test)
add_executable(automap_test tests/automap_test.c port/platform/automap.c)
target_include_directories(automap_test PRIVATE port/include)
target_link_libraries(automap_test PRIVATE m)
add_test(NAME automap COMMAND automap_test)
add_executable(arc_file_test tests/arc_file_test.c port/platform/arc_file.c)
target_include_directories(arc_file_test PRIVATE port/include)
target_compile_options(arc_file_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME arc_file COMMAND arc_file_test)
add_executable(teleport_test tests/teleport_test.c port/platform/teleport.c)
target_include_directories(teleport_test PRIVATE port/include)
target_compile_options(teleport_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME teleport COMMAND teleport_test)
add_executable(cheats_test tests/cheats_test.c port/platform/cheats.c)
target_include_directories(cheats_test PRIVATE port/include)
target_compile_options(cheats_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME cheats COMMAND cheats_test)
add_executable(difficulty_test tests/difficulty_test.c port/platform/difficulty.c)
target_include_directories(difficulty_test PRIVATE port/include)
target_compile_options(difficulty_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME difficulty COMMAND difficulty_test)
add_executable(even_diagonals_test tests/even_diagonals_test.c)
target_include_directories(even_diagonals_test PRIVATE port/include)
target_compile_options(even_diagonals_test PRIVATE -Wall -Wextra -Wshadow)
target_link_libraries(even_diagonals_test PRIVATE m)
add_test(NAME even_diagonals COMMAND even_diagonals_test)
add_executable(draw_census_test tests/draw_census_test.c port/platform/draw_census.c)
target_include_directories(draw_census_test PRIVATE port/include)
target_compile_options(draw_census_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME draw_census COMMAND draw_census_test)
add_executable(draw_layers_test tests/draw_layers_test.c port/platform/draw_layers.c)
target_include_directories(draw_layers_test PRIVATE port/include)
target_compile_options(draw_layers_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME draw_layers COMMAND draw_layers_test)
add_executable(draw_record_test tests/draw_record_test.c port/platform/draw_record.c port/platform/world_move.c port/platform/draw_record_check.c
    port/platform/draw_census.c port/platform/ui_record.c)
target_include_directories(draw_record_test PRIVATE port/include port/platform)
target_link_libraries(draw_record_test PRIVATE sta_model_maths m)
target_compile_options(draw_record_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME draw_record COMMAND draw_record_test)

add_executable(ui_record_test tests/ui_record_test.c port/platform/ui_record.c)
target_include_directories(ui_record_test PRIVATE port/include)
target_compile_options(ui_record_test PRIVATE -Wall -Wextra -Wshadow)
target_link_libraries(ui_record_test PRIVATE m)
add_test(NAME ui_record COMMAND ui_record_test)
add_executable(model_texture_test tests/model_texture_test.cpp)
target_link_libraries(model_texture_test PRIVATE sta_scene_core)
set_target_properties(model_texture_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
add_test(NAME model_texture COMMAND model_texture_test)
add_executable(ui_state_test tests/ui_state_test.cpp)
target_link_libraries(ui_state_test PRIVATE sta_scene_core)
set_target_properties(ui_state_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
add_test(NAME ui_state COMMAND ui_state_test)
add_executable(texture_layer_test tests/texture_layer_test.c port/platform/texture_layer.c)
target_include_directories(texture_layer_test PRIVATE port/include)
add_test(NAME texture_layer COMMAND texture_layer_test)
add_executable(mouse_lead_test tests/mouse_lead_test.c port/platform/mouse_lead.c port/math/libvu0.c)
target_include_directories(mouse_lead_test PRIVATE port/include)
target_compile_options(mouse_lead_test PRIVATE -Wall -Wextra -Wshadow)
target_link_libraries(mouse_lead_test PRIVATE m Threads::Threads)
add_test(NAME mouse_lead COMMAND mouse_lead_test)
# the problem report's parts (port/report/report_text.hpp, zip_archive.hpp, report_bundle.hpp): redaction, the issue
# link and its cutting, a log's start and end, a zip read back, a bundle's redaction and saves budget
add_executable(report_test tests/report_test.cpp port/report/report_text.cpp port/report/zip_archive.cpp
               port/report/report_bundle.cpp)
target_include_directories(report_test PRIVATE port/report third_party/libchdr)
target_link_libraries(report_test PRIVATE sta_chdr)
set_target_properties(report_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(report_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME report COMMAND report_test)
# the player menu's moving about (port/ui/menu_model.hpp): Holyland's, with its test
add_executable(ui_menu_test tests/ui_menu_test.cpp port/ui/menu_model.cpp)
target_include_directories(ui_menu_test PRIVATE port/ui)
set_target_properties(ui_menu_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(ui_menu_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME ui_menu COMMAND ui_menu_test)
if(SDL3_FOUND) # (SDL's controller types and labels)
    add_executable(ui_pad_glyphs_test tests/ui_pad_glyphs_test.cpp port/ui/pad_glyphs.cpp)
    target_include_directories(ui_pad_glyphs_test PRIVATE port/ui port/include)
    target_link_libraries(ui_pad_glyphs_test PRIVATE SDL3::SDL3)
    set_target_properties(ui_pad_glyphs_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    target_compile_options(ui_pad_glyphs_test PRIVATE -Wall -Wextra -Wshadow)
    add_test(NAME ui_pad_glyphs COMMAND ui_pad_glyphs_test)
    add_executable(ui_menu_hint_test tests/ui_menu_hint_test.cpp port/ui/menu_hint.cpp port/ui/pad_glyphs.cpp)
    target_include_directories(ui_menu_hint_test PRIVATE port/ui port/include)
    target_link_libraries(ui_menu_hint_test PRIVATE SDL3::SDL3 sta_key_pictures)
    add_executable(ui_key_glyphs_test tests/ui_key_glyphs_test.cpp)
    target_link_libraries(ui_key_glyphs_test PRIVATE sta_key_pictures)
    set_target_properties(ui_key_glyphs_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    target_compile_options(ui_key_glyphs_test PRIVATE -Wall -Wextra -Wshadow)
    add_test(NAME ui_key_glyphs COMMAND ui_key_glyphs_test)
    set_target_properties(ui_menu_hint_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    target_compile_options(ui_menu_hint_test PRIVATE -Wall -Wextra -Wshadow)
    add_test(NAME ui_menu_hint COMMAND ui_menu_hint_test)
endif()
add_executable(ui_rows_test tests/ui_rows_test.cpp port/ui/menu_model.cpp port/ui/setting_row.cpp port/ui/rows_rml.cpp
               port/platform/controls_none.c)
target_include_directories(ui_rows_test PRIVATE port/ui port/include)
set_target_properties(ui_rows_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(ui_rows_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME ui_rows COMMAND ui_rows_test)
add_executable(ui_setup_test tests/ui_setup_test.cpp port/ui/setup_model.cpp port/ui/setup_pages.cpp
               port/ui/menu_model.cpp port/ui/setting_row.cpp port/platform/controls_none.c)
target_include_directories(ui_setup_test PRIVATE port/ui port/include)
set_target_properties(ui_setup_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(ui_setup_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME ui_setup COMMAND ui_setup_test)
add_executable(ui_stats_test tests/ui_stats_test.cpp port/ui/stats_text.cpp port/ui/rows_rml.cpp)
target_include_directories(ui_stats_test PRIVATE port/ui port/include)
set_target_properties(ui_stats_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(ui_stats_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME ui_stats COMMAND ui_stats_test)
add_executable(ui_automap_test tests/ui_automap_test.cpp port/ui/automap_draw.cpp port/ui/automap_chart.cpp
    port/ui/automap_places.cpp)
target_include_directories(ui_automap_test PRIVATE port/ui port/include)
set_target_properties(ui_automap_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(ui_automap_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME ui_automap COMMAND ui_automap_test)
add_executable(adaptive_sync_test tests/adaptive_sync_test.c port/platform/adaptive_sync.c)
target_include_directories(adaptive_sync_test PRIVATE port/include)
add_test(NAME adaptive_sync COMMAND adaptive_sync_test)
add_executable(refresh_clock_test tests/refresh_clock_test.c port/platform/refresh_clock.c)
target_include_directories(refresh_clock_test PRIVATE port/include)
target_link_libraries(refresh_clock_test PRIVATE m)
add_test(NAME refresh_clock COMMAND refresh_clock_test)
add_executable(vertex_slots_test tests/vertex_slots_test.c port/platform/vertex_slots.c)
target_include_directories(vertex_slots_test PRIVATE port/include)
add_test(NAME vertex_slots COMMAND vertex_slots_test)
add_executable(save_slots_test tests/save_slots_test.c port/platform/save_file.c port/platform/save_slots.c
    port/platform/save_import.c port/platform/save_picture.c port/platform/quick_info.c port/platform/data_dir.c
    port/platform/file_replace.c)
target_include_directories(save_slots_test PRIVATE port/include)
add_test(NAME save_slots COMMAND save_slots_test)
add_executable(quick_info_test tests/quick_info_test.c port/platform/quick_info.c)
target_include_directories(quick_info_test PRIVATE port/include)
add_test(NAME quick_info COMMAND quick_info_test)
add_executable(quick_load_rules_test tests/quick_load_rules_test.c port/platform/quick_load_rules.c)
target_include_directories(quick_load_rules_test PRIVATE port/include)
add_test(NAME quick_load_rules COMMAND quick_load_rules_test)
add_executable(memory_card_test tests/memory_card_test.c port/sdk/libmc.c port/sdk/mc_path.c
    port/platform/file_replace.c)
target_include_directories(memory_card_test PRIVATE port/include ${STA_SRC}/include)
add_test(NAME memory_card COMMAND memory_card_test)
add_executable(data_dir_test tests/data_dir_test.c port/platform/data_dir.c)
target_include_directories(data_dir_test PRIVATE port/include)
add_test(NAME data_dir COMMAND data_dir_test)
add_executable(se_bank_test tests/se_bank_test.c port/audio/se_bank.c port/audio/spu_adpcm.c)
target_include_directories(se_bank_test PRIVATE port/include)
add_test(NAME se_bank COMMAND se_bank_test)
add_executable(envelope_test tests/envelope_test.c port/audio/envelope.c)
target_include_directories(envelope_test PRIVATE port/include)
target_compile_options(envelope_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME envelope COMMAND envelope_test)
add_executable(reverb_test tests/reverb_test.c port/audio/reverb.c)
target_include_directories(reverb_test PRIVATE port/include)
target_compile_options(reverb_test PRIVATE -Wall -Wextra -Wshadow)
target_link_libraries(reverb_test PRIVATE m)
add_test(NAME reverb COMMAND reverb_test)
add_executable(se_player_menu_test tests/se_player_menu_test.c port/audio/se_player.c port/audio/se_bank.c
    port/audio/envelope.c port/audio/reverb.c port/audio/spu_adpcm.c port/audio/audio_feed.c port/platform/game_speed.c tests/game_speed_stubs.c)
target_include_directories(se_player_menu_test PRIVATE port/include)
target_link_libraries(se_player_menu_test PRIVATE m)
add_test(NAME se_player_menu COMMAND se_player_menu_test)
add_executable(bgm_player_test tests/bgm_player_test.c port/audio/bgm_player.c port/audio/spu_adpcm.c
    port/audio/audio_out_none.c port/audio/audio_dump.c port/audio/audio_feed.c port/platform/game_speed.c
    tests/game_speed_stubs.c tests/audio_dump_stubs.c)
target_include_directories(bgm_player_test PRIVATE port/include)
target_link_libraries(bgm_player_test PRIVATE m)
add_test(NAME bgm_player COMMAND bgm_player_test)
add_executable(audio_feed_test tests/audio_feed_test.c port/audio/audio_feed.c port/audio/audio_dump.c
    port/audio/audio_out_none.c)
target_include_directories(audio_feed_test PRIVATE port/include)
target_link_libraries(audio_feed_test PRIVATE m)
add_test(NAME audio_feed COMMAND audio_feed_test)
# the native renderer's front end and memory layout (the layout checked against paraLLEl-GS's, which only the
# test includes)
add_executable(gs_front_test tests/gs_front_test.c port/gs/native/gs_front.c port/gs/native/gs_swizzle.c)
target_include_directories(gs_front_test PRIVATE port/gs/native port/include)
add_test(NAME gs_front COMMAND gs_front_test)
add_executable(gs_swizzle_test tests/gs_swizzle_test.cpp port/gs/native/gs_swizzle.c)
target_include_directories(gs_swizzle_test PRIVATE port/gs/native third_party/parallel-gs/gs
    third_party/parallel-gs/Granite/math third_party/parallel-gs/Granite/third_party/khronos/vulkan-headers/include)
set_target_properties(gs_swizzle_test PROPERTIES CXX_STANDARD 17)
add_test(NAME gs_swizzle COMMAND gs_swizzle_test)
add_executable(pss_test tests/pss_test.c port/movie/pss.c)
target_include_directories(pss_test PRIVATE port/include)
add_test(NAME pss COMMAND pss_test)
add_executable(ee_address_test tests/ee_address_test.c)
target_link_libraries(ee_address_test PRIVATE sta_port)
add_test(NAME ee_address COMMAND ee_address_test)
add_executable(ee_heap_test tests/ee_heap_test.c)
target_link_libraries(ee_heap_test PRIVATE sta_port)
add_test(NAME ee_heap COMMAND ee_heap_test)
add_executable(input_test tests/input_test.c port/platform/input.c)
target_include_directories(input_test PRIVATE port/include)
add_test(NAME input COMMAND input_test)
add_executable(log_ring_test tests/log_ring_test.c port/platform/log_ring.c)
target_include_directories(log_ring_test PRIVATE port/include)
add_test(NAME log_ring COMMAND log_ring_test)
# the flash recorder's ring: how many pictures, which slot (port/include/port/flash_ring.h)
add_executable(flash_ring_test tests/flash_ring_test.c port/platform/flash_ring.c)
target_include_directories(flash_ring_test PRIVATE port/include)
target_compile_options(flash_ring_test PRIVATE -Wall -Wextra -Wshadow)
if(NOT WIN32)
    target_link_libraries(flash_ring_test PRIVATE m)
endif()
add_test(NAME flash_ring COMMAND flash_ring_test)
# The profiler, from Holyland's tests: its clock and GPU table (port/include/port/profile.h); the zones' rings read
# while written, and the frames worked out from them (zones.h, zone_record.hpp); the function profiler's stacks and
# symbols (sampler.h); the overlay's copy of the record (port/ui/frame_snapshot.hpp)
add_executable(profile_test tests/profile_test.c)
target_link_libraries(profile_test PRIVATE sta_profile)
add_test(NAME profile COMMAND profile_test)
add_executable(zones_test tests/zones_test.cpp)
target_link_libraries(zones_test PRIVATE sta_zone_record)
set_target_properties(zones_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(zones_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME zones COMMAND zones_test)
add_executable(sampler_test tests/sampler_test.c)
target_link_libraries(sampler_test PRIVATE sta_sampler)
target_compile_options(sampler_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME sampler COMMAND sampler_test)
add_executable(ui_frame_snapshot_test tests/ui_frame_snapshot_test.cpp port/ui/frame_snapshot.cpp)
target_include_directories(ui_frame_snapshot_test PRIVATE port/ui)
target_link_libraries(ui_frame_snapshot_test PRIVATE sta_zone_record)
set_target_properties(ui_frame_snapshot_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(ui_frame_snapshot_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME ui_frame_snapshot COMMAND ui_frame_snapshot_test)
add_executable(mc_path_test tests/mc_path_test.c port/sdk/mc_path.c)
target_include_directories(mc_path_test PRIVATE port/include)
add_test(NAME mc_path COMMAND mc_path_test)
add_executable(png_test tests/png_test.c port/platform/png.c)
target_include_directories(png_test PRIVATE port/include)
add_test(NAME png COMMAND png_test ${CMAKE_CURRENT_BINARY_DIR}/png_test.png)
add_executable(vblank_list_test tests/vblank_list_test.c port/platform/vblank_list.c)
target_include_directories(vblank_list_test PRIVATE port/include)
add_test(NAME vblank_list COMMAND vblank_list_test)
add_executable(picture_shrink_test tests/picture_shrink_test.c port/platform/picture_shrink.c)
target_include_directories(picture_shrink_test PRIVATE port/include)
add_test(NAME picture_shrink COMMAND picture_shrink_test)
add_executable(settings_file_test tests/settings_file_test.c port/platform/settings_file.c
    port/platform/file_replace.c third_party/cjson/cJSON.c)
target_include_directories(settings_file_test PRIVATE port/include third_party/cjson)
target_link_libraries(settings_file_test PRIVATE m)
add_test(NAME settings_file COMMAND settings_file_test)
add_executable(settings_test tests/settings_test.c port/platform/settings_json.c port/platform/screen_shader.c
    port/platform/pacing.c port/platform/adaptive_sync.c port/platform/game_speed.c tests/game_speed_stubs.c
    port/platform/controls_json.c port/platform/play_controls.c
               third_party/cjson/cJSON.c)
target_include_directories(settings_test PRIVATE port/include third_party/cjson)
target_link_libraries(settings_test PRIVATE m) # (pacing.c)
if(SDL3_FOUND) # the controls' names are SDL's
    target_sources(settings_test PRIVATE port/platform/controls_sdl.c port/platform/key_script.c
                   port/platform/key_hints.c port/platform/menu_mouse.c)
    target_link_libraries(settings_test PRIVATE SDL3::SDL3)
    target_compile_definitions(settings_test PRIVATE CITADEL_TEST_CONTROLS=1)
else()
    target_sources(settings_test PRIVATE port/platform/controls_none.c)
endif()
add_test(NAME settings COMMAND settings_test)
add_executable(language_test tests/language_test.c port/platform/language.c)
target_include_directories(language_test PRIVATE port/include port/movie)
target_link_libraries(language_test PRIVATE sta_subtitles)
add_test(NAME language COMMAND language_test)
# the mouse in the game's menus (port/include/port/menu_mouse.h)
add_executable(menu_mouse_test tests/menu_mouse_test.c port/platform/menu_mouse.c)
target_include_directories(menu_mouse_test PRIVATE port/include)
target_compile_options(menu_mouse_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME menu_mouse COMMAND menu_mouse_test)
# the tooltips over its stats (port/include/port/stat_tips.h)
add_executable(stat_tips_test tests/stat_tips_test.c port/platform/stat_tips.c port/platform/menu_mouse.c)
target_include_directories(stat_tips_test PRIVATE port/include)
target_compile_options(stat_tips_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME stat_tips COMMAND stat_tips_test)
# the pick-up card (port/include/port/pickup_card.h)
add_executable(pickup_card_test tests/pickup_card_test.c port/platform/pickup_card.c port/platform/stat_tips_text.c)
target_include_directories(pickup_card_test PRIVATE port/include)
target_compile_options(pickup_card_test PRIVATE -Wall -Wextra -Wshadow)
add_test(NAME pickup_card COMMAND pickup_card_test)
if(SDL3_FOUND) # the play actions' presets (port/include/port/play_controls.h): each plays as the game's Control Type
    add_executable(play_controls_test tests/play_controls_test.c port/platform/play_controls.c
                   port/platform/controls_sdl.c port/platform/key_script.c port/platform/key_hints.c
                   port/platform/menu_mouse.c)
    target_include_directories(play_controls_test PRIVATE port/include)
    target_link_libraries(play_controls_test PRIVATE SDL3::SDL3)
    target_compile_options(play_controls_test PRIVATE -Wall -Wextra -Wshadow)
    add_test(NAME play_controls COMMAND play_controls_test)
    # the player's keys in the game's help lines (port/include/port/key_hints.h)
    add_executable(key_hints_test tests/key_hints_test.c port/platform/key_hints.c port/platform/play_controls.c
                   port/platform/controls_sdl.c port/platform/key_script.c port/platform/menu_mouse.c)
    target_include_directories(key_hints_test PRIVATE port/include)
    target_link_libraries(key_hints_test PRIVATE SDL3::SDL3)
    target_compile_options(key_hints_test PRIVATE -Wall -Wextra -Wshadow)
    add_test(NAME key_hints COMMAND key_hints_test)
endif()
add_executable(libc_ps2_test tests/libc_ps2_test.c port/sdk/libc_ps2.c)
target_include_directories(libc_ps2_test PRIVATE port/include)
add_test(NAME libc_ps2 COMMAND libc_ps2_test)
add_executable(vu1_programs_test tests/vu1_programs_test.c ${vu1_sources} port/platform/vif1.c port/platform/draw_census.c
    port/platform/draw_record.c port/platform/world_move.c port/platform/draw_record_check.c port/platform/ui_record.c)
target_include_directories(vu1_programs_test PRIVATE port/include ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(vu1_programs_test PRIVATE sta_model_maths m)
add_test(NAME vu1_programs COMMAND vu1_programs_test)
# the draw records' maths against VU1's mesh programs, on made-up draws in every mode (port/include/port/model_maths.h)
add_executable(model_maths_test tests/model_maths_test.c ${vu1_sources} port/platform/vif1.c port/platform/draw_census.c
    port/platform/ui_record.c)
target_include_directories(model_maths_test PRIVATE port/include ${CMAKE_BINARY_DIR}/generated)
target_compile_options(model_maths_test PRIVATE -Wall -Wextra -Wshadow)
target_link_libraries(model_maths_test PRIVATE sta_model_maths m)
add_test(NAME model_maths COMMAND model_maths_test)
add_executable(render_size_test tests/render_size_test.cpp)
target_include_directories(render_size_test PRIVATE port/gs/scene)
set_target_properties(render_size_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
add_test(NAME render_size COMMAND render_size_test)

add_executable(model_mips_test tests/model_mips_test.cpp)
target_link_libraries(model_mips_test PRIVATE sta_scene_core)
set_target_properties(model_mips_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
add_test(NAME model_mips COMMAND model_mips_test)

add_executable(model_motion_test tests/model_motion_test.cpp)
target_link_libraries(model_motion_test PRIVATE sta_scene_core)
set_target_properties(model_motion_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
add_test(NAME model_motion COMMAND model_motion_test)
add_executable(skeleton_test tests/skeleton_test.cpp)
target_link_libraries(skeleton_test PRIVATE sta_scene_core)
set_target_properties(skeleton_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
add_test(NAME skeleton COMMAND skeleton_test)

add_executable(ui_motion_test tests/ui_motion_test.cpp)
target_link_libraries(ui_motion_test PRIVATE sta_scene_core)
set_target_properties(ui_motion_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
add_test(NAME ui_motion COMMAND ui_motion_test)

add_executable(scn_core_test tests/scn_core_test.cpp)
target_link_libraries(scn_core_test PRIVATE sta_scene_core)
set_target_properties(scn_core_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
add_test(NAME scn_core COMMAND scn_core_test)
add_executable(vu0_macro_test tests/vu0_macro_test.c)
target_link_libraries(vu0_macro_test PRIVATE sta_port m)
add_test(NAME vu0_macro COMMAND vu0_macro_test)
# the 64-bit layout check: structs laid over disc data keep the PS2's layout (tools/layout_check.py)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND AND CMAKE_C_COMPILER_ID STREQUAL "Clang")
    add_test(NAME layout_check COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/layout_check.py
        --build ${CMAKE_BINARY_DIR})
endif()
# the byte-offset check: no PC-compiled game code finds a value by a PS2 byte count (tools/offset_check.py)
find_program(STA_CLANG_QUERY NAMES clang-query clang-query-22 clang-query-21 clang-query-20 clang-query-19 clang-query-18)
if(Python3_FOUND AND STA_CLANG_QUERY AND CMAKE_C_COMPILER_ID STREQUAL "Clang")
    add_test(NAME offset_check COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/offset_check.py
        --build ${CMAKE_BINARY_DIR})
endif()

# gs_replay (tools/gs_replay.c): a --record-gs recording played into a renderer without the game
add_executable(gs_replay tools/gs_replay.c port/platform/draw_census.c port/platform/png.c port/platform/host_time.c
    port/platform/pacing.c port/platform/adaptive_sync.c)
target_include_directories(gs_replay PRIVATE port/include)
target_link_libraries(gs_replay PRIVATE sta_scene sta_native sta_gs sta_gs_stream sta_profile m)
if(WIN32)
    target_link_libraries(gs_replay PRIVATE winmm) # timeBeginPeriod (host_time.c)
endif()
set_target_properties(gs_replay PROPERTIES LINKER_LANGUAGE CXX)
