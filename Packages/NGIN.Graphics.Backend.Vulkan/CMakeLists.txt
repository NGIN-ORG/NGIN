cmake_minimum_required(VERSION 3.24)
project(NGIN.Graphics.Backend.Vulkan VERSION 0.1.0 LANGUAGES CXX)

option(NGIN_GRAPHICS_VULKAN_BUILD_TESTS "Build native Vulkan conformance tests" OFF)
option(NGIN_GRAPHICS_VULKAN_BUILD_WAYLAND_TEST "Build interactive Vulkan Wayland presentation test" OFF)

if(NOT TARGET NGIN::Graphics)
    add_subdirectory("../NGIN.Graphics" "${CMAKE_CURRENT_BINARY_DIR}/_graphics" EXCLUDE_FROM_ALL)
endif()
find_package(Vulkan 1.3 REQUIRED)

add_library(NGIN.Graphics.Backend.Vulkan STATIC
    src/Vulkan.cpp
    src/Pipeline.cpp
    src/Commands.cpp
    src/Swapchain.cpp
    src/Cache.cpp
)
add_library(NGIN::Graphics::Vulkan ALIAS NGIN.Graphics.Backend.Vulkan)
target_compile_features(NGIN.Graphics.Backend.Vulkan PUBLIC cxx_std_23)
set_target_properties(NGIN.Graphics.Backend.Vulkan PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(NGIN.Graphics.Backend.Vulkan PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_link_libraries(NGIN.Graphics.Backend.Vulkan PUBLIC NGIN::Graphics PRIVATE Vulkan::Vulkan)
if(WIN32)
    target_link_libraries(NGIN.Graphics.Backend.Vulkan PRIVATE dxgi user32)
endif()
if(MSVC)
    target_compile_options(NGIN.Graphics.Backend.Vulkan PRIVATE /W4 /permissive-)
else()
    target_compile_options(NGIN.Graphics.Backend.Vulkan PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
endif()

if(NGIN_GRAPHICS_VULKAN_BUILD_TESTS)
    enable_testing()
    add_executable(NGINGraphicsVulkanTests tests/VulkanTests.cpp)
    target_link_libraries(NGINGraphicsVulkanTests PRIVATE NGIN::Graphics::Vulkan Vulkan::Vulkan)
    add_test(NAME Graphics.Vulkan COMMAND NGINGraphicsVulkanTests)
    set_tests_properties(Graphics.Vulkan PROPERTIES FAIL_REGULAR_EXPRESSION "Vulkan validation error")
endif()

if(NGIN_GRAPHICS_VULKAN_BUILD_WAYLAND_TEST)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "The Wayland presentation check requires Linux")
    endif()
    enable_testing()
    enable_language(C)
    find_program(NGIN_WAYLAND_SCANNER wayland-scanner REQUIRED)
    find_path(NGIN_WAYLAND_INCLUDE wayland-client.h REQUIRED)
    find_library(NGIN_WAYLAND_CLIENT wayland-client REQUIRED)
    find_file(NGIN_XDG_SHELL_XML xdg-shell.xml PATH_SUFFIXES share/wayland-protocols/stable/xdg-shell REQUIRED)

    set(xdgHeader "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell-client-protocol.h")
    set(xdgSource "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell-protocol.c")
    add_custom_command(
        OUTPUT "${xdgHeader}" "${xdgSource}"
        COMMAND "${NGIN_WAYLAND_SCANNER}" client-header "${NGIN_XDG_SHELL_XML}" "${xdgHeader}"
        COMMAND "${NGIN_WAYLAND_SCANNER}" private-code "${NGIN_XDG_SHELL_XML}" "${xdgSource}"
        DEPENDS "${NGIN_XDG_SHELL_XML}"
        VERBATIM
    )
    add_executable(NGINGraphicsWaylandTest tests/Wayland.cpp "${xdgHeader}" "${xdgSource}")
    target_include_directories(NGINGraphicsWaylandTest PRIVATE "${NGIN_WAYLAND_INCLUDE}" "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(NGINGraphicsWaylandTest PRIVATE NGIN::Graphics::Vulkan "${NGIN_WAYLAND_CLIENT}")
    add_test(NAME Graphics.Vulkan.Wayland COMMAND NGINGraphicsWaylandTest)
    set_tests_properties(Graphics.Vulkan.Wayland PROPERTIES
        TIMEOUT 30 FAIL_REGULAR_EXPRESSION "Vulkan validation error")
endif()
