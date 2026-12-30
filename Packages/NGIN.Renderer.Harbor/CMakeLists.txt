cmake_minimum_required(VERSION 3.25)
project(NGIN.Renderer.Harbor VERSION 0.1.0 LANGUAGES CXX)
if(TARGET NGIN::Renderer::Harbor)
    return()
endif()
if(NOT TARGET NGIN::RenderGraph)
    add_subdirectory("../NGIN.RenderGraph" "${CMAKE_CURRENT_BINARY_DIR}/_graph" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET NGIN::ShaderCompiler::Bundle)
    add_subdirectory("../NGIN.ShaderCompiler" "${CMAKE_CURRENT_BINARY_DIR}/_shaders" EXCLUDE_FROM_ALL)
endif()

add_library(NGIN.Renderer.Harbor STATIC src/Renderer.cpp)
add_library(NGIN::Renderer::Harbor ALIAS NGIN.Renderer.Harbor)
target_compile_features(NGIN.Renderer.Harbor PUBLIC cxx_std_23)
target_include_directories(NGIN.Renderer.Harbor PUBLIC include)
target_link_libraries(NGIN.Renderer.Harbor PUBLIC NGIN::Graphics PRIVATE NGIN::RenderGraph)
if(NGIN_HARBOR_OPENGL)
    set(shader_options OPENGL)
endif()
ngin_compile_shaders(NGIN.Renderer.Harbor BUNDLE HarborShaders ${shader_options}
    shaders/Cull.cs.hlsl shaders/Shadow.vs.hlsl shaders/Harbor.vs.hlsl shaders/Mirror.vs.hlsl
    shaders/Harbor.ps.hlsl shaders/Water.ps.hlsl shaders/Sky.vs.hlsl shaders/Sky.ps.hlsl
    shaders/Display.vs.hlsl shaders/Display.ps.hlsl)
