cmake_minimum_required(VERSION 3.24)
project(NGIN.Graphics.Backend.D3D12 VERSION 0.1.0 LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "NGIN.Graphics.Backend.D3D12 requires Windows and the Direct3D 12 SDK")
endif()

if(NOT TARGET NGIN::Graphics)
    add_subdirectory(
        "${CMAKE_CURRENT_LIST_DIR}/../NGIN.Graphics"
        "${CMAKE_CURRENT_BINARY_DIR}/_ngin_graphics"
        EXCLUDE_FROM_ALL
    )
endif()

add_library(NGIN.Graphics.Backend.D3D12 STATIC
    src/D3D12.cpp
    src/CommandEncoder.cpp
    src/Pipeline.cpp
    src/Swapchain.cpp
)
add_library(NGIN::Graphics::D3D12 ALIAS NGIN.Graphics.Backend.D3D12)
target_compile_features(NGIN.Graphics.Backend.D3D12 PUBLIC cxx_std_23)
set_target_properties(NGIN.Graphics.Backend.D3D12 PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(NGIN.Graphics.Backend.D3D12 PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_link_libraries(NGIN.Graphics.Backend.D3D12 PUBLIC NGIN::Graphics PRIVATE d3d12 dxgi dxguid user32)
target_compile_definitions(NGIN.Graphics.Backend.D3D12 PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(NGIN.Graphics.Backend.D3D12 PRIVATE /W4 /permissive-)
endif()

option(NGIN_GRAPHICS_D3D12_BUILD_TESTS "Build D3D12 hardware tests with DXC" OFF)
if(NGIN_GRAPHICS_D3D12_BUILD_TESTS)
    enable_testing()
    find_program(NGIN_D3D12_DXC NAMES dxc REQUIRED)
    foreach(stage IN ITEMS vs ps)
        add_custom_command(
            OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/Test_${stage}.hpp"
            COMMAND "${NGIN_D3D12_DXC}" -T "${stage}_6_0" -E "${stage}"
                -Fh "${CMAKE_CURRENT_BINARY_DIR}/Test_${stage}.hpp" -Vn "s_${stage}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/Descriptors.hlsl"
            DEPENDS tests/Descriptors.hlsl
            VERBATIM
        )
    endforeach()
    add_executable(NGINGraphicsD3D12Tests tests/Descriptors.cpp
        "${CMAKE_CURRENT_BINARY_DIR}/Test_vs.hpp" "${CMAKE_CURRENT_BINARY_DIR}/Test_ps.hpp")
    target_include_directories(NGINGraphicsD3D12Tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(NGINGraphicsD3D12Tests PRIVATE NGIN::Graphics::D3D12 user32)
    add_test(NAME Graphics.D3D12.Descriptors COMMAND NGINGraphicsD3D12Tests)
    add_test(NAME Graphics.D3D12.Present COMMAND NGINGraphicsD3D12Tests --present)
    set_tests_properties(Graphics.D3D12.Descriptors Graphics.D3D12.Present PROPERTIES TIMEOUT 60)
endif()
