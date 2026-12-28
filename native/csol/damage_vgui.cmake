# Compile the matching upstream controls in a private static library. No copied
# SDK sources or modifications to Renderer / VGUI2Extension are required.
set(METAHOOK_SOURCE_PATH "${METAHOOK_ROOT}/MetaHook")
include("${METAHOOK_ROOT}/Plugins/CaptionMod/cmake/Sources.cmake")
set(CSOL_VGUI_SOURCES ${CAPTIONMOD_SOURCES})
list(FILTER CSOL_VGUI_SOURCES INCLUDE REGEX "/include/(SourceSDK|vgui_controls)/")
add_library(csol_damage_vgui STATIC ${CSOL_VGUI_SOURCES})
target_compile_features(csol_damage_vgui PRIVATE cxx_std_20)
get_target_property(CSOL_DAMAGE_INCLUDES CSOLSupport INCLUDE_DIRECTORIES)
set(CSOL_DAMAGE_VGUI_INCLUDES "${SDK}/VGUI" "${SDK}/Interface/VGUI"
    "${SDK}/vgui_controls" "${SDK}/SourceSDK/vstdlib"
    "${METAHOOK_ROOT}/Plugins/VGUI2Extension/include/Interface")
set(CSOL_DAMAGE_VGUI_DEFINITIONS VGUI_USE_SURFACE2 VGUI_USE_SCHEME2 VGUI_USE_INPUT2
    NO_MALLOC_OVERRIDE NO_TIER0_MINIDUMP NO_VCR)
target_include_directories(csol_damage_vgui PRIVATE ${CSOL_DAMAGE_INCLUDES} ${CSOL_DAMAGE_VGUI_INCLUDES})
target_compile_definitions(csol_damage_vgui PRIVATE WIN32 _WINDOWS NOMINMAX _CRT_SECURE_NO_WARNINGS ${CSOL_DAMAGE_VGUI_DEFINITIONS})
target_compile_options(csol_damage_vgui PRIVATE /W3 /wd4996)
target_sources(CSOLSupport PRIVATE client/rooms/lobby_ui.cpp client/rooms/scene.cpp
    client/crosshair_options.cpp client/scenario/bosses/damage_meter.cpp)
set_source_files_properties(client/scenario/bosses/damage_meter.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CSOL_DAMAGE_VGUI_INCLUDES}")
# No artwork in the source distribution. A local build can carry the exact
# supplied row in the signed client, independent of the server's HUD cache.
set(CSOL_DAMAGE_METER_BACKGROUND "" CACHE FILEPATH "Local original damagebg.tga")
if(CSOL_DAMAGE_METER_BACKGROUND)
    file(SHA256 "${CSOL_DAMAGE_METER_BACKGROUND}" METER_SHA)
    if(NOT METER_SHA STREQUAL "f0eef3c10a8c40d08a8f2d49a4e85e813ac528d1d6ceed0d1e5366005be5e5e0")
        message(FATAL_ERROR "Unexpected DamageMeter row image")
    endif()
    enable_language(RC)
    configure_file("${CSOL_DAMAGE_METER_BACKGROUND}" "${CMAKE_CURRENT_BINARY_DIR}/damagebg.tga" COPYONLY)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/damage_meter.rc"
        "2300 RCDATA \"${CMAKE_CURRENT_BINARY_DIR}/damagebg.tga\"\n")
    target_sources(CSOLSupport PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/damage_meter.rc")
endif()
set_source_files_properties(client/crosshair_options.cpp client/rooms/lobby_ui.cpp client/rooms/scene.cpp client/scenario/core/damage_options.cpp client/characters.cpp client/buy_menu.cpp client/hd_spray_options.cpp client/scenario/core/scenario_map_vote.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CSOL_DAMAGE_VGUI_INCLUDES}"
    COMPILE_DEFINITIONS "${CSOL_DAMAGE_VGUI_DEFINITIONS}")
target_link_libraries(CSOLSupport PRIVATE csol_damage_vgui imm32 winmm shell32 ws2_32)
set_property(SOURCE client/buy_menu.cpp client/scenario/core/scenario_map_vote.cpp
    APPEND PROPERTY INCLUDE_DIRECTORIES "${METAHOOK_ROOT}/MetaHook/thirdparty/sdl2-compat-fork/include")
