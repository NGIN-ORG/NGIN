cmake_minimum_required(VERSION 3.25)
project(NGIN.Renderer.Waterfront VERSION 0.1.0 LANGUAGES CXX)

if(TARGET NGIN::Renderer::Waterfront)
    return()
endif()
if(NOT TARGET NGIN::Renderer::PostProcessing)
    add_subdirectory("../NGIN.Renderer.PostProcessing" "${CMAKE_CURRENT_BINARY_DIR}/_post" EXCLUDE_FROM_ALL)
endif()
add_library(NGIN.Renderer.Waterfront STATIC src/Renderer.cpp)
add_library(NGIN::Renderer::Waterfront ALIAS NGIN.Renderer.Waterfront)
target_compile_features(NGIN.Renderer.Waterfront PUBLIC cxx_std_23)
target_include_directories(NGIN.Renderer.Waterfront PUBLIC include)
target_link_libraries(NGIN.Renderer.Waterfront PUBLIC
    NGIN::Renderer::PostProcessing NGIN::Graphics NGIN::Base::Foundation)
ngin_compile_shaders(NGIN.Renderer.Waterfront BUNDLE WaterfrontShaders
    shaders/Bloom.vs.hlsl shaders/Depth.vs.hlsl shaders/Display.ps.hlsl shaders/Display.vs.hlsl
    shaders/Glass.ps.hlsl shaders/Harbour.vs.hlsl shaders/Highlights.ps.hlsl shaders/Horizontal.ps.hlsl
    shaders/Masonry.ps.hlsl shaders/Sky.ps.hlsl shaders/Sky.vs.hlsl shaders/Stone.vs.hlsl
    shaders/Vertical.ps.hlsl shaders/Walk.vs.hlsl shaders/Wet.ps.hlsl)
