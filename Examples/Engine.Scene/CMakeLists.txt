cmake_minimum_required(VERSION 3.25)
project(Engine.Scene LANGUAGES CXX)
enable_testing()
option(NGIN_SCENE_2D "Build the quad player" ON)
option(NGIN_SCENE_3D "Build the grove player" ON)
option(NGIN_SCENE_WINDOW "Run resize and suspend checks on a desktop" OFF)
option(NGIN_SCENE_VALIDATION "Enable API validation in tests" OFF)
option(NGIN_SCENE_SOFTWARE "Allow software devices in tests" OFF)

set(packages "${CMAKE_CURRENT_SOURCE_DIR}/../../Packages")
foreach(package World Platform ShaderCompiler Graphics.Backend.Vulkan)
    add_subdirectory("${packages}/NGIN.${package}" "${package}")
endforeach()
set(apis vulkan)
if(WIN32)
    add_subdirectory("${packages}/NGIN.Graphics.Backend.D3D12" d3d12)
    list(APPEND apis d3d12)
endif()

set(pack "${CMAKE_CURRENT_BINARY_DIR}/content.ngap")
set(inputs)
foreach(asset quad checker tree palette)
    list(APPEND inputs "${CMAKE_CURRENT_SOURCE_DIR}/content/${asset}.asset.json")
endforeach()
add_custom_command(OUTPUT "${pack}" COMMAND ngin_asset_cooker --output "${pack}" ${inputs}
    DEPENDS ngin_asset_cooker ${inputs} VERBATIM)
add_custom_target(ScenePack DEPENDS "${pack}")

function(scene_player dimension pipeline scene)
    set(name "Engine.${dimension}")
    add_subdirectory("${packages}/NGIN.Renderer.${dimension}" "Renderer.${dimension}")
    add_executable(${name} src/main.cpp)
    target_compile_definitions(${name} PRIVATE SCENE_${dimension})
    target_link_libraries(${name} PRIVATE NGIN::World NGIN::Platform NGIN::Base::IO
        NGIN::Renderer::${pipeline} NGIN::Graphics::Vulkan)
    if(WIN32)
        target_link_libraries(${name} PRIVATE NGIN::Graphics::D3D12)
    endif()
    ngin_compile_shaders(${name} shaders/Anchor.vs.hlsl shaders/Anchor.ps.hlsl)
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/${dimension}")
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${directory}")
    configure_file("content/${scene}.scene.json" "${directory}/scene.json" COPYONLY)
    add_custom_target(${name}.Content
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${pack}" "${directory}/content.ngap"
        DEPENDS ScenePack VERBATIM)
    add_dependencies(${name} ${name}.Content)
    # Keep the fixed pose assertion independent of edits to the live samples.
    add_test(NAME ${name}.Inspect COMMAND ${name} --inspect-scene
        --scene "${CMAKE_CURRENT_SOURCE_DIR}/tests/poses.scene.json")
    add_test(NAME ${name}.InspectDefault COMMAND "${CMAKE_COMMAND}"
        "-DPLAYER=$<TARGET_FILE:${name}>" "-DSCENE=${CMAKE_CURRENT_SOURCE_DIR}/content/${scene}.scene.json"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/InspectDefault.cmake")
    set_tests_properties(${name}.InspectDefault PROPERTIES WORKING_DIRECTORY "${directory}")
    if(dimension STREQUAL "2D")
        set(expected "1,101,[0-9]+,201,[0-9]+,1,0,0,0,0,1,0,0,0,0,1,0")
    else()
        set(expected "2,102,[0-9]+,202,[0-9]+,1,0,0,0,0,1,0,0,0,0,1,0[.]5")
    endif()
    set_tests_properties(${name}.Inspect PROPERTIES WORKING_DIRECTORY "${directory}"
        PASS_REGULAR_EXPRESSION "${expected}")
    add_test(NAME ${name}.InspectEdited COMMAND ${name} --inspect-scene
        --scene "${CMAKE_CURRENT_SOURCE_DIR}/tests/translated.scene.json")
    set_tests_properties(${name}.InspectEdited PROPERTIES WORKING_DIRECTORY "${directory}"
        PASS_REGULAR_EXPRESSION "9007199254740993,101,[0-9]+,201,[0-9]+,1,0,0,5,0,1,0,-2,0,0,1,3,0[.]5,1,0,0[.]25")
    add_test(NAME ${name}.MissingScene COMMAND ${name} --inspect-scene --scene missing.scene.json)
    set_tests_properties(${name}.MissingScene PROPERTIES WORKING_DIRECTORY "${directory}" WILL_FAIL TRUE)
    set(flags)
    if(NGIN_SCENE_VALIDATION)
        list(APPEND flags --validation)
    endif()
    if(NGIN_SCENE_SOFTWARE)
        list(APPEND flags --allow-software)
    endif()
    foreach(api IN LISTS apis)
        add_test(NAME ${name}.${api}.Scene COMMAND ${name} --${api} --verify-scene ${flags})
        set_tests_properties(${name}.${api}.Scene PROPERTIES WORKING_DIRECTORY "${directory}"
            TIMEOUT 60 FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR")
        if(NGIN_SCENE_WINDOW)
            add_test(NAME ${name}.${api}.Window COMMAND ${name} --${api} --verify-window ${flags})
            set_tests_properties(${name}.${api}.Window PROPERTIES WORKING_DIRECTORY "${directory}"
                TIMEOUT 60 RUN_SERIAL TRUE
                PASS_REGULAR_EXPRESSION "12 frames, 12 acquired, 12 presents, resized and restored"
                FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR")
        endif()
    endforeach()
endfunction()

if(NGIN_SCENE_2D)
    scene_player(2D TwoD quad)
endif()
if(NGIN_SCENE_3D)
    scene_player(3D ThreeD grove)
endif()
