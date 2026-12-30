cmake_minimum_required(VERSION 3.25)
project(Engine.Effects LANGUAGES CXX)

if(NOT TARGET NGIN::Effects)
    add_subdirectory("../../Packages/NGIN.Effects" "${CMAKE_CURRENT_BINARY_DIR}/_effects")
endif()

add_executable(EffectCook Cook.cpp)
target_link_libraries(EffectCook PRIVATE NGIN::Effects)

if(PROJECT_IS_TOP_LEVEL)
    enable_testing()
    foreach(effect IN ITEMS weld spillway seeds dust burst)
        list(APPEND fixtures "${CMAKE_CURRENT_SOURCE_DIR}/content/${effect}.effect.json")
    endforeach()
    add_executable(EffectsCompilerTests tests/Compiler.cpp)
    target_link_libraries(EffectsCompilerTests PRIVATE NGIN::Effects)
    add_test(NAME Effects.Compiler COMMAND EffectsCompilerTests ${fixtures})
endif()
