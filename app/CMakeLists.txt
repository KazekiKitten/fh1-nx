# Forza Horizon 1 for the Nintendo Switch (FH1-nx): the title NRO.
#
# FH1's recompiled code (../generated, produced with Pinyon Shift's ShiftGlue generator) on the merged SDK
# (~/Port/sdk-fh1nx, branch fh1-nx-switch: ShiftGlue + sa2-nx's Horizon layer; docs/sdk-merge.md). Step 2.2 (docs/plan.md):
# the game with the SDK's null renderer, before the deko3d renderer and Pinyon Shift's host code come in.
#
#   tools/switch/build_title.sh            (configures out/nx-title and builds out/nx-title/fh1nx.nro)

cmake_minimum_required(VERSION 3.25)
project(fh1nx LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT REXGLUE_PLATFORM_SWITCH)
    message(FATAL_ERROR "app/ builds the Switch NRO only (toolchain tools/switch/cmake/switch-devkitA64.cmake, or tools/switch2/cmake/switch2-devkitA64.cmake)")
endif()

# devkitA64 GCC 16.1's early register allocation breaks the two-register table lookups of the NEON vperm helper (found
# in peggle2-nx, kept off in renut-nx). fh1nx-ffmpeg2 has 24 lookups indexed by their own table in 4 translated functions
# (sub_881ED974, sub_881EE1D0, sub_891F4634, sub_891F4E90). Before the SDK, so its libraries and the LTO link get it.
add_compile_options(-mearly-ra=none -mno-outline-atomics)
add_link_options(-mearly-ra=none -mno-outline-atomics)

option(FH1_TITLE_UPDATE_V4 "Build for Title Update 4 (USA 0.0.0.10 + TU4 .xexp patches)" OFF)
if(FH1_TITLE_UPDATE_V4)
    set(_fh1_default_generated_root "${CMAKE_CURRENT_SOURCE_DIR}/../generated-v4")
    set(FH1_TARGET fh1nx_v4)
else()
    set(_fh1_default_generated_root "${CMAKE_CURRENT_SOURCE_DIR}/../generated")
    set(FH1_TARGET fh1nx)
endif()

set(REXSDK_DIR "$ENV{HOME}/Port/sdk-fh1nx" CACHE PATH "The merged ReXGlue SDK (sdk-fh1nx worktree)")
set(FH1_GENERATED_ROOT "${_fh1_default_generated_root}" CACHE PATH "FH1's generated trees")
set(REXGLUE_SWITCH_NO_NVK ON CACHE BOOL "FH1-nx draws with deko3d, never NVK" FORCE)
add_subdirectory("${REXSDK_DIR}" rexglue-sdk EXCLUDE_FROM_ALL)

# The generated headers get the merged SDK's GCC macros (tools/switch/fix_generated_pch.py; idempotent).
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(_fh1_trees default speech xmedia)
set(_fh1_pchs)
foreach(_tree IN LISTS _fh1_trees)
    list(APPEND _fh1_pchs "${FH1_GENERATED_ROOT}/${_tree}/pinyon_shift_pch.h")
endforeach()
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/switch/fix_generated_pch.py"
                        ${_fh1_pchs}
                RESULT_VARIABLE _fh1_pch_result)
if(_fh1_pch_result)
    message(FATAL_ERROR "fix_generated_pch.py failed")
endif()
if(FH1_TITLE_UPDATE_V4)
    # Title Update 4: route TU4-verified Forza Live, photo/livery, and FH1RE Tier 1+2 guest function overrides.
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/switch/route_host_overrides.py"
                            "${FH1_GENERATED_ROOT}/default"
                            8241D948 8294CF88 82915B58 825D3860 82927160 82699E48
                            8292CFF8 829269E8 8291AEA0 82931F10 82915DF0 82633570
                            82930AF8 82928648 825DEDD8 82927530 82920608 825E8608
                            82497228 8242A618 82606930 826006E0 82600710 824FEB18 82E128B8
                            82614850 82CF45C8 827DBE70 825B63B8 8254C450 82D53420 825AC118
                            82D37380 824A1E40 82419270 826164D0 824AB6C8
                            82423000 82423490 82F1D3F0 82D83820 82D83958
                            82D5D538 825B7FA0 82E9C3B8 825FCC28
                            82DDF430 82DE3D10 82DED298 82DEF860 82DF0DA0 82DF11A0 82DF1478 82DF8E78 82DFC608
                            82525C98 825D2528 825CBBD8 826EFFC8 829128B8 82913530
                            82EB99E0 8246FE78 8246FAA8 824701B8 824710D0 82470E00 82DCD8D0
                            82EEF5B8 8308FBA8 83005CD0 82F21568
                            82416F58 8246EF60 82A98600
                            824193F8 82420E30 82465CC8 82465E28 82468E50 8248D438 82B2A848 82B3AC68
                            83047550 83088AB0 831696F8 8316A6A8 831703C0 83171230 83171848 831719A0
                            83171B88 83171D10 831764C8 831776E8 831B4090
                            82423128 82423E40 82425038 824431F0 82445D00 82445E58 82446860 8246EC18 8246FB28
                            82470078 82471150 824716F8 824717D0 82472748 8247F818 8248B6C8 82499E20 82552028
                            82590840 82590CD0 8298A7D0 82B38474 82DBEFF8 82DBF8B0 82DC6750 82DD4248 82DD63E8
                            82DD6C08 82E27AA8 82F099B8 82F0B690 82F0E990 82F0EA40 82FE4038 82FE4190 82FE5938
                            82FEF130 82FF0EE8 8300A788 83051B00 8306C970 8306F2E8 83078858 8308E678 830C1400
                            830C14D8 830CE6C0 830DDDA0 830EB368 831F44C8 831F4688
                            8255D848 8260D7D0 82C99B98 82E114D8 82C99A98
                    RESULT_VARIABLE _fh1_route_result)
    if(_fh1_route_result)
        message(FATAL_ERROR "route_host_overrides.py failed for Title Update 4")
    endif()
else()
    # Base disc (0.0.0.10): route Switch guest fixes, hand-written natives, and Forza Live overrides (idempotent).
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/switch/route_host_overrides.py"
                            "${FH1_GENERATED_ROOT}/default" 83133430 831335F0 8300D580 82F496F8 83000278 83000350 82FCD580
                            82A7B3C4 82F90A00 82D21DB0 82D2B168 82D2F070 82D1D4E8 82D2EC70 82D123D0 823F3138 82D145B8
                            82D3A528 82FB76C0 82E47EA0 82E4CF90 824168B0
                            82415EA8 82415D50 82450160 8301CC08 82FAE0B8 8302A1B8 82FBBB40
                            823F3DF0 82D2F348 82CFD280 82CFDB38 82D04C00
                            82D2D730 82D36DF8
                            82413240
                            82435E78 8243EB10 82D65608 8243FF70 82526248 825265B0
                            824415F0 8243FA20 82441048 824416C8 8245BFE0
                            8259D848 82C33CA0 8274BF00 827290F8 8257E090 827515E0
                            82546460 824DDCE8 82C92390 8253C9D0
                            823ED888 8289B618 828C8070 828C80A0
                            82865340 825548A0 82875FB8 825F5AA8
                            8287BBE0 82875840 8286A468 82880A88 828655E0 825ADB30
                            8287F670 82877470 82568BD8 82876378 8286FC98 82573660
                            827ED4D8 827E8000 827E8098 827EF050
                            825FC1D8 825576D8 82688F58 8268DA08 8267C898 827E7988
                            824679E0 823FA680 8258FF58 8258A128 8258A158
                            82C76508 824726C8 823E91C0 8259F3E8 8247C168
                            823F3048 823F34A0 82E5B7C8 82CC1DA0 82CC1ED8
                            82C9C440 82547EB8 82DD9D58 82586BB0
                            824B87A8 8255DE80 825581E8 82647B78 82862170 82862CD0
                            82DF77A0 8243FD70 8243F9A0 824400B0 82440FC8 82440CF8 82D0BAE0
                            82E2D5A8 82FCEAB0 82F44C40 82E5F908 82FAB740
                            823E6F88 8243EE58 829DB690 82E4CEE0 82E49C08 828D8AB0
                            824F1AE0 82596958 82BDA820 82D4F258 82BDA720
                    RESULT_VARIABLE _fh1_route_result)
    if(_fh1_route_result)
        message(FATAL_ERROR "route_host_overrides.py failed")
    endif()
endif()
# The movies' decoder in the XMedia facade (fh1_video_nativo.cpp).
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/switch/route_host_overrides.py"
                        "${FH1_GENERATED_ROOT}/xmedia" 88185458 88155498 881F93B0 88182300 8815BD48
                RESULT_VARIABLE _fh1_route_xmedia)
if(_fh1_route_xmedia)
    message(FATAL_ERROR "route_host_overrides.py failed for the XMedia facade")
endif()

foreach(_tree IN LISTS _fh1_trees)
    include("${FH1_GENERATED_ROOT}/${_tree}/sources.cmake")
    string(TOUPPER "${_tree}" _upper)
    set(FH1_${_upper}_SOURCES ${GENERATED_SOURCES})
endforeach()
unset(GENERATED_SOURCES)
# The executable's image registers through PPCFuncMappings (pinyon_shift_init.cpp); only the facade modules use
# their registration entry point (as in Pinyon Shift's PinyonShiftRexGlue.cmake).
list(FILTER FH1_DEFAULT_SOURCES EXCLUDE REGEX "/pinyon_shift_register\\.cpp$")
# The facades' registration files are one function of tens of thousands of SetFunction calls that runs once: GCC -O3
# takes minutes on such a file, -O0 seconds (sa2-nx).
set_source_files_properties("${FH1_GENERATED_ROOT}/speech/pinyon_shift_register.cpp"
                            "${FH1_GENERATED_ROOT}/xmedia/pinyon_shift_register.cpp"
                            PROPERTIES COMPILE_OPTIONS -O0 SKIP_PRECOMPILE_HEADERS ON)

# The options every generated unit gets (Pinyon Shift's: no strict aliasing; GCC never contracts FP here either).
# Functions start on a cache line: some 13,000 of them run in a frame, far more than the 48 KB instruction cache holds, so
# each call fetches its lines again. Started at a random multiple of 16 bytes, six hot files took 2 % to 7 % more lines.
set(FH1_RECOMP_OPTIONS -fno-strict-aliasing -ffp-contract=off -fomit-frame-pointer -falign-functions=64 -g0)
# 2026-10-27: all three back to the generated behaviour by default. Without volatile (A and B builds) and with the loop
# barriers even with volatile (C), FH1 drew broken vertices, textures and text on the console; with volatile and no
# barriers (D) it is right. Not understood yet (docs/progress.md).
# Porting guide 9.1: stack accesses without volatile (REX_PLAIN_STACK: a thread's stack is its own), and guest loads and
# stores without volatile once tools/codegen_post.sh has run (with its loop barriers). FH1_GUEST_VOLATILE=ON restores
# the generated volatile guest accesses, the A/B build.
option(FH1_GUEST_VOLATILE "guest loads and stores through volatile pointers, as generated" ON)
option(FH1_PLAIN_STACK "stack accesses without volatile (REX_PLAIN_STACK)" OFF)
if(FH1_PLAIN_STACK)
    list(APPEND FH1_RECOMP_OPTIONS -DREX_PLAIN_STACK)
endif()
if(FH1_GUEST_VOLATILE)
    list(APPEND FH1_RECOMP_OPTIONS -DREX_GUEST_VOLATILE=volatile)
endif()
# renut-nx's post-codegen steps (tools/codegen_post.sh, 2026-11-04): each ON by default; OFF compiles that step's
# statements as they were before it (the generated files keep both forms behind its macro).
set(_fh1_gen_steps
    "NARROW_LOOP_BARRIER\;REX_LOOP_BARRIER_FULL\;loop barriers clobber the guest window only"
    "COLD_TRAPS\;REX_TRAP_ATTR=\;the trap helper out of line and cold"
    "FLUSH_FLOW\;REX_FLUSH_FLOW_OFF\;flush-mode checks the control flow proves left out"
    "VEC_BYTESWAP\;REX_BSWAP128_TABLE\;guest vector byte reversal as REV64 + EXT"
    "NEON_SHUFFLES\;REX_SIMDE_SHUFFLES\;constant word shuffles as one permutation"
    "RO_CONSTANTS\;REX_RO_CONSTANTS_OFF\;vector loads from read-only data as constants"
    "LOOP_LOCALS\;REX_LOOP_LOCALS_OFF\;ctx registers of call-free loops as locals"
    "LEAF_LOCALS\;REX_LEAF_LOCALS_OFF\;ctx registers of leaf functions with loops as locals"
    "FP_SIGN_OPS\;REX_FP_SIGN_INTEGER\;fneg / fabs as float operations"
    "LEAF_DEAD\;REX_LEAF_DEAD_KEEP\;leaf write-backs no caller reads left out"
    "SINGLE_FLOATS\;REX_SINGLE_FLOATS_OFF\;proven single-precision arithmetic in float"
    "VPERM1\;REX_VPERM1_OFF\;one-source vperm as a one-register lookup"
    "INLINE_MEMCALLS\;REX_INLINE_MEMCALLS_OFF\;memcpy / memset of 1-64 constant bytes inline"
    "VEC_UNALIGNED\;REX_VEC_UNALIGNED_LOOPS\;stvlx / stvrx as a few stores"
    "DEAD_DEFS\;REX_DEAD_DEFS_KEEP\;guest register writes nothing reads left out"
    "FLUSH_HOIST\;REX_FLUSH_HOIST_OFF\;call-free loops' flush-mode check before the loop"
    "VSEL_NEON\;REX_VSEL_OFF\;vsel as one NEON bit select"
    "VEC_LANE\;REX_VEC_LANE_MEMORY\;stvewx / stvehx lane read from register without stack spill"
    "VEC_CVT_FIXED\;REX_VEC_CVT_FIXED_OFF\;vcfsx / vcfux scaled conversions as one SCVTF / UCVTF"
    "PREFETCH_LINE\;REX_PREFETCH_HALF_LINE\;dcbt prefetches full 128-byte guest cacheline"
    "VEC_SHIFT\;REX_VEC_SHIFT_SCALAR\;vsrw / vsraw / vslw as whole-vector NEON shifts"
    "RO_CFG\;REX_RO_CFG_OFF\;read-only constants propagated across CFG labels"
    "VUPKD3D\;REX_VUPKD3D_LANES\;vupkd3d128 type 0 / type 1 as NEON tbx / sxtl"
    "FMA_SINGLE\;REX_FMADDS_DOUBLE_ROUNDING\;fmadds / fmsubs / fnmadds / fnmsubs rounded once as Xenon"
    "R1_LOCAL\;REX_R1_LOCAL_OFF\;guest stack pointer r1 as local mirror in proven-winning hot functions")
foreach(_fh1_step IN LISTS _fh1_gen_steps)
    list(GET _fh1_step 0 _fh1_name)
    list(GET _fh1_step 1 _fh1_off)
    list(GET _fh1_step 2 _fh1_doc)
    option(FH1_GEN_${_fh1_name} "${_fh1_doc}" ON)
    if(NOT FH1_GEN_${_fh1_name})
        list(APPEND FH1_RECOMP_OPTIONS -D${_fh1_off})
    endif()
endforeach()
option(FH1_GEN_VMX_FAST_ESTIMATES "vrsqrtefp / vrefp / vlogefp as fast NEON estimates with 2 Newton steps" ON)
if(FH1_GEN_VMX_FAST_ESTIMATES)
    list(APPEND FH1_RECOMP_OPTIONS -DREX_VMX_FAST_ESTIMATES)
endif()
option(FH1_GEN_VMX_FUSED_MADD "vmaddfp / vnmsubfp as fused NEON vfmaq_f32" ON)
if(FH1_GEN_VMX_FUSED_MADD)
    list(APPEND FH1_RECOMP_OPTIONS -DREX_VMX_FUSED_MADD)
endif()
option(FH1_GEN_VECTOR_LOCALS_BY_VALUE "vector registers of the loop and leaf locals as values, not ctx references" ON)
if(FH1_GEN_VECTOR_LOCALS_BY_VALUE)
    list(APPEND FH1_RECOMP_OPTIONS -DREX_VECTOR_LOCALS_BY_VALUE)
endif()
# -fno-math-errno: sqrt is one instruction (renut-nx; IEEE results unchanged, only errno, which the guest never reads).
option(FH1_GEN_MATH_FLAGS "-fno-math-errno on the generated game code" ON)
if(FH1_GEN_MATH_FLAGS)
    list(APPEND FH1_RECOMP_OPTIONS -fno-math-errno)
endif()
# A/B: the loop barriers of tools/loop_barriers.py compiled out (only safe with volatile guest accesses).
option(FH1_NO_LOOP_BARRIERS "REX_LOOP_BARRIER() empty" ON)
if(FH1_NO_LOOP_BARRIERS)
    list(APPEND FH1_RECOMP_OPTIONS "-DREX_LOOP_BARRIER()=")
endif()
# renut-ultimate (Port 756, game-code ideas 174-177): memory predictor (tools/prefetch_ahead.py).
option(RENUT_PREFETCH_AHEAD "Memory predictor prefetches (tools/prefetch_ahead.py, app/src/cpu/hot/prefetch_ahead.txt)" ON)
if(RENUT_PREFETCH_AHEAD)
    list(APPEND FH1_RECOMP_OPTIONS -DRENUT_PREFETCH_AHEAD)
endif()
option(RENUT_PREFETCH_AHEAD_L2 "Route all memory predictor prefetches into L2 only (pldl2keep)" OFF)
if(RENUT_PREFETCH_AHEAD_L2)
    list(APPEND FH1_RECOMP_OPTIONS -DRENUT_PREFETCH_AHEAD_L2)
endif()
option(RENUT_MISS_CENSUS "PC cache-miss census & trace recorder (app/src/cpu/miss_census.cpp)" OFF)
if(RENUT_MISS_CENSUS AND NOT NINTENDO_SWITCH)
    list(APPEND FH1_RECOMP_OPTIONS -DRENUT_MISS_CENSUS -DRENUT_MISS_L2_WAYS=6)
endif()

function(fh1_recomp_library target_name tree)
    string(TOUPPER "${tree}" _upper)
    add_library(${target_name} ${ARGN} ${FH1_${_upper}_SOURCES})
    target_include_directories(${target_name} PRIVATE "${FH1_GENERATED_ROOT}/${tree}")
    target_link_libraries(${target_name} PRIVATE rex::runtime)
    rexglue_apply_target_settings(${target_name})
    target_precompile_headers(${target_name} PRIVATE "${FH1_GENERATED_ROOT}/${tree}/pinyon_shift_pch.h")
    target_compile_options(${target_name} PRIVATE ${FH1_RECOMP_OPTIONS})
endfunction()

fh1_recomp_library(fh1nx_recomp default OBJECT)
# Bisection of the no-volatile breakage (docs/progress.md): with FH1_GUEST_VOLATILE=OFF, the generated files named in
# FH1_VOLATILE_LIST (one file name a line, e.g. pinyon_shift_recomp.10.cpp) keep their volatile guest accesses. They
# skip the shared precompiled header (its macro would win) and include the header themselves.
set(FH1_VOLATILE_LIST "" CACHE FILEPATH "Generated files that keep volatile guest accesses (bisection)")
if(FH1_VOLATILE_LIST AND NOT FH1_GUEST_VOLATILE)
    file(STRINGS "${FH1_VOLATILE_LIST}" _fh1_volatiles REGEX "\\.cpp$")
    set(_fh1_pch "${FH1_GENERATED_ROOT}/default/pinyon_shift_pch.h")
    foreach(_f ${_fh1_volatiles})
        set_source_files_properties("${FH1_GENERATED_ROOT}/default/${_f}" TARGET_DIRECTORY fh1nx_recomp PROPERTIES
                                    SKIP_PRECOMPILE_HEADERS ON
                                    COMPILE_OPTIONS "-DREX_GUEST_VOLATILE=volatile;-include;${_fh1_pch}")
    endforeach()
    list(LENGTH _fh1_volatiles _fh1_n)
    message(STATUS "fh1nx: ${_fh1_n} generated files keep volatile (${FH1_VOLATILE_LIST})")
    # A new list reconfigures the build.
    configure_file("${FH1_VOLATILE_LIST}" "${CMAKE_CURRENT_BINARY_DIR}/fh1_volatile_list.stamp" COPYONLY)
endif()
# Bisection of the loop barriers' breakage (build C: every access volatile, the barriers on, a broken picture): with
# FH1_NO_LOOP_BARRIERS=ON, the generated files named in FH1_BARRIER_LIST get their loop barriers back (the target's
# -DREX_LOOP_BARRIER()= undefined, so the header's asm memory clobber applies; no shared PCH, as above).
set(FH1_BARRIER_LIST "" CACHE FILEPATH "Generated files that keep their loop barriers (bisection)")
if(FH1_BARRIER_LIST AND FH1_NO_LOOP_BARRIERS)
    file(STRINGS "${FH1_BARRIER_LIST}" _fh1_barreras REGEX "\\.cpp$")
    set(_fh1_pch "${FH1_GENERATED_ROOT}/default/pinyon_shift_pch.h")
    foreach(_f ${_fh1_barreras})
        set_source_files_properties("${FH1_GENERATED_ROOT}/default/${_f}" TARGET_DIRECTORY fh1nx_recomp PROPERTIES
                                    SKIP_PRECOMPILE_HEADERS ON
                                    COMPILE_OPTIONS "-UREX_LOOP_BARRIER;-include;${_fh1_pch}")
    endforeach()
    list(LENGTH _fh1_barreras _fh1_n)
    message(STATUS "fh1nx: ${_fh1_n} generated files keep their loop barriers (${FH1_BARRIER_LIST})")
    configure_file("${FH1_BARRIER_LIST}" "${CMAKE_CURRENT_BINARY_DIR}/fh1_barrier_list.stamp" COPYONLY)
endif()
# The facades: static archives, hidden visibility (their generated globals share names with the executable's).
fh1_recomp_library(fh1nx_speech speech STATIC)
fh1_recomp_library(fh1nx_xmedia xmedia STATIC)
set_target_properties(fh1nx_speech fh1nx_xmedia PROPERTIES CXX_VISIBILITY_PRESET hidden)

# Pinyon Shift's host code, vendored in pinyon/ (pinyon/README.md): the generated code calls ~200 of its hooks directly (the manifest's
# mid-function hooks), and they reach most of the host (saves, UI, DLC, mods). Its own entry point, application object,
# crash reporters and x86 CPU guard stay out; src/main.cpp is FH1-nx's.
set(PINYON_SHIFT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/pinyon")
set(FH1_PINYON_SOURCES
    pinyon_shift_diagnostics.cpp
    pinyon_shift_runtime_hooks.cpp
    save_backups.cpp
    cheats.cpp
    cheats_map.cpp
    audio_mix.cpp
    dev_options.cpp
    fh1_render_test.cpp
    telemetry/forza_dash.cpp
    telemetry/telemetry_out.cpp
    dlc_token_unlocks.cpp
    dlc_treasure_map.cpp
    hud_toggle.cpp
    auto_start.cpp
    guest_native/guest_native.cpp
    guest_native/crt_math.cpp
    guest_native/lzx_decoder.cpp
    guest_native/loading_screen.cpp
    guest_native/title_waits.cpp
    guest_native/voice_chat.cpp
    guest_native/retire_code.cpp
    guest_native/fmod_stereo.cpp
    guest_native/fmod_dsp.cpp
    guest_native/fmod_output.cpp
    guest_native/reference_verify.cpp
    dlc/rally_progress.cpp
    dlc/rally_pace_notes.cpp
    dlc/rally_audio_probe.cpp
    stall_dump.cpp
    save/car_cards.cpp
    save/live_profile.cpp
    save/profile_body.cpp
    mod/mod_host.cpp
    mod/overlay_device.cpp
    ui/fh1_ui_api.cpp
    ui/ui_strings.cpp
    ui/host_style.cpp
    ui/hostui/fh1_archive.cpp
    ui/hostui/glyph_atlas.cpp
    ui/hostui/host_ui.cpp
    ui/hostui/menu.cpp
    ui/hostui/pad_glyphs.cpp
    ui/hostui/vector_font.cpp
    ui/hostui/xds_texture.cpp
    ui/settings_menu.cpp
    ui/music.cpp
    ui/photo_export.cpp
    ui/png_writer.cpp
    ui/xam_dialogs.cpp
    ui/achievements_menu.cpp
    ui/touch_pad.cpp
    config/host_config.cpp
    platform/host_platform.cpp
    platform/sha256.cpp
    native_renderer/d3d_census.cpp
    native_renderer/d3d_draw.cpp
    native_renderer/graphics_hooks.cpp
    native_renderer/guest_output_renderer.cpp
    native_renderer/shader_capture.cpp)
list(TRANSFORM FH1_PINYON_SOURCES PREPEND "${PINYON_SHIFT_DIR}/src/")
list(APPEND FH1_PINYON_SOURCES "${REXSDK_DIR}/thirdparty/crypto/sha256.cpp")

# Step 3: the deko3d renderer (src/renderer, the one the replay NRO runs) and its graphics system (src/fh1_dk_graphics.cpp).
# fh1_dk_glsl.cpp is nfsmw-nx's SPIR-V to GLSL path, which FH1's shader package does not use. uam compiles the GLSL
# to DKSH on the console (out/switch/uam, built by the replay's setup: docs/console-testing.md).
set(FH1_RENDERER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src/renderer")
file(GLOB FH1_RENDERER_SOURCES CONFIGURE_DEPENDS "${FH1_RENDERER_DIR}/*.cpp")
list(FILTER FH1_RENDERER_SOURCES EXCLUDE REGEX "/fh1_dk_glsl\\.cpp$")
if(REXGLUE_PLATFORM_SWITCH2)
    # The Switch 2: drako3d is deko3d's API for its GPU, and uam2rt (the Switch 2 Mesa SDK's) compiles the GLSL
    # (src/renderer/fh1_dk_uam2.cpp).
    set(FH1_DRAKO3D_INCLUDE "" CACHE PATH "Folder of drako3d.h")
    set(FH1_DRAKO3D_LIBRARY "" CACHE FILEPATH "libdrako3d.a, of the same drako3d as the header")
    set(FH1_UAM2RT_DIR "" CACHE PATH "The prefix with include/uam2rt.h and lib/libuam2rt.a")
    foreach(_f "${FH1_DRAKO3D_INCLUDE}/drako3d.h" "${FH1_DRAKO3D_LIBRARY}" "${FH1_UAM2RT_DIR}/include/uam2rt.h"
               "${FH1_UAM2RT_DIR}/lib/libuam2rt.a")
        if(NOT EXISTS "${_f}")
            message(FATAL_ERROR "Switch 2: ${_f} not found (FH1_DRAKO3D_INCLUDE, FH1_DRAKO3D_LIBRARY, FH1_UAM2RT_DIR)")
        endif()
    endforeach()
    set(FH1_GPU_LIBRARIES "${FH1_UAM2RT_DIR}/lib/libuam2rt.a" "${FH1_DRAKO3D_LIBRARY}" zstd z)
    set(FH1_GPU_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../tools/switch2/include" "${FH1_DRAKO3D_INCLUDE}")
else()
    set(FH1_UAM_LIBRARY "${CMAKE_CURRENT_SOURCE_DIR}/../out/switch/uam/libuamlib.a" CACHE FILEPATH "uam for the Switch")
    set(FH1_GPU_LIBRARIES "${FH1_UAM_LIBRARY}" deko3d)
    set(FH1_GPU_INCLUDES)
endif()

# Ports 731-733 / 750 (renut-ultimate): lsfg-deko3d runtime library (GPL-3.0-or-later) for LSFG 2x frame generation.
set(FH1_LSFG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/lsfg-deko3d")
add_library(lsfg_deko3d STATIC
    "${FH1_LSFG_DIR}/src/binding.cpp"
    "${FH1_LSFG_DIR}/src/cache_format.cpp"
    "${FH1_LSFG_DIR}/src/cache_load.cpp"
    "${FH1_LSFG_DIR}/src/cache_store.cpp"
    "${FH1_LSFG_DIR}/src/dksh.cpp"
    "${FH1_LSFG_DIR}/src/error.cpp"
    "${FH1_LSFG_DIR}/src/image_graph.cpp"
    "${FH1_LSFG_DIR}/src/layout.cpp"
    "${FH1_LSFG_DIR}/src/pe_resources.cpp"
    "${FH1_LSFG_DIR}/src/schedule.cpp"
    "${FH1_LSFG_DIR}/src/sha256.cpp"
    "${FH1_LSFG_DIR}/src/shader_set.cpp"
    "${FH1_LSFG_DIR}/src/spirv_module.cpp")
target_include_directories(lsfg_deko3d PUBLIC "${FH1_LSFG_DIR}/include")
target_include_directories(lsfg_deko3d BEFORE PRIVATE ${FH1_GPU_INCLUDES})
target_compile_features(lsfg_deko3d PUBLIC cxx_std_20)

# Forza Live multiplayer suite (Phases 1-4): networking, Ed25519 signing, LSP title services,
# Switch native swkbd, native HostUi Online Settings/Social, Horizon World & Co-op Festival.
set(FH1_LIVE_OVERRIDE_SOURCES
    src/live/ambient_leaderboard.cpp
    src/live/challenge_hud.cpp
    src/live/coop_map_event_nx.cpp
    src/live/custom_race_nx.cpp
    src/live/live_input_nx.cpp
    src/live/live_lsp.cpp
    src/live/live_xmsg.cpp
    src/live/lobby_buckets.cpp
    src/live/net.cpp
    src/live/photo_hooks.cpp
    src/live/world_drop_in.cpp
    src/live/world_events.cpp
    src/live/xam_enumerate.cpp
    src/live/xam_keyboard_nx.cpp
    src/live/xam_loader_nx.cpp
    src/live/xam_signin.cpp
    src/live/xecrypt_rsa.cpp
    src/live/xekeys.cpp)
set(FH1_LIVE_SOURCES
    ${FH1_LIVE_OVERRIDE_SOURCES}
    src/live/coop_grant_nx.cpp
    src/live/identity.cpp
    src/live/live_auth.cpp
    src/live/live_friends.cpp
    src/live/live_hud_state.cpp
    src/live/live_invites.cpp
    src/live/live_tcp.cpp
    src/live/online_ui.cpp
    src/live/platform_socket.cpp
    src/live/readback_wait.cpp
    src/live/server_browser.cpp
    src/live/switch_keyboard.cpp
    src/live/world_challenge.cpp)

if(NOT REXGLUE_PLATFORM_SWITCH2)
    set(FH1_BASE_ONLY_SOURCES src/fh1_tu4_launcher.cpp)  # starts the Title Update 4 program (docs/single-nro-tu4.md)
endif()
if(FH1_TITLE_UPDATE_V4)
    set(FH1_BASE_ONLY_SOURCES "")
    set(FH1_ORPHAN_SOURCE src/fh1_orphan_funcs_v4.cpp)
else()
    set(FH1_ORPHAN_SOURCE src/fh1_orphan_funcs_base.cpp)
endif()

add_executable(${FH1_TARGET}
    src/main.cpp
    src/fh1_dlc.cpp
    src/fh1_camara_inmersiva.cpp
    src/fh1_radio.cpp
    src/fh1_re_fixes.cpp
    src/fh1_world_lighting.cpp
    src/fh1_rain_tunnels.cpp
    src/fh1_re_stability.cpp
    src/fh1_cull_nativo.cpp
    src/fh1_crt_nativo.cpp
    src/fh1_static_modules.cpp
    src/fh1_dk_graphics.cpp
    src/fh1_menu.cpp
    src/fh1_fps_overlay.cpp
    src/fh1_perfil.cpp
    src/fh1_dk_apoyo.cpp
    src/fh1_guest_fixes.cpp
    src/fh1_reverb_nativo.cpp
    src/fh1_mezcla_nativo.cpp
    src/fh1_dsp_grafo_nativo.cpp
    src/fh1_fmod_nativo.cpp
    src/fh1_streamer_nativo.cpp
    src/fh1_d3d_constantes_nativo.cpp
    src/fh1_d3d_registros_nativo.cpp
    src/fh1_copia_nativa.cpp
    src/fh1_marco_nativo.cpp
    src/fh1_frecuencia_mezcla.cpp
    src/fh1_fisica_nativo.cpp
    src/fh1_fisica_nativo2.cpp
    src/fh1_video_wmv3.cpp
    src/fh1_video_nativo.cpp
    ${FH1_BASE_ONLY_SOURCES}
    ${FH1_ORPHAN_SOURCE}
    src/fh1_pgo.cpp
    src/fh1_ctb_triggers.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/ctb-client/mctrig.c"
    src/fh1_code_blocks.cpp
    src/fh1_small_alloc.cpp
    ${FH1_LIVE_SOURCES}
    ${FH1_RENDERER_SOURCES}
    ${FH1_PINYON_SOURCES})
set_source_files_properties(${FH1_ORPHAN_SOURCE} PROPERTIES COMPILE_OPTIONS "${FH1_RECOMP_OPTIONS}")
# Single-threaded GPU Recorder TUs (veinte54/veinte63): avoid per-draw __cxa_guard_acquire / ldarb on static const CVAR caches.
set_source_files_properties(
    src/fh1_dk_graphics.cpp
    "${PINYON_SHIFT_DIR}/src/native_renderer/d3d_draw.cpp"
    "${FH1_RENDERER_DIR}/fh1_dk_dibujos.cpp"
    "${FH1_RENDERER_DIR}/fh1_dk_destinos.cpp"
    "${FH1_RENDERER_DIR}/fh1_dk_geometria.cpp"
    "${FH1_RENDERER_DIR}/fh1_dk_texturas.cpp"
    "${FH1_RENDERER_DIR}/fh1_dk_smaa.cpp"
    PROPERTIES COMPILE_OPTIONS "-fno-threadsafe-statics")
set_source_files_properties(src/fh1_cull_nativo.cpp src/fh1_crt_nativo.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
# The hand-written natives match the generated code's rounding instruction by instruction: no fused a*b+c beyond the
# ones they write (the generated code is built the same way).
set(_fh1_reverb_opts "-ffp-contract=off;-fno-threadsafe-statics")
if(NOT FH1_GEN_FMA_SINGLE)
    list(APPEND _fh1_reverb_opts -DREX_FMADDS_DOUBLE_ROUNDING)
endif()
set_source_files_properties(src/fh1_reverb_nativo.cpp PROPERTIES COMPILE_OPTIONS "${_fh1_reverb_opts}")
set_source_files_properties(src/fh1_dsp_grafo_nativo.cpp
                            PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-fno-threadsafe-statics")
set_source_files_properties(src/fh1_mezcla_nativo.cpp src/fh1_fmod_nativo.cpp src/fh1_marco_nativo.cpp
                            PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
set(_fh1_fisica_opts "-ffp-contract=off")
if(FH1_GEN_VMX_FAST_ESTIMATES)
    list(APPEND _fh1_fisica_opts -DREX_VMX_FAST_ESTIMATES)
endif()
if(NOT FH1_GEN_FMA_SINGLE)
    list(APPEND _fh1_fisica_opts -DREX_FMADDS_DOUBLE_ROUNDING)
endif()
set_source_files_properties(src/fh1_fisica_nativo.cpp src/fh1_fisica_nativo2.cpp
                            src/fh1_d3d_registros_nativo.cpp
                            PROPERTIES COMPILE_OPTIONS "${_fh1_fisica_opts}")
target_include_directories(${FH1_TARGET} PRIVATE src "${PINYON_SHIFT_DIR}/src" "${PINYON_SHIFT_DIR}/include" "${REXSDK_DIR}"
                           "${FH1_GENERATED_ROOT}/default" "${REXSDK_DIR}/thirdparty/imgui")
target_compile_definitions(${FH1_TARGET} PRIVATE PINYON_SHIFT_CPU_BASELINE="$<IF:$<BOOL:${REXGLUE_PLATFORM_SWITCH2}>,cortex-a78c,armv8-a>" PINYON_SHIFT_VERSION="fh1-nx")
if(FH1_TITLE_UPDATE_V4)
    target_compile_definitions(${FH1_TARGET} PRIVATE PINYON_SHIFT_TITLE_UPDATE_V4=1)
endif()
target_include_directories(${FH1_TARGET} PRIVATE "${FH1_RENDERER_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/uam")
target_include_directories(${FH1_TARGET} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/ctb-client")
target_include_directories(${FH1_TARGET} BEFORE PRIVATE ${FH1_GPU_INCLUDES})
if(REXGLUE_PLATFORM_SWITCH2)
    # SYSTEM, so after every other folder: Mesa's Vulkan headers are in it too, and the SDK has its own.
    target_include_directories(${FH1_TARGET} SYSTEM PRIVATE "${FH1_UAM2RT_DIR}/include")
endif()
target_link_libraries(${FH1_TARGET} PRIVATE lsfg_deko3d ${FH1_GPU_LIBRARIES})
target_link_libraries(${FH1_TARGET} PRIVATE fh1nx_recomp rex::runtime)
target_link_libraries(${FH1_TARGET} PRIVATE libavcodec)  # the movies: fh1_video_wmv3.cpp
rexglue_configure_target(${FH1_TARGET} GPU_PLUGINS fh1)

# Each facade goes into the NRO as one object: its archive partially linked (ld -r), every symbol it did not export
# made local, and its two entry points renamed for src/fh1_static_modules.cpp (sa2-nx's Data_DLL scheme).
# --force-group-allocation: COMDAT groups become ordinary sections resolved inside the module.
get_filename_component(_switch_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
foreach(_facade IN ITEMS SpeechFacade:fh1nx_speech XMediaFacade:fh1nx_xmedia)
    string(REPLACE ":" ";" _parts "${_facade}")
    list(GET _parts 0 _name)
    list(GET _parts 1 _lib)
    set(_object "${CMAKE_CURRENT_BINARY_DIR}/${_lib}_linked.o")
    # The movies' decoder stays visible: fh1_video_nativo.cpp overrides these sub_ (weak here) and calls their __imp__.
    set(_visibles "")
    if(_name STREQUAL "XMediaFacade")
        foreach(_f IN ITEMS 88185458 88155498 881F93B0 88182300 8815BD48)
            list(APPEND _visibles sub_${_f} __imp__sub_${_f})
        endforeach()
        set(_visibles COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/switch/elf_unhide.py"
                      "${_object}.tmp" ${_visibles})
    endif()
    add_custom_command(OUTPUT "${_object}"
        COMMAND "${_switch_bin}/aarch64-none-elf-ld${CMAKE_HOST_EXECUTABLE_SUFFIX}" -r --force-group-allocation -o "${_object}.tmp"
                --whole-archive $<TARGET_FILE:${_lib}> --no-whole-archive
        ${_visibles}
        COMMAND "${CMAKE_OBJCOPY}" --localize-hidden
                --redefine-sym ReXModule_Register=ReXModule_Register_${_name}
                --redefine-sym ReXModule_GetImageInfo=ReXModule_GetImageInfo_${_name}
                "${_object}.tmp" "${_object}"
        DEPENDS ${_lib}
        COMMENT "Linking ${_name} into one object for the NRO"
        VERBATIM)
    set_source_files_properties("${_object}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(${FH1_TARGET} PRIVATE "${_object}")
endforeach()

# Each console's fixed settings are compiled in and applied before the player's fh1nx.toml, which is written next to the
# NRO from that console's template when there is none. The two consoles share neither file:
#   Switch     fh1_switch_defaults.toml (or fh1_switch_defaults_v4.toml) and fh1_switch.toml
#   Switch 2   fh1_switch2_defaults.toml and fh1_switch2.toml
if(REXGLUE_PLATFORM_SWITCH2)
    if(FH1_TITLE_UPDATE_V4)
        message(FATAL_ERROR "The Switch 2 has no settings for Title Update 4 yet (its guest threads have other addresses)")
    endif()
    set(_fh1_defaults_toml "${CMAKE_CURRENT_SOURCE_DIR}/fh1_switch2_defaults.toml")
    set(_fh1_player_toml "${CMAKE_CURRENT_SOURCE_DIR}/fh1_switch2.toml")
    # A setting the first Switch fixes and the Switch 2 does not would silently have the code's default here.
    set(_fh1_other_toml "${CMAKE_CURRENT_SOURCE_DIR}/fh1_switch_defaults.toml")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_fh1_other_toml}")
    file(STRINGS "${_fh1_other_toml}" _fh1_lines REGEX "^[a-z0-9_]+ = ")
    foreach(_line IN LISTS _fh1_lines)
        string(REGEX MATCH "^[a-z0-9_]+" _key "${_line}")
        file(STRINGS "${_fh1_defaults_toml}" _found REGEX "^${_key} = ")
        if(NOT _found)
            message(WARNING "fh1_switch2_defaults.toml has no ${_key}, which fh1_switch_defaults.toml sets")
        endif()
    endforeach()
elseif(FH1_TITLE_UPDATE_V4)
    set(_fh1_defaults_toml "${CMAKE_CURRENT_SOURCE_DIR}/fh1_switch_defaults_v4.toml")
    set(_fh1_player_toml "${CMAKE_CURRENT_SOURCE_DIR}/fh1_switch.toml")
else()
    set(_fh1_defaults_toml "${CMAKE_CURRENT_SOURCE_DIR}/fh1_switch_defaults.toml")
    set(_fh1_player_toml "${CMAKE_CURRENT_SOURCE_DIR}/fh1_switch.toml")
endif()
file(READ "${_fh1_defaults_toml}" FH1_BUILTIN_CONFIG)
file(READ "${_fh1_player_toml}" FH1_PLAYER_CONFIG)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_fh1_defaults_toml}" "${_fh1_player_toml}")
configure_file(src/fh1_builtin_config.h.in "${CMAKE_CURRENT_BINARY_DIR}/builtin_config/fh1_builtin_config.h" @ONLY)
target_include_directories(${FH1_TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/builtin_config")
target_compile_options(${FH1_TARGET} PRIVATE -g1)
target_link_options(${FH1_TARGET} PRIVATE -g1)
# nfsmw-nx's performance history, step 6 (porting guide 9.2): the functions that ran most on the console grouped at the
# start of .text (app/hot_functions.ld, tools/hot_order.py over console stack samples), for the A57's 48 KB
# instruction cache and its TLB. The start-up code stays first (KEEP .crt0 in the file). After the sampled functions come
# the others that run, by the PGO counts, and the end marker of what fh1_code_blocks.cpp moves to 2 MB blocks.
option(FH1_HOT_ORDER "hot functions first in .text (app/hot_functions.ld)" ON)
set(_fh1_hot_order "${CMAKE_CURRENT_SOURCE_DIR}/hot_functions.ld")
if(FH1_TITLE_UPDATE_V4)
    set(_fh1_hot_order "${CMAKE_CURRENT_SOURCE_DIR}/hot_functions_v4.ld")  # tools/switch/tu4_map.py lists
endif()
if(FH1_HOT_ORDER AND EXISTS "${_fh1_hot_order}")
    target_link_options(${FH1_TARGET} PRIVATE "-Wl,--section-ordering-file,${_fh1_hot_order}")
    set_property(TARGET ${FH1_TARGET} APPEND PROPERTY LINK_DEPENDS "${_fh1_hot_order}")
endif()

# nfsmw-nx's performance history, step 6 (porting guide 9.2): LTO over the game code and ours (not the SDK libraries),
# so small game functions inline across files through the direct calls. -flto=2 and balanced partitions keep the
# whole-program phase within 16 GB (nfsmw-nx's 144 MB of generated code; FH1's is 335 MB). The FP and aliasing options
# are repeated at the link, where LTRANS compiles again.
option(FH1_LTO "LTO over the generated code and the app" OFF)
if(FH1_LTO)
    target_compile_options(fh1nx_recomp PRIVATE -flto -fno-fat-lto-objects)
    target_compile_options(${FH1_TARGET} PRIVATE -flto -fno-fat-lto-objects)
    # Keep strong _sbrk_r, global operator new/delete, and Forza Live __imp__* overrides as real ELF symbols
    # ahead of libsysbase.a / libstdc++.a / librexruntime.a weak symbols under LTO.
    set_source_files_properties(src/fh1_small_alloc.cpp ${FH1_LIVE_OVERRIDE_SOURCES}
                                PROPERTIES COMPILE_OPTIONS "-fno-lto")
    # nfsmw-nx's pitfall: xxHash's default unaligned-read method broke under LTO (garbage keys once inlined).
    target_compile_definitions(${FH1_TARGET} PRIVATE XXH_FORCE_MEMORY_ACCESS=0)
    # veinte52: rexgpu-fh1 has no --wrap definitions or top-level asm; including it in LTO lets
    # CommandProcessor / D3dListExecute / RegisterFile inline across TUs and into RenderDk::Dibujar.
    if(TARGET rexgpu-fh1)
        target_compile_options(rexgpu-fh1 PRIVATE -flto -fno-fat-lto-objects)
        target_compile_definitions(rexgpu-fh1 PRIVATE XXH_FORCE_MEMORY_ACCESS=0)
    endif()
    set(FH1_LTO_JOBS "2" CACHE STRING "Parallel LTO LTRANS jobs (-flto=<N> or auto)")
    target_link_options(${FH1_TARGET} PRIVATE "-flto=${FH1_LTO_JOBS}" -flto-partition=balanced -fno-strict-aliasing -ffp-contract=off)
endif()

# nfsmw-nx's performance history, step 6 / porting guide 9.2: profile-guided optimisation, sa2-nx's scheme.
#   FH1_PGO=generate  an instrumented NRO (no LTO) that streams its branch counts to pgo/fh1_pgo_<N>.stream next to the
#                     NRO (src/fh1_pgo.cpp: registered in a section, saved every 2 minutes, on HOME and at exit). Value
#                     profiling is off: libgcov reads the TLS register for it, and its lists are not thread safe.
#   FH1_PGO=use       the counts merged on the PC (tools/pgo_merge.sh) into FH1_PGO_DIR. Code the sessions did not run
#                     is compiled as without a profile (-fprofile-partial-training); functions changed since the
#                     instrumented build keep none (-Wno-coverage-mismatch).
# The .gcda files are named by each object's path inside the build folder (-fprofile-prefix-path), so the profile of
# out/nx-pgo-gen serves out/nx-lto. Change no game or app code between the two builds.
set(FH1_PGO "" CACHE STRING "Profile-guided optimisation: empty, generate or use")
set_property(CACHE FH1_PGO PROPERTY STRINGS "" generate use)
set(FH1_PGO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../pgo" CACHE PATH "Folder of the PGO profile (.gcda files)")
get_filename_component(_fh1_pgo_dir "${FH1_PGO_DIR}" ABSOLUTE)
if(FH1_PGO STREQUAL "generate")
    if(FH1_LTO)
        message(FATAL_ERROR "FH1_PGO=generate is built without LTO (FH1_LTO=OFF)")
    endif()
    set(_fh1_pgo "-fprofile-generate=${_fh1_pgo_dir}" "-fprofile-prefix-path=${CMAKE_BINARY_DIR}"
                 -fno-profile-values -fprofile-update=single -fprofile-info-section=gcov_info)
    target_compile_definitions(${FH1_TARGET} PRIVATE FH1_PGO_GENERATE=1)
    target_compile_definitions(fh1nx_recomp PRIVATE FH1_PGO_GENERATE=1)
elseif(FH1_PGO STREQUAL "use")
    if(NOT EXISTS "${_fh1_pgo_dir}")
        message(FATAL_ERROR "FH1_PGO=use: no profile in ${_fh1_pgo_dir} (tools/pgo_merge.sh)")
    endif()
    # -fprofile-correction: counts taken without atomic updates while several threads ran the same code.
    # PGO inliner limits (sa2-nx / renut-ultimate): allow hot profiled calls up to 64 insns while capping unit growth at 12%.
    set(_fh1_pgo "-fprofile-use=${_fh1_pgo_dir}" "-fprofile-prefix-path=${CMAKE_BINARY_DIR}" -fprofile-correction
                 -fno-profile-values -fprofile-partial-training -Wno-missing-profile -Wno-coverage-mismatch
                 --param=max-inline-insns-auto=64 --param=inline-unit-growth=12)
elseif(FH1_PGO)
    message(FATAL_ERROR "FH1_PGO must be empty, generate or use (got ${FH1_PGO})")
endif()
if(FH1_PGO)
    foreach(_target fh1nx_recomp ${FH1_TARGET})
        target_compile_options(${_target} PRIVATE ${_fh1_pgo})
    endforeach()
    target_link_options(${FH1_TARGET} PRIVATE ${_fh1_pgo})
    # The SDK's own code runs hot too (2026-11-18, renut_nx_ultimate_base port 89): the GPU command decoder is rexgpu-fh1's
    # CommandProcessor (the longest thread of a heavy race, branchy packet loops that PGO lays out), and rexruntime / rexcore /
    # rexaudio / rexfilesystem are the kernel, threading, locks, XMA and file code every guest thread runs. They were compiled
    # -O3 with no profile. Profile only: no LTO on them (four of the SDK's files hold --wrap definitions or top-level asm that LTO
    # drops), so their objects are the same ones without the profile's layout and inlining decisions. The profile files are named
    # by the object's path in the build folder (rexglue-sdk/...), the same in the generate and the use build.
    foreach(_sdk_target rexgpu-fh1 rexruntime rexcore rexaudio rexfilesystem)
        if(TARGET ${_sdk_target})
            target_compile_options(${_sdk_target} PRIVATE ${_fh1_pgo})
        else()
            message(STATUS "fh1nx: PGO: SDK target ${_sdk_target} not found, skipped")
        endif()
    endforeach()
    message(STATUS "fh1nx: PGO ${FH1_PGO} (${_fh1_pgo_dir})")
endif()

if(FH1_TITLE_UPDATE_V4)
    set(_fh1_nro_name "Forza Horizon 1 (TU4)")
else()
    set(_fh1_nro_name "Forza Horizon 1")
endif()
rexglue_switch_add_nro(${FH1_TARGET}
    NAME "${_fh1_nro_name}"
    AUTHOR "KazekiKitten"
    VERSION "1.0.1"
    ICON "${CMAKE_CURRENT_SOURCE_DIR}/icon.jpg")
