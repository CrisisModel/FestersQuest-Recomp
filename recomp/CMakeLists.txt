cmake_minimum_required(VERSION 3.20)
project(FestersQuestRecomp LANGUAGES C CXX)

set(NESRECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/nesrecomp" CACHE PATH "NESRecomp root")
set(NESRECOMP_ROM "${CMAKE_CURRENT_SOURCE_DIR}/../Fester's Quest (USA).nes" CACHE FILEPATH "Fester's Quest USA ROM")
set(NESRECOMP_HOST_COMPILER "${NESRECOMP_ROOT}/build/recompiler/Release/NESRecomp.exe" CACHE FILEPATH "Host NESRecomp compiler")
set(NESRECOMP_HEADLESS ON CACHE BOOL "Build headless standalone runner" FORCE)

include("${NESRECOMP_ROOT}/runner/cyc/project.cmake")

set(_fq_seed_args "")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/seeds.txt")
    list(APPEND _fq_seed_args SEED_FILE "${CMAKE_CURRENT_SOURCE_DIR}/seeds.txt")
endif()

# 1. Standalone headless CLI runner for parity testing & PRG seed discovery
nesrecomp_add_cycle_game(festers_quest_standalone
    ROM "${NESRECOMP_ROM}"
    GAME_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/game.toml"
    RECOMPILER "${NESRECOMP_HOST_COMPILER}"
    HEADLESS
    PLAYERS 1
    ${_fq_seed_args}
)

# 2. Headless native DLL (FestersQuestCore.dll + .lib) for Unreal Engine 5.9
#    Reuses the exact recompiled C banks generated for festers_quest_standalone.
include("${CMAKE_CURRENT_BINARY_DIR}/cycle-festers_quest_standalone/sources.cmake")
set(NESRECOMP_CYC_DIR "${NESRECOMP_ROOT}/runner/cyc")
set(NESRECOMP_CYC_INCLUDE_DIRS "${NESRECOMP_CYC_DIR}" "${NESRECOMP_CYC_DIR}/../include")

set(FQ_CORE_RUNTIME_SOURCES
    ${NESRECOMP_CYC_DIR}/cpu6502.c
    ${NESRECOMP_CYC_DIR}/cpu6502_interp.c
    ${NESRECOMP_CYC_DIR}/hw_machine.c
    ${NESRECOMP_CYC_DIR}/hw_mapper.c
    ${NESRECOMP_CYC_DIR}/vendor/emu2413/emu2413.c
    ${NESRECOMP_CYC_DIR}/hw_ppu.c
    ${NESRECOMP_CYC_DIR}/hw_apu.c
    ${NESRECOMP_CYC_DIR}/hw_palette.c
    ${NESRECOMP_CYC_DIR}/cyc_trace.c
    ${NESRECOMP_CYC_DIR}/cyc_ring.c
    ${NESRECOMP_CYC_DIR}/cyc_run.c
    ${NESRECOMP_CYC_DIR}/cyc_ramview.c
    ${NESRECOMP_CYC_DIR}/cyc_hooks.c
    ${NESRECOMP_CYC_DIR}/cyc_host_extras_host_free.c
    ${NESRECOMP_CYC_DIR}/cyc_mod.c
    ${NESRECOMP_CYC_DIR}/cyc_cheat.c
    ${NESRECOMP_CYC_DIR}/cyc_state.c
    ${NESRECOMP_CYC_DIR}/cyc_video.c
    ${NESRECOMP_CYC_DIR}/cyc_render.c
    ${NESRECOMP_CYC_DIR}/cyc_widescreen.c
    ${NESRECOMP_CYC_DIR}/cyc_interpolation.c
    ${NESRECOMP_CYC_DIR}/cyc_disk_none.c
    ${NESRECOMP_CYC_DIR}/../src/mod_function_hooks.c
    ${NESRECOMP_CYC_DIR}/../src/mod_savestate.c
    ${CMAKE_CURRENT_SOURCE_DIR}/core_api/fq_core.c
)

add_library(FestersQuestCore SHARED
    ${FQ_CORE_RUNTIME_SOURCES}
    ${CYC_PROJECT_SOURCES}
)

target_compile_features(FestersQuestCore PRIVATE c_std_11)
target_include_directories(FestersQuestCore
    PUBLIC  "${CMAKE_CURRENT_SOURCE_DIR}/core_api"
    PRIVATE ${NESRECOMP_CYC_INCLUDE_DIRS}
)
target_compile_definitions(FestersQuestCore PRIVATE
    _CRT_SECURE_NO_WARNINGS
    FQ_CORE_EXPORTS=1
    NESRECOMP_NATIVE_INTERVALS=${CYC_PROJECT_NATIVE_INTERVALS}
    NESRECOMP_DEBUG_RINGS=0
    NESRECOMP_DEBUG_TCP=0
)
if(MSVC)
    target_compile_options(FestersQuestCore PRIVATE /utf-8)
endif()
target_link_libraries(FestersQuestCore PRIVATE ${NESRECOMP_CYC_LIBRARIES})

# 3. Tiny DLL verification test executable (tests fq_core.h C ABI directly)
add_executable(fq_core_test core_api/fq_core_test.c)
target_link_libraries(fq_core_test PRIVATE FestersQuestCore)

# 4. Isolated Dev-Only DLL (FQ_DEV_BUILD=1 with Noclip / Walk-Through-Walls for area testing).
#    Output to build/dev/Release/FestersQuestCore.dll so it NEVER mixes with the main build!
add_library(FestersQuestCoreDev SHARED
    ${FQ_CORE_RUNTIME_SOURCES}
    ${CYC_PROJECT_SOURCES}
)
set_target_properties(FestersQuestCoreDev PROPERTIES
    OUTPUT_NAME "FestersQuestCore"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/dev"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/dev"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/dev"
)
target_compile_features(FestersQuestCoreDev PRIVATE c_std_11)
target_include_directories(FestersQuestCoreDev
    PUBLIC  "${CMAKE_CURRENT_SOURCE_DIR}/core_api"
    PRIVATE ${NESRECOMP_CYC_INCLUDE_DIRS}
)
target_compile_definitions(FestersQuestCoreDev PRIVATE
    _CRT_SECURE_NO_WARNINGS
    FQ_CORE_EXPORTS=1
    FQ_DEV_BUILD=1
    NESRECOMP_NATIVE_INTERVALS=${CYC_PROJECT_NATIVE_INTERVALS}
    NESRECOMP_DEBUG_RINGS=0
    NESRECOMP_DEBUG_TCP=0
)
if(MSVC)
    target_compile_options(FestersQuestCoreDev PRIVATE /utf-8)
endif()
target_link_libraries(FestersQuestCoreDev PRIVATE ${NESRECOMP_CYC_LIBRARIES})
