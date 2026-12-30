cmake_minimum_required(VERSION 3.25)
project(NGIN.ExampleShaders VERSION 0.1.0 LANGUAGES CXX)

# Each product links just one bundle. The compiler depfile tracks shared
# renderer includes outside the local project shader directory.
if(NOT TARGET NGIN::ShaderCompiler::Bundle)
    add_subdirectory("../NGIN.ShaderCompiler" "${CMAKE_CURRENT_BINARY_DIR}/_shaders" EXCLUDE_FROM_ALL)
endif()
foreach(example IN ITEMS Meadow Quay AfterHours EffectsLab)
    set(bundle NGIN.ExampleShaders.${example})
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/../../Examples/Engine.${example}/shaders/*.hlsl")
    add_library(${bundle} STATIC EXCLUDE_FROM_ALL)
    add_library(NGIN::ExampleShaders::${example} ALIAS ${bundle})
    ngin_compile_shaders(${bundle} ${sources})
endforeach()
