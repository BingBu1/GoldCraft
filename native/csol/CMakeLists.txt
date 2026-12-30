cmake_minimum_required(VERSION 3.21)
cmake_policy(SET CMP0091 NEW)
project(CSOLSupport LANGUAGES C CXX)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "CSOLSupport requires Windows x86")
endif()
get_filename_component(WORKSPACE "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(METAHOOK_ROOT "${WORKSPACE}/external/MetaHookSv-20261007")
set(SDK "${METAHOOK_ROOT}/MetaHook/include")
include("${WORKSPACE}/cmake/goldcraft-diagnostics.cmake")
add_library(CSOLSupport SHARED client/plugin.cpp client/resources.cpp client/sequence_guard.cpp client/scene.cpp client/assets.cpp client/hands.cpp hand_adapter.cpp client/weapons/weapons.cpp client/weapons/weapon_module.cpp client/camera.cpp
    client/characters.cpp client/stock_hands.cpp character_catalog.cpp character_menu.cpp client/buy_menu.cpp buy_menu.cpp
    client/weapons/projectiles.cpp client/weapons/cannon.cpp client/emotion_voice.cpp client/weapons/k3.cpp client/weapons/scenario_arms.cpp client/shared_random.cpp client/scenario/monsters/monster_impact.cpp client/weapons/gun_smoke.cpp client/scenario/core/scenario_music.cpp client/scenario/core/scenario_music_program.cpp scenario/core/scenario_music.cpp
    client/weapons/melee.cpp weapons/melee_attacks.cpp
    client/weapons/m249ex.cpp client/weapons/machineguns.cpp client/weapons/skull1.cpp client/weapons/skull2.cpp client/weapons/skull3.cpp client/weapons/balrog1.cpp client/weapons/balrog1_attachment.cpp client/weapons/balrog3.cpp client/weapons/chainsaw.cpp client/weapons/sfsniper.cpp client/weapons/sfsniper_scope.cpp client/weapons/janus1.cpp client/weapons/balrog5.cpp client/weapons/balrog7.cpp client/weapons/balrog9.cpp client/weapons/skull5.cpp client/weapons/balrog11.cpp client/weapons/balrog11_flame.cpp client/weapons/sniper_scope.cpp client/weapons/sniper_scope_host.cpp
    client/scenario/core/death_notices.cpp client/scenario/core/scenario_kill.cpp scenario/core/scenario_kill.cpp client/scenario/core/scenario_effects.cpp client/character_skill_effects.cpp client/character_skill_display.cpp
    client/scenario/core/scenario_smoke.cpp scenario/core/scenario_smoke.cpp
    client/scenario/core/maneuver_gear.cpp
    client/scenario/monsters/elite_visuals.cpp client/cso_tent.cpp client/render_settings.cpp client/scenario/core/wall_upgrade_hint.cpp client/scenario/core/wall_upgrade_hud.cpp
    client/scenario/monsters/frozen_death.cpp
    client/scenario/monsters/frozen_smoke.cpp
    client/scenario/core/scenario_upgrades.cpp scenario/core/scenario_upgrades.cpp
    client/hud_style.cpp hud_style.cpp
    client/scenario/core/scenario_abilities.cpp scenario/core/scenario_abilities.cpp
    client/scenario/core/human_kick.cpp client/scenario/core/human_kick_animation.cpp
    client/scenario/core/challenge_phase.cpp client/scenario/core/challenge_environment.cpp client/scenario/core/cof_movement_input.cpp client/scenario/core/standalone_movement_input.cpp
    client/scenario/core/stamina_audio.cpp
    client/scenario/bosses/boss_health.cpp scenario/bosses/boss_health.cpp client/scenario/bosses/oberon_hint.cpp
    client/scenario/core/scenario_round_hud_client.cpp scenario/core/scenario_round_hud.cpp scenario/core/scenario_localization.cpp
    client/scenario/core/scenario_respawn_ui.cpp
    client/scenario/core/head_name.cpp
    client/scenario/core/scenario_map_vote.cpp scenario/core/map_vote_presentation.cpp scenario/core/map_vote.cpp
    scenario/core/message_table.cpp scenario/core/message_resource.cpp scenario/core/config.cpp scenario/core/spawn_points.cpp
    scenario/core/dialogue_resources.cpp scenario/core/wave_events.cpp
    client/scenario/core/ze_counter_hud.cpp
    client/scenario/core/mount_weapon.cpp client/weapons/mountgun.cpp
    client/scenario/core/map_particles.cpp
    client/scenario/core/playerclip.cpp
    client/scenario/core/siren_wave.cpp client/scenario/core/siren_shock.cpp
    client/scenario/core/status_icons.cpp client/scenario/core/status_icons_gl.cpp client/scenario/core/wall_status.cpp client/overlay_layers.cpp client/crash_recorder.cpp
    client/scenario/core/damage_numbers.cpp client/scenario/core/damage_styles.cpp client/scenario/core/damage_display.cpp client/scenario/core/damage_options.cpp
    client/weapons/weapon_inventory.cpp client/session.cpp client/scenario/core/loot_marker.cpp client/crosshair.cpp client/pickup_history.cpp client/weapons/beamgun.cpp client/weapons/beamgun_scope.cpp
    client/weapons/soulreaperex.cpp client/weapons/soulreaperex_hud.cpp weapons/beamgun_state.cpp weapons/weapon_slots.cpp
    model_codec.cpp sprite_codec.cpp model_json.cpp image_codec.cpp events.cpp dependencies.cpp model_source.cpp sequences.cpp texture_model.cpp
    "${SDK}/HLSDK/common/interface.cpp")
target_compile_features(CSOLSupport PRIVATE cxx_std_20)
target_sources(CSOLSupport PRIVATE client/scenario/core/stamina_hud.cpp)
target_sources(CSOLSupport PRIVATE client/scenario/core/enchant_preview_gl.cpp
    client/scenario/core/enchant_stage.cpp client/scenario/core/enchant_stage_media.cpp)
set_source_files_properties(client/scenario/core/stamina_hud.cpp client/scenario/core/siren_shock.cpp PROPERTIES INCLUDE_DIRECTORIES "${SDK}/VGUI;${SDK}/Interface/VGUI;${METAHOOK_ROOT}/Plugins/VGUI2Extension/include/Interface")
target_sources(CSOLSupport PRIVATE client/weapons/guest_cof.cpp
    ../guest/cof/aim_fov.cpp ../guest/cof/presentation_protocol.cpp
    ../guest/cof/client/revolver_cylinder.cpp
    client/weapons/guest_cof_revolver_events.cpp ../guest/cof/client/revolver_events.cpp
    ../guest/cof/client/presentation.cpp)
target_sources(CSOLSupport PRIVATE client/weapons/guest_cof_audio.cpp
    ../guest/cof/sound_protocol.cpp ../guest/cof/client/audio.cpp)
target_sources(CSOLSupport PRIVATE client/weapons/guest_cof_particles.cpp
    ../guest/cof/particle_protocol.cpp ../guest/cof/client/aurora.cpp
    ../guest/cof/client/aurora_render.cpp)
target_sources(CSOLSupport PRIVATE client/weapons/guest_cof_ironsight.cpp
    client/weapons/guest_cof_effects.cpp client/weapons/guest_cof_mouse.cpp
    ../guest/cof/client/view_punch.cpp ../guest/cof/client/weapon_effects.cpp
    ../guest/cof/client/forward_displacement.cpp ../guest/cof/client/mouse_input.cpp)
target_sources(CSOLSupport PRIVATE client/weapons/guest_cof_crosshair.cpp
    client/weapons/guest_cof_hud.cpp client/weapons/guest_cof_prediction.cpp ../guest/cof/crosshair_protocol.cpp
    ../guest/cof/client/crosshair.cpp)
target_sources(CSOLSupport PRIVATE client/model_crc.cpp)
target_sources(CSOLSupport PRIVATE client/scenario/core/night_player_lights.cpp client/scenario/core/body_stains.cpp client/scenario/core/ammo_enchant.cpp)
target_sources(CSOLSupport PRIVATE client/scenario/core/particle_effects.cpp)
target_sources(CSOLSupport PRIVATE client/resource_font_memory.cpp)
option(CSOL_OPTIMIZE_HOST_CRC "Use equivalent IEEE CRC computation in the verified host" ON)
target_compile_definitions(CSOLSupport PRIVATE CSOL_OPTIMIZE_HOST_CRC=$<BOOL:${CSOL_OPTIMIZE_HOST_CRC}>)
target_sources(CSOLSupport PRIVATE client/hd_spray.cpp client/hd_spray_import.cpp client/hd_spray_options.cpp client/hd_spray_gl.cpp client/hd_spray_http.cpp)
target_link_libraries(CSOLSupport PRIVATE windowscodecs ole32 comdlg32 winhttp)
set_source_files_properties(client/weapons/beamgun_scope.cpp PROPERTIES INCLUDE_DIRECTORIES "${SDK}/VGUI;${SDK}/Interface/VGUI")
set_source_files_properties(client/characters.cpp client/scenario/core/wall_status.cpp client/overlay_layers.cpp client/buy_menu.cpp client/scenario/core/scenario_kill.cpp client/scenario/core/scenario_upgrades.cpp client/scenario/core/scenario_abilities.cpp client/scenario/core/human_kick.cpp client/character_skill_display.cpp client/scenario/bosses/boss_health.cpp PROPERTIES INCLUDE_DIRECTORIES "${SDK}/VGUI;${SDK}/Interface/VGUI;${METAHOOK_ROOT}/Plugins/VGUI2Extension/include/Interface")
set_source_files_properties(client/scenario/core/challenge_phase.cpp client/scenario/core/head_name.cpp client/scenario/core/scenario_round_hud_client.cpp client/scenario/core/scenario_respawn_ui.cpp client/hud_style.cpp client/scenario/core/ze_counter_hud.cpp client/scenario/core/wall_upgrade_hud.cpp PROPERTIES INCLUDE_DIRECTORIES "${SDK}/VGUI;${SDK}/Interface/VGUI;${METAHOOK_ROOT}/Plugins/VGUI2Extension/include/Interface")
set_source_files_properties(client/scenario/core/scenario_map_vote.cpp PROPERTIES INCLUDE_DIRECTORIES "${SDK}/VGUI;${SDK}/Interface/VGUI;${METAHOOK_ROOT}/Plugins/VGUI2Extension/include/Interface")
target_include_directories(CSOLSupport PRIVATE "${SDK}" "${SDK}/Interface"
    "${SDK}/HLSDK/cl_dll" "${SDK}/HLSDK/common" "${SDK}/HLSDK/engine"
    "${SDK}/HLSDK/pm_shared" "${SDK}/HLSDK/public" "${SDK}/SourceSDK"
    "${SDK}/SourceSDK/tier0" "${SDK}/SourceSDK/tier1"
    "${METAHOOK_ROOT}/MetaHook/thirdparty/capstone_fork/include"
    "${METAHOOK_ROOT}/MetaHook/thirdparty/rapidjson/include"
    "${METAHOOK_ROOT}/thirdparty/glew_fork/include"
    "${METAHOOK_ROOT}/Plugins/Renderer/include/Interface")
target_compile_definitions(CSOLSupport PRIVATE WIN32 _WINDOWS _USRDLL _MBCS NO_MALLOC_OVERRIDE
    NOMINMAX GLEW_STATIC GLEW_NO_GLU _CRT_SECURE_NO_WARNINGS)
target_compile_options(CSOLSupport PRIVATE /utf-8 /W3 /Zi)
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND MSVC)
    target_compile_options(CSOLSupport PRIVATE /clang:-ffp-contract=off)
endif()
target_sources(CSOLSupport PRIVATE "${METAHOOK_ROOT}/thirdparty/glew_fork/src/glew.c")
target_link_libraries(CSOLSupport PRIVATE opengl32 gdi32 bcrypt goldcraft_async_diagnostics)
include(damage_vgui.cmake)
option(CSOL_BUILD_DAMAGE_TESTS "Build offline damage consumer/session checks" OFF)
if(CSOL_BUILD_DAMAGE_TESTS)
    add_executable(csol_damage_client_tests ../../tests/csol-damage-display/client.cpp
        ../../tests/csol-damage-display/session_stub.cpp
        client/scenario/core/damage_display.cpp client/scenario/core/damage_styles.cpp client/scenario/core/damage_numbers.cpp client/session.cpp client/scenario/core/loot_marker.cpp)
    target_compile_features(csol_damage_client_tests PRIVATE cxx_std_20)
    target_include_directories(csol_damage_client_tests PRIVATE ${CSOL_DAMAGE_INCLUDES})
    target_compile_definitions(csol_damage_client_tests PRIVATE WIN32 NOMINMAX NO_MALLOC_OVERRIDE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(csol_damage_client_tests PRIVATE /utf-8 /W3)
endif()
set(CSOL_CHARACTER_FONT_FILE "" CACHE FILEPATH "Optional supplied CSOL font, embedded privately in the local DLL")
if(CSOL_CHARACTER_FONT_FILE)
    if(NOT EXISTS "${CSOL_CHARACTER_FONT_FILE}")
        message(FATAL_ERROR "Missing supplied CSOL character font")
    endif()
    enable_language(RC)
    configure_file("${CSOL_CHARACTER_FONT_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/supplied-character-font.ttf" COPYONLY)
    set(CSOL_CHARACTER_FONT_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/supplied-character-font.ttf")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/character_font.rc" "101 RCDATA \"${CSOL_CHARACTER_FONT_RESOURCE}\"\n")
    target_sources(CSOLSupport PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/character_font.rc")
endif()
target_link_options(CSOLSupport PRIVATE /DEBUG /INCREMENTAL:NO /OPT:REF /OPT:ICF)
install(TARGETS CSOLSupport RUNTIME DESTINATION cstrike/metahook/plugins)
option(CSOL_BUILD_CHARACTER_TESTS "Build actual hand GPU checks" OFF)
option(CSOL_BUILD_STATUS_ICON_TESTS "Build actual status message and session checks" OFF)
option(CSOL_BUILD_STATUS_ICON_GL_TESTS "Build actual status renderer driver checks" OFF)
if(CSOL_BUILD_STATUS_ICON_TESTS OR CSOL_BUILD_STATUS_ICON_GL_TESTS)
    get_target_property(STATUS_INCLUDES CSOLSupport INCLUDE_DIRECTORIES)
    get_target_property(STATUS_DEFINITIONS CSOLSupport COMPILE_DEFINITIONS)
    enable_testing()
endif()
if(CSOL_BUILD_STATUS_ICON_TESTS)
    add_executable(csol_status_icon_client_tests ../../tests/csol-status-icons/client.cpp
        client/scenario/core/status_icons.cpp client/session.cpp client/scenario/core/loot_marker.cpp ../../tests/csol-damage-display/session_stub.cpp)
    target_compile_features(csol_status_icon_client_tests PRIVATE cxx_std_20)
    target_include_directories(csol_status_icon_client_tests PRIVATE ${STATUS_INCLUDES})
    target_compile_definitions(csol_status_icon_client_tests PRIVATE ${STATUS_DEFINITIONS})
    target_compile_options(csol_status_icon_client_tests PRIVATE /utf-8 /W3)
    add_test(NAME csol_status_icon_client COMMAND csol_status_icon_client_tests)
    add_test(NAME csol_status_icon_client_no_previous COMMAND csol_status_icon_client_tests --no-previous)
endif()
if(CSOL_BUILD_STATUS_ICON_GL_TESTS)
    set(CSOL_STATUS_GLFW_INCLUDE "" CACHE PATH "Existing matched GLFW include directory")
    set(CSOL_STATUS_GLFW_LIBRARY "" CACHE FILEPATH "Existing matched x86 static GLFW library")
    set(CSOL_STATUS_TEST_COMMON "" CACHE PATH "CSOL common resource root for status rendering checks")
    if(NOT EXISTS "${CSOL_STATUS_GLFW_INCLUDE}/GLFW/glfw3.h" OR NOT EXISTS "${CSOL_STATUS_GLFW_LIBRARY}" OR
       NOT EXISTS "${CSOL_STATUS_TEST_COMMON}/resource/Hud/Skillicon/hud_playerstatus_7.tga")
        message(FATAL_ERROR "Status GL tests require existing GLFW headers/library and the original protection TGA")
    endif()
    # gpu.cpp includes the actual renderer; do not compile that TU twice.
    # Link UploadImage from its real owner and existing model dependencies.
    add_executable(csol_status_icon_gl_tests ../../tests/csol-status-icons/gpu.cpp
        client/assets.cpp client/hands.cpp hand_adapter.cpp character_catalog.cpp texture_model.cpp
        model_codec.cpp model_json.cpp image_codec.cpp events.cpp model_source.cpp
        "${METAHOOK_ROOT}/thirdparty/glew_fork/src/glew.c")
    target_compile_features(csol_status_icon_gl_tests PRIVATE cxx_std_20)
    target_include_directories(csol_status_icon_gl_tests PRIVATE ${STATUS_INCLUDES} "${CSOL_STATUS_GLFW_INCLUDE}")
    target_compile_definitions(csol_status_icon_gl_tests PRIVATE ${STATUS_DEFINITIONS} GLFW_INCLUDE_NONE)
    target_compile_options(csol_status_icon_gl_tests PRIVATE /utf-8 /W3)
    target_link_libraries(csol_status_icon_gl_tests PRIVATE opengl32 gdi32 "${CSOL_STATUS_GLFW_LIBRARY}")
    add_test(NAME csol_status_icon_gl COMMAND csol_status_icon_gl_tests "${CSOL_STATUS_TEST_COMMON}")
    add_test(NAME csol_status_icon_gl_core COMMAND csol_status_icon_gl_tests "${CSOL_STATUS_TEST_COMMON}" --core)
endif()
set(CSOL_GLFW_ROOT "${WORKSPACE}/build/csol-runtime-20261021/gl-test-support" CACHE PATH "Existing x86 GLFW test support")
set(CSOL_GLFW_LIBRARY "${CSOL_GLFW_ROOT}/glfw3.lib" CACHE FILEPATH "Existing x86 GLFW test library")
if(CSOL_BUILD_CHARACTER_TESTS)
    add_executable(csol_player_animation_tests ../../tests/csol-characters/player_animation.cpp)
    get_target_property(PLAYER_INCLUDES CSOLSupport INCLUDE_DIRECTORIES)
    get_target_property(PLAYER_DEFINITIONS CSOLSupport COMPILE_DEFINITIONS)
    target_include_directories(csol_player_animation_tests PRIVATE ${PLAYER_INCLUDES})
    target_compile_definitions(csol_player_animation_tests PRIVATE ${PLAYER_DEFINITIONS})
    target_compile_features(csol_player_animation_tests PRIVATE cxx_std_20)
    add_executable(csol_hand_tests ../../tests/csol-characters/hands.cpp character_catalog.cpp image_codec.cpp model_codec.cpp
        "${METAHOOK_ROOT}/thirdparty/glew_fork/src/glew.c")
    get_target_property(HAND_INCLUDES CSOLSupport INCLUDE_DIRECTORIES)
    get_target_property(HAND_DEFINITIONS CSOLSupport COMPILE_DEFINITIONS)
    target_include_directories(csol_hand_tests PRIVATE ${HAND_INCLUDES} "${CSOL_GLFW_ROOT}")
    target_compile_definitions(csol_hand_tests PRIVATE ${HAND_DEFINITIONS} GLFW_INCLUDE_NONE)
    target_compile_features(csol_hand_tests PRIVATE cxx_std_20)
    target_compile_options(csol_hand_tests PRIVATE /utf-8)
    target_link_libraries(csol_hand_tests PRIVATE opengl32 "${CSOL_GLFW_LIBRARY}")
    add_executable(csol_character_frame_tests ../../tests/csol-characters/frame.cpp character_catalog.cpp character_menu.cpp image_codec.cpp "${SDK}/HLSDK/common/interface.cpp")
    target_include_directories(csol_character_frame_tests PRIVATE ${HAND_INCLUDES} "${SDK}/VGUI" "${SDK}/Interface/VGUI" "${METAHOOK_ROOT}/Plugins/VGUI2Extension/include/Interface")
    target_compile_definitions(csol_character_frame_tests PRIVATE ${HAND_DEFINITIONS})
    target_compile_features(csol_character_frame_tests PRIVATE cxx_std_20)
    target_compile_options(csol_character_frame_tests PRIVATE /utf-8)
    target_link_libraries(csol_character_frame_tests PRIVATE gdi32)
    add_executable(csol_character_model_tests ../../tests/csol-characters/models.cpp client/assets.cpp client/hands.cpp hand_adapter.cpp character_catalog.cpp texture_model.cpp
        model_codec.cpp model_json.cpp image_codec.cpp events.cpp model_source.cpp "${METAHOOK_ROOT}/thirdparty/glew_fork/src/glew.c")
    target_include_directories(csol_character_model_tests PRIVATE ${HAND_INCLUDES} "${CSOL_GLFW_ROOT}")
    target_compile_definitions(csol_character_model_tests PRIVATE ${HAND_DEFINITIONS} GLFW_INCLUDE_NONE)
    target_compile_features(csol_character_model_tests PRIVATE cxx_std_20)
    target_compile_options(csol_character_model_tests PRIVATE /utf-8)
    target_link_libraries(csol_character_model_tests PRIVATE opengl32 "${CSOL_GLFW_LIBRARY}")
    add_executable(csol_stock_hand_tests ../../tests/csol-characters/stock_hands.cpp client/assets.cpp client/hands.cpp hand_adapter.cpp character_catalog.cpp texture_model.cpp
        model_codec.cpp model_json.cpp image_codec.cpp events.cpp model_source.cpp "${METAHOOK_ROOT}/thirdparty/glew_fork/src/glew.c")
    target_include_directories(csol_stock_hand_tests PRIVATE ${HAND_INCLUDES} "${CSOL_GLFW_ROOT}")
    target_compile_definitions(csol_stock_hand_tests PRIVATE ${HAND_DEFINITIONS} GLFW_INCLUDE_NONE)
    target_compile_features(csol_stock_hand_tests PRIVATE cxx_std_20)
    target_compile_options(csol_stock_hand_tests PRIVATE /utf-8)
    target_link_libraries(csol_stock_hand_tests PRIVATE opengl32 bcrypt "${CSOL_GLFW_LIBRARY}")
    add_executable(csol_hand_adapter_tests ../../tests/csol-characters/hand_adapter.cpp client/assets.cpp client/hands.cpp hand_adapter.cpp character_catalog.cpp texture_model.cpp
        model_codec.cpp model_json.cpp image_codec.cpp events.cpp model_source.cpp "${METAHOOK_ROOT}/thirdparty/glew_fork/src/glew.c")
    target_include_directories(csol_hand_adapter_tests PRIVATE ${HAND_INCLUDES} "${CSOL_GLFW_ROOT}")
    target_compile_definitions(csol_hand_adapter_tests PRIVATE ${HAND_DEFINITIONS} GLFW_INCLUDE_NONE)
    target_compile_features(csol_hand_adapter_tests PRIVATE cxx_std_20)
    target_compile_options(csol_hand_adapter_tests PRIVATE /utf-8)
    target_link_libraries(csol_hand_adapter_tests PRIVATE opengl32 "${CSOL_GLFW_LIBRARY}")
    add_executable(csol_texture_model_tests ../../tests/csol-characters/texture_model.cpp texture_model.cpp dependencies.cpp
        model_codec.cpp model_json.cpp events.cpp model_source.cpp sequences.cpp)
    target_compile_features(csol_texture_model_tests PRIVATE cxx_std_20)
    target_include_directories(csol_texture_model_tests PRIVATE "${METAHOOK_ROOT}/MetaHook/thirdparty/rapidjson/include")
    target_compile_definitions(csol_texture_model_tests PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
    target_compile_options(csol_texture_model_tests PRIVATE /utf-8 /W3)
endif()
option(CSOL_BUILD_PROJECTILE_TESTS "Build projectile message/lifecycle checks" OFF)
option(CSOL_BUILD_WEAPON_SLOT_TESTS "Build real client inventory and prediction adapter checks" OFF)
option(CSOL_BUILD_SCENE_TESTS "Build real OpenGL scene regression with engine fixtures" OFF)
option(CSOL_BUILD_BALROG_FAMILY_TESTS "Build IDA-backed Balrog family checks" OFF)
if(CSOL_BUILD_BALROG_FAMILY_TESTS)
    enable_testing()
    add_executable(csol_balrog_family_tests ../../tests/csol-balrog-family/identity.cpp)
    target_compile_features(csol_balrog_family_tests PRIVATE cxx_std_20)
    target_compile_options(csol_balrog_family_tests PRIVATE /utf-8 /W3)
    add_test(NAME csol_balrog_family_identity COMMAND csol_balrog_family_tests)
    add_executable(csol_balrog_state_tests ../../tests/csol-balrog-family/state.cpp)
    target_compile_features(csol_balrog_state_tests PRIVATE cxx_std_20)
    target_compile_options(csol_balrog_state_tests PRIVATE /utf-8 /W3 /fp:precise)
    add_test(NAME csol_balrog_firing_state COMMAND csol_balrog_state_tests)
    add_executable(csol_balrog_particle_tests ../../tests/csol-balrog-family/particle.cpp)
    target_compile_features(csol_balrog_particle_tests PRIVATE cxx_std_20)
    get_target_property(BALROG_PARTICLE_INCLUDES CSOLSupport INCLUDE_DIRECTORIES)
    get_target_property(BALROG_PARTICLE_DEFINITIONS CSOLSupport COMPILE_DEFINITIONS)
    target_include_directories(csol_balrog_particle_tests PRIVATE ${BALROG_PARTICLE_INCLUDES})
    target_compile_definitions(csol_balrog_particle_tests PRIVATE ${BALROG_PARTICLE_DEFINITIONS})
    target_compile_options(csol_balrog_particle_tests PRIVATE /utf-8 /W3 /EHsc /fp:precise /clang:-ffp-contract=off)
    add_test(NAME csol_balrog_particles COMMAND csol_balrog_particle_tests)
    add_executable(csol_balrog7_tests ../../tests/csol-balrog-family/balrog7.cpp
        scenario/bosses/oberon_combat.cpp)
    target_compile_features(csol_balrog7_tests PRIVATE cxx_std_20)
    target_include_directories(csol_balrog7_tests PRIVATE ${BALROG_PARTICLE_INCLUDES})
    target_compile_definitions(csol_balrog7_tests PRIVATE ${BALROG_PARTICLE_DEFINITIONS})
    target_compile_options(csol_balrog7_tests PRIVATE /utf-8 /W3 /EHsc /fp:precise /clang:-ffp-contract=off)
    add_test(NAME csol_balrog7_particles_and_blast COMMAND csol_balrog7_tests)
endif()
if(CSOL_BUILD_SCENE_TESTS)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(CSOL_GLFW_ROOT "${WORKSPACE}/build/csol-runtime-20261021/gl-test-support" CACHE PATH "Existing x86 GLFW test support")
    set(CSOL_GLFW_LIBRARY "${CSOL_GLFW_ROOT}/glfw3.lib" CACHE FILEPATH "Existing x86 GLFW test library")
    execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${WORKSPACE}/tests/csol-scene/renderer_fixture.py"
        "${METAHOOK_ROOT}/Plugins/Renderer/include/Interface/IMetaRenderer.h" "${CMAKE_CURRENT_BINARY_DIR}/renderer_fixture.hpp"
        COMMAND_ERROR_IS_FATAL ANY)
    add_executable(csol_scene_tests ../../tests/csol-scene/scene.cpp client/stock_hands.cpp events.cpp model_json.cpp image_codec.cpp
        "${METAHOOK_ROOT}/thirdparty/glew_fork/src/glew.c")
    target_compile_features(csol_scene_tests PRIVATE cxx_std_20)
    get_target_property(SCENE_INCLUDES CSOLSupport INCLUDE_DIRECTORIES)
    get_target_property(SCENE_DEFINITIONS CSOLSupport COMPILE_DEFINITIONS)
    target_include_directories(csol_scene_tests PRIVATE ${SCENE_INCLUDES} "${CSOL_GLFW_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(csol_scene_tests PRIVATE ${SCENE_DEFINITIONS} GLFW_INCLUDE_NONE)
    target_compile_options(csol_scene_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    target_link_libraries(csol_scene_tests PRIVATE opengl32 bcrypt "${CSOL_GLFW_LIBRARY}" goldcraft_async_diagnostics)
    enable_testing()
    add_test(NAME csol_scene COMMAND csol_scene_tests)
    add_test(NAME csol_scene_world_batch COMMAND csol_scene_tests --world-batch)
    add_test(NAME csol_scene_world_tint COMMAND csol_scene_tests --world-tint)
    foreach(mode RANGE 0 5)
        add_test(NAME csol_scene_gamma_${mode} COMMAND csol_scene_tests --opaque-gamma ${mode})
    endforeach()
endif()
if(CSOL_BUILD_WEAPON_SLOT_TESTS)
    add_executable(csol_weapon_client_tests ../../tests/csol-weapon-slots/client.cpp
        client/weapons/weapons.cpp client/weapons/weapon_module.cpp client/shared_random.cpp client/weapons/gun_smoke.cpp client/weapons/weapon_inventory.cpp client/session.cpp client/scenario/core/loot_marker.cpp client/crosshair.cpp client/pickup_history.cpp client/weapons/beamgun.cpp client/weapons/soulreaperex.cpp client/weapons/cannon.cpp client/weapons/k3.cpp client/weapons/scenario_arms.cpp client/weapons/melee.cpp client/weapons/m249ex.cpp client/weapons/machineguns.cpp client/weapons/skull1.cpp client/weapons/skull2.cpp client/weapons/skull3.cpp client/weapons/balrog1.cpp client/weapons/balrog1_attachment.cpp client/weapons/balrog3.cpp client/weapons/chainsaw.cpp client/weapons/sfsniper.cpp client/weapons/sfsniper_scope.cpp client/weapons/janus1.cpp client/weapons/balrog5.cpp client/weapons/balrog7.cpp client/weapons/balrog9.cpp client/weapons/skull5.cpp client/weapons/sniper_scope.cpp client/weapons/balrog11.cpp weapons/melee_attacks.cpp weapons/beamgun_state.cpp weapons/weapon_slots.cpp ../../tests/csol-weapon-slots/session_edges.cpp)
    target_sources(csol_weapon_client_tests PRIVATE ../../tests/csol-weapon-slots/classic_edges.cpp
        image_codec.cpp "${METAHOOK_ROOT}/thirdparty/glew_fork/src/glew.c")
    target_link_libraries(csol_weapon_client_tests PRIVATE opengl32 gdi32 windowscodecs ole32)
    target_compile_features(csol_weapon_client_tests PRIVATE cxx_std_20)
    get_target_property(CSOL_SLOT_INCLUDES CSOLSupport INCLUDE_DIRECTORIES)
    get_target_property(CSOL_SLOT_DEFINITIONS CSOLSupport COMPILE_DEFINITIONS)
    target_include_directories(csol_weapon_client_tests PRIVATE ${CSOL_SLOT_INCLUDES} "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(csol_weapon_client_tests PRIVATE ${CSOL_SLOT_DEFINITIONS})
    target_compile_options(csol_weapon_client_tests PRIVATE /utf-8 /W3)
    # stdin/stdout probe used by the independent original-DLL flame oracle.
    add_executable(csol_cannon_effects_probe ../../tests/csol-weapon-slots/cannon_effects.cpp)
    target_compile_features(csol_cannon_effects_probe PRIVATE cxx_std_20)
    target_include_directories(csol_cannon_effects_probe PRIVATE ${CSOL_SLOT_INCLUDES})
    target_compile_definitions(csol_cannon_effects_probe PRIVATE ${CSOL_SLOT_DEFINITIONS})
    target_compile_options(csol_cannon_effects_probe PRIVATE /utf-8 /W3)
    enable_testing()
    add_test(NAME csol_weapon_client COMMAND csol_weapon_client_tests)
    add_test(NAME csol_soul_client COMMAND csol_weapon_client_tests --soul)
    add_executable(csol_soul_tests ../../tests/csol-soulreaperex/main.cpp)
    target_compile_features(csol_soul_tests PRIVATE cxx_std_20)
    target_compile_options(csol_soul_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    add_test(NAME csol_soul COMMAND csol_soul_tests)
    add_test(NAME csol_scenario_supply_client COMMAND csol_weapon_client_tests --scenario-supply)
    add_executable(csol_scenario_supply_tests ../../tests/csol-scenario-supply/main.cpp)
    target_compile_features(csol_scenario_supply_tests PRIVATE cxx_std_20)
    target_compile_options(csol_scenario_supply_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    add_test(NAME csol_scenario_supply COMMAND csol_scenario_supply_tests)
    add_executable(csol_cannon_math_tests ../../tests/csol-weapon-slots/cannon_math.cpp)
    target_include_directories(csol_cannon_math_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(csol_cannon_math_tests PRIVATE cxx_std_20)
    add_executable(csol_crosshair_probe ../../tests/csol-weapon-slots/crosshair.cpp client/crosshair.cpp)
    target_include_directories(csol_crosshair_probe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(csol_crosshair_probe PRIVATE cxx_std_20)
endif()
if(CSOL_BUILD_PROJECTILE_TESTS)
    enable_testing()
    add_executable(csol_projectile_tests weapons/projectile_tests.cpp client/weapons/projectiles.cpp client/scenario/core/death_notices.cpp)
    target_compile_features(csol_projectile_tests PRIVATE cxx_std_20)
    get_target_property(CSOL_SDK_INCLUDES CSOLSupport INCLUDE_DIRECTORIES)
    get_target_property(CSOL_SDK_DEFINITIONS CSOLSupport COMPILE_DEFINITIONS)
    target_include_directories(csol_projectile_tests PRIVATE ${CSOL_SDK_INCLUDES})
    target_compile_definitions(csol_projectile_tests PRIVATE ${CSOL_SDK_DEFINITIONS})
    target_compile_options(csol_projectile_tests PRIVATE /utf-8 /W3)
    add_test(NAME csol_projectile COMMAND csol_projectile_tests)
endif()
add_executable(csol_music_resources scenario/core/music_resources.cpp scenario/core/scenario_music.cpp scenario/core/config.cpp scenario/core/round_settings.cpp scenario/core/spawn_points.cpp scenario/custom/settings.cpp)
target_include_directories(csol_music_resources PRIVATE "${METAHOOK_ROOT}/MetaHook/thirdparty/rapidjson/include")
target_compile_features(csol_music_resources PRIVATE cxx_std_20)
target_compile_options(csol_music_resources PRIVATE /utf-8 /W3)
add_executable(csol_scenario_hud_resources scenario/core/scenario_hud_resources.cpp
    scenario/core/config.cpp scenario/core/spawn_points.cpp scenario/core/message_table.cpp
    scenario/core/message_resource.cpp scenario/core/dialogue_resources.cpp scenario/core/wave_events.cpp)
target_compile_features(csol_scenario_hud_resources PRIVATE cxx_std_20)
target_compile_options(csol_scenario_hud_resources PRIVATE /utf-8 /W3)
add_executable(csol_resources resource_list.cpp dependencies.cpp model_codec.cpp model_json.cpp events.cpp model_source.cpp sequences.cpp texture_model.cpp)
target_compile_features(csol_resources PRIVATE cxx_std_20)
target_include_directories(csol_resources PRIVATE "${METAHOOK_ROOT}/MetaHook/thirdparty/rapidjson/include")
target_compile_definitions(csol_resources PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(csol_resources PRIVATE /utf-8 /W3)
option(CSOL_BUILD_CODEC_TESTS "Build offline codec/oracle checks" OFF)
add_executable(csol_character_pack sequence_pack.cpp sequences.cpp model_codec.cpp)
target_compile_features(csol_character_pack PRIVATE cxx_std_20)
target_compile_definitions(csol_character_pack PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
if(CSOL_BUILD_CODEC_TESTS)
    add_executable(csol_sequence_tests sequence_tests.cpp sequences.cpp model_codec.cpp)
    target_compile_features(csol_sequence_tests PRIVATE cxx_std_20)
    target_compile_definitions(csol_sequence_tests PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
    add_executable(csol_codec_tests codec_tests.cpp model_codec.cpp sprite_codec.cpp model_json.cpp image_codec.cpp events.cpp dependencies.cpp model_source.cpp sequences.cpp texture_model.cpp)
    target_compile_features(csol_codec_tests PRIVATE cxx_std_20)
    target_include_directories(csol_codec_tests PRIVATE "${METAHOOK_ROOT}/MetaHook/thirdparty/rapidjson/include")
    target_compile_definitions(csol_codec_tests PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
    target_compile_options(csol_codec_tests PRIVATE /utf-8 /W3)
    target_link_libraries(csol_codec_tests PRIVATE bcrypt)
endif()

# CoF runtime adapters use the same native input, signon and Studio lifecycle.
target_sources(CSOLSupport PRIVATE
    client/weapons/guest_cof_resources.cpp client/weapons/guest_cof_input.cpp
    client/weapons/guest_cof_viewmodel.cpp client/weapons/guest_cof_admission.cpp
    client/weapons/guest_cof_control.cpp ../guest/cof/control_protocol.cpp
    client/weapons/guest_cof_muzzle.cpp ../guest/cof/client/muzzle_flash.cpp
    ../guest/cof/client/point_light_render.cpp client/weapons/guest_cof_scene.cpp client/weapons/guest_cof_light_equipment.cpp
    client/weapons/guest_cof_decals.cpp ../guest/cof/client/custom_decal.cpp)
