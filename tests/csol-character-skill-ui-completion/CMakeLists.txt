cmake_minimum_required(VERSION 3.20)
project(CSOLCharacterSkillUICompletion LANGUAGES CXX)
enable_testing()
get_filename_component(project_root "../.." ABSOLUTE)
set(METAHOOK_ROOT "${project_root}/external/MetaHookSv" CACHE PATH "Matched MetaHookSv source")
set(sdk "${METAHOOK_ROOT}/MetaHook/include")
add_executable(csol_character_skill_ui core.cpp client.cpp
    "${project_root}/native/csol/scenario/core/scenario_abilities.cpp"
    "${project_root}/native/csol/client/scenario/core/scenario_abilities.cpp"
    "${project_root}/native/csol/client/character_skill_display.cpp"
    "${project_root}/native/csol/client/resource_font_memory.cpp"
    "${project_root}/native/csol/image_codec.cpp")
add_executable(csol_character_skill_message_chain message_chain.cpp)
foreach(target csol_character_skill_ui csol_character_skill_message_chain)
target_compile_features(${target} PRIVATE cxx_std_20)
target_include_directories(${target} PRIVATE
    "${sdk}" "${sdk}/Interface" "${sdk}/VGUI" "${sdk}/Interface/VGUI"
    "${METAHOOK_ROOT}/Plugins/VGUI2Extension/include/Interface"
    "${sdk}/HLSDK/cl_dll" "${sdk}/HLSDK/common" "${sdk}/HLSDK/engine"
    "${sdk}/HLSDK/pm_shared" "${sdk}/HLSDK/public" "${sdk}/SourceSDK"
    "${sdk}/SourceSDK/tier0" "${sdk}/SourceSDK/tier1"
    "${METAHOOK_ROOT}/thirdparty/glew_fork/include")
target_compile_definitions(${target} PRIVATE WIN32 NOMINMAX NO_MALLOC_OVERRIDE GLEW_STATIC GLEW_NO_GLU)
if(MSVC)
    target_compile_options(${target} PRIVATE /utf-8 /fp:precise)
    target_link_libraries(${target} PRIVATE gdi32 user32)
endif()
endforeach()
add_test(NAME csol_character_skill_ui COMMAND csol_character_skill_ui)
add_test(NAME csol_character_skill_ui_life_order COMMAND csol_character_skill_ui --life-order)
add_test(NAME csol_character_skill_message_chain COMMAND csol_character_skill_message_chain)
