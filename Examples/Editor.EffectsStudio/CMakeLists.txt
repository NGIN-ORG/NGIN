cmake_minimum_required(VERSION 3.25)
project(EffectsStudio LANGUAGES CXX)

# Standalone SDK consumer, including out-of-tree verification.
set(NGIN_EDITOR_SDK "${CMAKE_CURRENT_SOURCE_DIR}/../../Packages/NGIN.Editor/include" CACHE PATH
    "Directory containing NGIN/Editor/Extension.hpp")
set(NGIN_EFFECTS_SDK "${CMAKE_CURRENT_SOURCE_DIR}/../../Packages/NGIN.Effects/include" CACHE PATH
    "Directory containing NGIN/Effects/Compiler.hpp")
set(NGIN_EFFECTS_SAMPLES "${CMAKE_CURRENT_SOURCE_DIR}/../Engine.Effects/content" CACHE PATH
    "Directory containing weld.effect.json and spillway.effect.json")
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(FluxDomain MODULE Domain.cpp)
add_library(FluxStudio MODULE Studio.cpp)
add_library(GaugeInspector MODULE Gauge.cpp)
if(PROJECT_IS_TOP_LEVEL AND WIN32)
    enable_testing()
    add_executable(EffectsStudioTests tests/StudioTests.cpp)
    target_include_directories(EffectsStudioTests PRIVATE "${NGIN_EDITOR_SDK}" "${NGIN_EFFECTS_SDK}")
    add_test(NAME EffectsStudio.Plugin COMMAND EffectsStudioTests
        "$<TARGET_FILE:FluxDomain>" "$<TARGET_FILE:FluxStudio>" "$<TARGET_FILE:GaugeInspector>"
        "${NGIN_EFFECTS_SAMPLES}")
endif()
foreach(plugin FluxDomain FluxStudio GaugeInspector)
    target_include_directories(${plugin} PRIVATE "${NGIN_EDITOR_SDK}" "${NGIN_EFFECTS_SDK}")
    set_target_properties(${plugin} PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN TRUE)
endforeach()
