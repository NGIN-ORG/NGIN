cmake_minimum_required(VERSION 3.25)
project(NGIN.Renderer.PostProcessing VERSION 0.1.0 LANGUAGES CXX)

if(NOT TARGET NGIN::Graphics)
    add_subdirectory("../NGIN.Graphics" "${CMAKE_CURRENT_BINARY_DIR}/_graphics" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET NGIN::Scene)
    add_subdirectory("../NGIN.Scene" "${CMAKE_CURRENT_BINARY_DIR}/_scene" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET NGIN::ShaderCompiler::Bundle)
    add_subdirectory("../NGIN.ShaderCompiler" "${CMAKE_CURRENT_BINARY_DIR}/_shaders" EXCLUDE_FROM_ALL)
endif()

add_library(NGIN.Renderer.PostProcessing STATIC src/Display.cpp)
add_library(NGIN::Renderer::PostProcessing ALIAS NGIN.Renderer.PostProcessing)
target_compile_features(NGIN.Renderer.PostProcessing PUBLIC cxx_std_23)
target_include_directories(NGIN.Renderer.PostProcessing PUBLIC include)
target_link_libraries(NGIN.Renderer.PostProcessing PUBLIC NGIN::Graphics NGIN::Scene)
ngin_compile_shaders(NGIN.Renderer.PostProcessing BUNDLE PostShaders
    shaders/PostClear.cs.hlsl shaders/PostHistogram.cs.hlsl shaders/PostAdapt.cs.hlsl
    shaders/PostDown.cs.hlsl shaders/PostUp.cs.hlsl)
