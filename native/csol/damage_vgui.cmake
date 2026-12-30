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
# Original inventory artwork supplied only to the local client build.
# See tests/csol-warehouse/original.py. Never read it from a game server.
set(CSOL_WAREHOUSE_ATLAS "" CACHE FILEPATH "Local original inventory atlas")
set(CSOL_WAREHOUSE_PREVIEW "" CACHE FILEPATH "Local original inventory studio preview")
target_link_libraries(CSOLSupport PRIVATE cabinet)
if(CSOL_WAREHOUSE_ATLAS OR CSOL_WAREHOUSE_PREVIEW)
    if(NOT CSOL_WAREHOUSE_ATLAS OR NOT CSOL_WAREHOUSE_PREVIEW)
        message(FATAL_ERROR "The inventory requires both atlas and studio resources")
    endif()
    file(SHA256 "${CSOL_WAREHOUSE_ATLAS}" INVENTORY_SHA)
    file(SHA256 "${CSOL_WAREHOUSE_PREVIEW}" PREVIEW_SHA)
    if(NOT INVENTORY_SHA STREQUAL "2863b99155e93714e9338dff88f139656f92c4428305dd5d4226b13fe616bbb0"
       OR NOT PREVIEW_SHA STREQUAL "b4230ea20096d70e35c3a1f1040dffb624494be61fee8abf399da4ad1423a5aa")
        message(FATAL_ERROR "Unexpected inventory artwork")
    endif()
    enable_language(RC)
    configure_file("${CSOL_WAREHOUSE_ATLAS}" "${CMAKE_CURRENT_BINARY_DIR}/warehouse.bin" COPYONLY)
    configure_file("${CSOL_WAREHOUSE_PREVIEW}" "${CMAKE_CURRENT_BINARY_DIR}/warehouse-preview.bin" COPYONLY)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/warehouse.rc"
        "2301 RCDATA \"${CMAKE_CURRENT_BINARY_DIR}/warehouse.bin\"\n"
        "2302 RCDATA \"${CMAKE_CURRENT_BINARY_DIR}/warehouse-preview.bin\"\n")
    target_sources(CSOLSupport PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/warehouse.rc")
endif()
set(CSOL_LOBBY_ATLAS "" CACHE FILEPATH "Local GameUI panel and desktop resources")
if(CSOL_LOBBY_ATLAS)
    file(SHA256 "${CSOL_LOBBY_ATLAS}" LOBBY_SHA)
    if(NOT LOBBY_SHA STREQUAL "dae740c7c541aac94b595f75c7a971697b89344f1baf961eda2a34e3d1b0d13c")
        message(FATAL_ERROR "Unexpected local lobby assets")
    endif()
    enable_language(RC)
    configure_file("${CSOL_LOBBY_ATLAS}" "${CMAKE_CURRENT_BINARY_DIR}/lobby.bin" COPYONLY)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/lobby.rc"
        "2303 RCDATA \"${CMAKE_CURRENT_BINARY_DIR}/lobby.bin\"\n")
    target_sources(CSOLSupport PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/lobby.rc")
endif()
set_source_files_properties(client/crosshair_options.cpp client/rooms/lobby_ui.cpp client/rooms/scene.cpp client/scenario/core/damage_options.cpp client/characters.cpp client/buy_menu.cpp client/hd_spray_options.cpp client/scenario/core/scenario_map_vote.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CSOL_DAMAGE_VGUI_INCLUDES}"
    COMPILE_DEFINITIONS "${CSOL_DAMAGE_VGUI_DEFINITIONS}")
target_link_libraries(CSOLSupport PRIVATE csol_damage_vgui imm32 winmm shell32 ws2_32)
set_property(SOURCE client/buy_menu.cpp client/scenario/core/scenario_map_vote.cpp
    APPEND PROPERTY INCLUDE_DIRECTORIES "${METAHOOK_ROOT}/MetaHook/thirdparty/sdl2-compat-fork/include")
