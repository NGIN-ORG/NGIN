cmake_minimum_required(VERSION 3.25)
project(NGIN.Renderer.3D VERSION 0.1.0 LANGUAGES CXX)

if(NOT TARGET NGIN::Renderer)
    add_subdirectory("../NGIN.Renderer" "${CMAKE_CURRENT_BINARY_DIR}/_renderer" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET NGIN::ShaderCompiler::Bundle)
    add_subdirectory("../NGIN.ShaderCompiler" "${CMAKE_CURRENT_BINARY_DIR}/_shaders" EXCLUDE_FROM_ALL)
endif()

add_library(NGIN.Renderer.3D STATIC src/ThreeD.cpp src/Meshlet.cpp)
add_library(NGIN::Renderer::ThreeD ALIAS NGIN.Renderer.3D)
target_compile_features(NGIN.Renderer.3D PUBLIC cxx_std_23)
target_include_directories(NGIN.Renderer.3D PUBLIC include)
target_link_libraries(NGIN.Renderer.3D PUBLIC NGIN::Renderer)
ngin_compile_shaders(NGIN.Renderer.3D BUNDLE RendererThreeDShaders
    shaders/ThreeD.vs.hlsl shaders/ThreeD.ps.hlsl shaders/Select.cs.hlsl shaders/Compact.cs.hlsl
    shaders/Surface.vs.hlsl shaders/Surface.ps.hlsl
    shaders/Meshlet.vs.hlsl shaders/Overdraw.ps.hlsl)
