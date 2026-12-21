cmake_minimum_required(VERSION 3.25)
project(HarborSceneTests LANGUAGES CXX)

# Keep the scene, camera and on-disk texture format testable without an SDK.
if(NOT TARGET NGIN::Graphics)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../../Packages/NGIN.Graphics" graphics)
endif()
find_package(Threads REQUIRED)
enable_testing()
add_executable(HarborSceneTests SceneTests.cpp ../src/Scene.cpp ../src/Streaming.cpp)
target_include_directories(HarborSceneTests PRIVATE ../src)
target_link_libraries(HarborSceneTests PRIVATE NGIN::Graphics Threads::Threads)
add_test(NAME Harbor.Content COMMAND HarborSceneTests)
