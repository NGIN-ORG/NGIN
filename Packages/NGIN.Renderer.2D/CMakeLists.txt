cmake_minimum_required(VERSION 3.25)
project(NGIN.Renderer.2D VERSION 0.1.0 LANGUAGES CXX)

if(NOT TARGET NGIN::Renderer)
    add_subdirectory("../NGIN.Renderer" "${CMAKE_CURRENT_BINARY_DIR}/_renderer" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET NGIN::ShaderCompiler::Bundle)
    add_subdirectory("../NGIN.ShaderCompiler" "${CMAKE_CURRENT_BINARY_DIR}/_shaders" EXCLUDE_FROM_ALL)
endif()

add_library(NGIN.Renderer.2D STATIC src/TwoD.cpp)
add_library(NGIN::Renderer::TwoD ALIAS NGIN.Renderer.2D)
target_compile_features(NGIN.Renderer.2D PUBLIC cxx_std_23)
target_include_directories(NGIN.Renderer.2D PUBLIC include)
target_link_libraries(NGIN.Renderer.2D PUBLIC NGIN::Renderer)
ngin_compile_shaders(NGIN.Renderer.2D BUNDLE RendererTwoDShaders
    shaders/TwoD.vs.hlsl shaders/TwoD.ps.hlsl)
