cmake_minimum_required(VERSION 3.25)
project(Engine.Effects LANGUAGES CXX)

if(NOT TARGET NGIN::Effects)
    add_subdirectory("../../Packages/NGIN.Effects" "${CMAKE_CURRENT_BINARY_DIR}/_effects")
endif()

add_executable(EffectCook Cook.cpp)
target_link_libraries(EffectCook PRIVATE NGIN::Effects)
add_executable(EffectReplay Replay.cpp)
target_link_libraries(EffectReplay PRIVATE NGIN::Effects)

if(PROJECT_IS_TOP_LEVEL)
    enable_testing()
    foreach(effect IN ITEMS weld spillway seeds dust burst)
        list(APPEND fixtures "${CMAKE_CURRENT_SOURCE_DIR}/content/${effect}.effect.json")
    endforeach()
    add_executable(EffectsCompilerTests tests/Compiler.cpp)
    target_link_libraries(EffectsCompilerTests PRIVATE NGIN::Effects)
    add_test(NAME Effects.Compiler COMMAND EffectsCompilerTests ${fixtures})
    add_executable(EffectsRuntimeTests tests/Runtime.cpp)
    target_link_libraries(EffectsRuntimeTests PRIVATE NGIN::Effects)
    add_test(NAME Effects.Runtime COMMAND EffectsRuntimeTests ${fixtures})

    option(NGIN_EFFECTS_WORLD_REPLAY "Compare optional effects with two isolated World runs" OFF)
    if(NGIN_EFFECTS_WORLD_REPLAY)
        add_subdirectory("../../Packages/NGIN.World" "${CMAKE_CURRENT_BINARY_DIR}/_world" EXCLUDE_FROM_ALL)
        add_executable(EffectsWorldControl tests/Control.cpp)
        target_link_libraries(EffectsWorldControl PRIVATE NGIN::World)
        add_executable(EffectsWorldReplay tests/World.cpp)
        target_link_libraries(EffectsWorldReplay PRIVATE NGIN::World NGIN::Effects)
        add_test(NAME Effects.WorldReplay COMMAND EffectsWorldReplay "${CMAKE_CURRENT_SOURCE_DIR}/content/dust.effect.json")
        add_test(NAME Effects.WorldControl COMMAND EffectsWorldControl)
        add_test(NAME Effects.WorldParity COMMAND ${CMAKE_COMMAND}
            "-Dcontrol=$<TARGET_FILE:EffectsWorldControl>" "-Dtrial=$<TARGET_FILE:EffectsWorldReplay>"
            "-Dfixture=${CMAKE_CURRENT_SOURCE_DIR}/content/dust.effect.json"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/Compare.cmake")
    endif()
endif()
