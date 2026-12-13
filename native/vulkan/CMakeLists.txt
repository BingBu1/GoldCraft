cmake_minimum_required(VERSION 3.24)
project(GoldCraftVulkan LANGUAGES CXX)

find_path(VULKAN_INCLUDE_DIR vulkan/vulkan_raii.hpp HINTS "$ENV{VULKAN_SDK}/Include" REQUIRED)
find_program(VULKAN_GLSLC glslc HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
add_library(goldcraft_vulkan_world STATIC world_mesh.cpp world_assets.cpp world_pass.cpp window_presenter.cpp)
target_compile_features(goldcraft_vulkan_world PUBLIC cxx_std_20)
target_compile_definitions(goldcraft_vulkan_world PUBLIC VK_NO_PROTOTYPES VULKAN_HPP_NO_SPACESHIP_OPERATOR)
target_include_directories(goldcraft_vulkan_world SYSTEM PUBLIC "${VULKAN_INCLUDE_DIR}")
target_link_libraries(goldcraft_vulkan_world PUBLIC ${CMAKE_DL_LIBS})

if(WIN32)
    target_compile_definitions(goldcraft_vulkan_world PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN VK_USE_PLATFORM_WIN32_KHR)
endif()

add_executable(vulkan_world_tests ../../tests/native/vulkan_world_tests.cpp)
target_include_directories(vulkan_world_tests PRIVATE ../..)
target_link_libraries(vulkan_world_tests PRIVATE goldcraft_vulkan_world)
if(WIN32)
    target_link_libraries(vulkan_world_tests PRIVATE user32)
endif()

foreach(stage vert frag)
    set(shader "${CMAKE_CURRENT_BINARY_DIR}/world.${stage}.spv")
    add_custom_command(OUTPUT "${shader}"
        COMMAND "${VULKAN_GLSLC}" --target-env=vulkan1.3 --target-spv=spv1.5 "-fshader-stage=${stage}" -O
            "${CMAKE_CURRENT_SOURCE_DIR}/world.${stage}.glsl" -o "${shader}"
        DEPENDS "world.${stage}.glsl" VERBATIM)
    list(APPEND world_shaders "${shader}")
endforeach()
add_custom_target(vulkan_world_shaders DEPENDS ${world_shaders})
add_dependencies(vulkan_world_tests vulkan_world_shaders)
