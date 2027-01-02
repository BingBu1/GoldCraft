cmake_minimum_required(VERSION 3.24)
project(CSOLScenarioMapVoteTests LANGUAGES CXX)
add_executable(csol_scenario_map_vote main.cpp ../../native/csol/scenario/core/map_vote.cpp)
target_compile_features(csol_scenario_map_vote PRIVATE cxx_std_20)
if(MSVC)
  target_compile_options(csol_scenario_map_vote PRIVATE /W4 /utf-8)
else()
  target_compile_options(csol_scenario_map_vote PRIVATE -Wall -Wextra -Wpedantic)
endif()
enable_testing()
add_test(NAME authoritative_map_vote COMMAND csol_scenario_map_vote)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/actual_server.inc"
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/extract_server.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../native/csol/server/scenario/core/scenario_map_vote.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/actual_server.inc"
  DEPENDS extract_server.py extract_client.py ../../native/csol/server/scenario/core/scenario_map_vote.cpp VERBATIM)
add_executable(csol_map_vote_server server.cpp "${CMAKE_CURRENT_BINARY_DIR}/actual_server.inc"
  ../../native/csol/scenario/core/map_vote.cpp)
target_compile_features(csol_map_vote_server PRIVATE cxx_std_20)
target_include_directories(csol_map_vote_server PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
if(MSVC)
  target_compile_options(csol_map_vote_server PRIVATE /W4 /utf-8)
else()
  target_compile_options(csol_map_vote_server PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME map_vote_controlled_server COMMAND csol_map_vote_server)
set(CSOL_MAP_VOTE_RESOURCES "" CACHE PATH "Exported original map-vote resources")
if(CSOL_MAP_VOTE_RESOURCES)
  find_path(RAPIDJSON_INCLUDE_DIR rapidjson/document.h
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../../external/MetaHookSv-20261007/MetaHook/thirdparty/rapidjson/include" REQUIRED)
  add_executable(csol_map_vote_presentation presentation.cpp
    ../../native/csol/scenario/core/map_vote_presentation.cpp ../../native/csol/scenario/core/map_vote.cpp ../../native/csol/image_codec.cpp)
  target_compile_features(csol_map_vote_presentation PRIVATE cxx_std_20)
  if(MSVC)
    target_compile_options(csol_map_vote_presentation PRIVATE /utf-8)
  endif()
  target_include_directories(csol_map_vote_presentation PRIVATE "${RAPIDJSON_INCLUDE_DIR}")
  if(EXISTS "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v4.json")
    add_test(NAME map_vote_challenge_assets COMMAND csol_map_vote_presentation "${CSOL_MAP_VOTE_RESOURCES}" --challenges)
  endif()
  if(EXISTS "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v5.json")
    add_test(NAME map_vote_finale_assets COMMAND csol_map_vote_presentation "${CSOL_MAP_VOTE_RESOURCES}" --finale)
  endif()
  add_test(NAME map_vote_original_assets COMMAND csol_map_vote_presentation "${CSOL_MAP_VOTE_RESOURCES}")
  if(EXISTS "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v3.json")
    add_test(NAME map_vote_event_assets COMMAND csol_map_vote_presentation "${CSOL_MAP_VOTE_RESOURCES}" --events)
  endif()
  if(EXISTS "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v2.json")
    add_test(NAME map_vote_expanded_assets COMMAND csol_map_vote_presentation "${CSOL_MAP_VOTE_RESOURCES}" --expanded)
  endif()
  if(WIN32)
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/actual_client.inc"
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/extract_client_lifecycle.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../native/csol/client/scenario/core/scenario_map_vote.cpp"
        "${CMAKE_CURRENT_BINARY_DIR}/actual_client.inc"
        --session "${CMAKE_CURRENT_SOURCE_DIR}/../../native/csol/client/session.cpp"
        --plugin "${CMAKE_CURRENT_SOURCE_DIR}/../../native/csol/client/plugin.cpp"
      BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/actual_overlay.inc"
        "${CMAKE_CURRENT_BINARY_DIR}/actual_session.inc"
        "${CMAKE_CURRENT_BINARY_DIR}/actual_session.manifest.json"
      DEPENDS extract_client_lifecycle.py extract_client.py ../../native/csol/client/scenario/core/scenario_map_vote.cpp
        ../../native/csol/client/session.cpp ../../native/csol/client/plugin.cpp VERBATIM)
    add_executable(csol_map_vote_client client.cpp "${CMAKE_CURRENT_BINARY_DIR}/actual_client.inc"
      ../../native/csol/scenario/core/map_vote_presentation.cpp ../../native/csol/scenario/core/map_vote.cpp)
    target_compile_features(csol_map_vote_client PRIVATE cxx_std_20)
    target_compile_definitions(csol_map_vote_client PRIVATE CSOL_MAP_VOTE_TEST_RESET)
    if(MSVC)
      target_compile_options(csol_map_vote_client PRIVATE /utf-8)
    endif()
    target_include_directories(csol_map_vote_client PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${RAPIDJSON_INCLUDE_DIR}"
      "${CMAKE_CURRENT_SOURCE_DIR}/../../external/MetaHookSv-20261007/MetaHook/thirdparty/sdl2-compat-fork/include")
    if(EXISTS "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v4.json")
      add_test(NAME map_vote_challenge_ui COMMAND csol_map_vote_client "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v4.json")
    endif()
    if(EXISTS "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v5.json")
      add_test(NAME map_vote_finale_ui COMMAND csol_map_vote_client "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v5.json")
    endif()
    add_test(NAME map_vote_controlled_ui COMMAND csol_map_vote_client "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v1.json")
    if(EXISTS "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v3.json")
      add_test(NAME map_vote_event_ui COMMAND csol_map_vote_client "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v3.json")
    endif()
    if(EXISTS "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v2.json")
      add_test(NAME map_vote_expanded_ui COMMAND csol_map_vote_client "${CSOL_MAP_VOTE_RESOURCES}/models/csol/mapvote_v2.json")
    endif()
  endif()
endif()

# Optional checks for the local full-size BSPs and the installed variant tables.
option(CSOL_SURVIVAL_AUDIT "Build the offline survival auditor" OFF)
if(CSOL_SURVIVAL_AUDIT)
  set(scenario "${CMAKE_CURRENT_SOURCE_DIR}/../../native/csol/scenario")
  set(bindings "${CMAKE_CURRENT_BINARY_DIR}/survival_outcome.inc"
               "${CMAKE_CURRENT_BINARY_DIR}/survival_melee.inc")
  add_custom_command(OUTPUT ${bindings}
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/survival.py" bindings
            "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS survival.py extract_client.py
      "${scenario}/../server/scenario/core/game_rules_gate.cpp"
      "${scenario}/../server/scenario/monsters/scenario_monster_attack.h"
      "${scenario}/../server/scenario/monsters/scenario_monster_ordinary.h" VERBATIM)
  add_library(csol_map_vote_tables STATIC
    "${scenario}/bosses/boss_skills.cpp" "${scenario}/monsters/difficulty_monsters.cpp"
    "${scenario}/core/upgrade_tables.cpp" "${scenario}/core/difficulty.cpp"
    "${scenario}/core/chaos_routes.cpp" "${scenario}/core/config.cpp"
    "${scenario}/core/controller.cpp" "${scenario}/core/map_catalog.cpp"
    "${scenario}/core/map_resources.cpp" "${scenario}/core/resources.cpp"
    "${scenario}/core/round_settings.cpp" "${scenario}/core/schedule.cpp"
    "${scenario}/core/spawn_points.cpp" "${scenario}/core/trigger_program.cpp"
    "${scenario}/core/trigger_round.cpp" "${scenario}/core/trigger_rules.cpp"
    "${scenario}/core/trigger_wave_actions.cpp" "${scenario}/core/wave_events.cpp"
    "${scenario}/core/waves.cpp" "${scenario}/monsters/monster_types.cpp")
  target_compile_features(csol_map_vote_tables PUBLIC cxx_std_20)
  add_executable(csol_survival_audit survival.cpp ${bindings})
  target_link_libraries(csol_survival_audit PRIVATE csol_map_vote_tables)
  if(CSOL_MAP_VOTE_RESOURCES)
    set(startup "${CMAKE_CURRENT_BINARY_DIR}/startup")
    set(host "${scenario}/../server/scenario/core")
    add_custom_command(OUTPUT "${startup}/actual_startup.inc" "${startup}/actual_support.inc"
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/extract_startup.py"
        "${host}/scenario_map_vote.cpp" "${host}/scenario_gameplay.h" "${startup}"
      DEPENDS extract_startup.py extract_client.py "${host}/scenario_map_vote.cpp" "${host}/scenario_gameplay.h"
      BYPRODUCTS "${startup}/extracted.json" VERBATIM)
    add_executable(csol_map_vote_startup startup.cpp angra.cpp
      "${startup}/actual_startup.inc" "${startup}/actual_support.inc"
      "${scenario}/core/map_vote.cpp" "${scenario}/core/map_vote_presentation.cpp")
    target_link_libraries(csol_map_vote_startup PRIVATE csol_map_vote_tables)
    target_include_directories(csol_map_vote_startup PRIVATE "${startup}" "${RAPIDJSON_INCLUDE_DIR}")
    if(MSVC)
      target_compile_options(csol_map_vote_startup PRIVATE /utf-8 /fp:precise)
    endif()
    set(CSOL_COMPLETE_MAP_GAME "" CACHE PATH "Modern 30-ticket and classic 20-ticket installation")
    set(CSOL_COMPLETE_MAP_OVERLAY "" CACHE FILEPATH "Optional read-only asset path list, relative tab absolute")
    if(CSOL_COMPLETE_MAP_GAME)
      add_test(NAME map_vote_nine_tickets COMMAND csol_map_vote_startup
        "${CSOL_COMPLETE_MAP_GAME}" --nine-maps "${CSOL_MAP_VOTE_RESOURCES}" ${CSOL_COMPLETE_MAP_OVERLAY})
      add_test(NAME map_vote_complete_installation COMMAND csol_map_vote_startup
        "${CSOL_COMPLETE_MAP_GAME}" --all-maps "${CSOL_MAP_VOTE_RESOURCES}" ${CSOL_COMPLETE_MAP_OVERLAY})
    endif()
  endif()
  target_include_directories(csol_survival_audit PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
  set(CSOL_CHALLENGE_GAME "" CACHE PATH "Installed scenario cstrike with host challenge tables")
  if(CSOL_CHALLENGE_GAME)
    add_test(NAME map_challenge_installed_tables COMMAND csol_survival_audit "${CSOL_CHALLENGE_GAME}" --challenges)
  endif()
  add_test(NAME survival_audit_rejects_invalid_inputs
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_survival.py"
            "$<TARGET_FILE:csol_survival_audit>")
  if(MSVC)
    target_compile_options(csol_map_vote_tables PRIVATE /utf-8 /fp:precise)
    target_compile_options(csol_survival_audit PRIVATE /utf-8 /fp:precise)
  endif()
endif()
