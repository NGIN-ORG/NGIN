cmake_minimum_required(VERSION 3.25)
project(NGIN.Editor.Tool LANGUAGES CXX)
option(NGIN_EDITOR_WINDOW "Test a live desktop window" OFF)
option(NGIN_EDITOR_VALIDATION "Validate graphics API calls" OFF)
option(NGIN_EDITOR_SOFTWARE "Allow software devices" OFF)
option(NGIN_EDITOR_LANDSCAPE "Compose the built-in landscape workspace" ON)
enable_testing()
set(packages "${CMAKE_CURRENT_SOURCE_DIR}/../../Packages")
foreach(package Reflection Editor World Platform ShaderCompiler Graphics.Backend.Vulkan Renderer.2D Renderer.3D UI.Renderer.Graphics)
    add_subdirectory("${packages}/NGIN.${package}" "${package}")
endforeach()
add_subdirectory("${packages}/NGIN.Log" Log)

add_library(EditorModel STATIC src/Controller.cpp src/Docking.cpp src/Layout.cpp src/Interaction.cpp src/Transform.cpp src/Viewport.cpp src/Workspace.cpp src/ProjectJobs.cpp)
target_sources(EditorModel PRIVATE src/AssetRecipes.cpp src/AssetCommands.cpp src/AssetInspector.cpp)
target_sources(EditorModel PRIVATE src/ExtensionHost.cpp src/ExtensionUI.cpp src/ExtensionDocument.cpp)
target_sources(EditorModel PRIVATE src/Commands.cpp src/HostCommands.cpp src/Palette.cpp src/Pointer.cpp src/SceneCommands.cpp src/BoundsExtension.cpp)
target_sources(EditorModel PRIVATE src/WorldCommands.cpp src/WorldServices.cpp)
target_link_libraries(EditorModel PUBLIC NGIN::Editor::Inspector NGIN::World NGIN::Platform::Input NGIN::Base::Serialization NGIN::Graphics NGIN::Log
    PRIVATE NGIN::Assets::Cooking NGIN::Base::IO)
if(NGIN_EDITOR_LANDSCAPE)
    add_library(EditorLandscapeWorkspace OBJECT src/Landscape.cpp src/WorldTools.cpp)
    target_link_libraries(EditorLandscapeWorkspace PRIVATE NGIN::Editor::Inspector NGIN::World
        NGIN::Platform::Input NGIN::Base::Serialization NGIN::Graphics NGIN::Log)
    target_sources(EditorModel PRIVATE $<TARGET_OBJECTS:EditorLandscapeWorkspace>)
else()
    target_compile_definitions(EditorModel PUBLIC NGIN_EDITOR_WITHOUT_LANDSCAPE)
endif()
add_executable(NGIN.Editor src/main.cpp src/Panels.cpp src/Display.cpp src/Guides.cpp src/Previews.cpp src/ScenePreview.cpp)
target_sources(NGIN.Editor PRIVATE src/CommandHost.cpp)
target_link_libraries(NGIN.Editor PRIVATE EditorModel NGIN::Base::IO NGIN::Platform NGIN::Renderer::TwoD NGIN::Renderer::ThreeD
    NGIN::UI::Renderer::Graphics NGIN::Graphics::Vulkan NGIN::ShaderCompiler::Live)
set(apis vulkan)
if(WIN32)
    add_subdirectory("${packages}/NGIN.Graphics.Backend.D3D12" d3d12)
    target_link_libraries(NGIN.Editor PRIVATE NGIN::Graphics::D3D12)
    list(APPEND apis d3d12)
endif()

set(content "${CMAKE_CURRENT_SOURCE_DIR}/../../Examples/Engine.Scene/content")
set(pack "${CMAKE_CURRENT_BINARY_DIR}/content.ngap")
set(sources)
foreach(asset quad checker tree palette)
    list(APPEND sources "${content}/${asset}.asset.json")
endforeach()
add_custom_command(OUTPUT "${pack}" COMMAND ngin_asset_cooker --output "${pack}" ${sources}
    DEPENDS ngin_asset_cooker ${sources} VERBATIM)
add_custom_target(EditorAssets ALL DEPENDS "${pack}")
# This test module draws onto the same device as the editor. Its static
# Graphics dependency must be suitable for linking into a shared object.
set_property(TARGET NGIN.Graphics PROPERTY POSITION_INDEPENDENT_CODE ON)
add_library(EditorPreviewFixture MODULE tests/PreviewFixture.cpp)
target_link_libraries(EditorPreviewFixture PRIVATE NGIN::Editor NGIN::World NGIN::Graphics)
foreach(test Diagnostic Transform Viewport Controller Workspace Docking Job Palette Command SceneCommand Asset Extension)
    add_executable(Editor${test}Tests tests/${test}Tests.cpp)
    target_link_libraries(Editor${test}Tests PRIVATE EditorModel)
    set(args)
    if(test MATCHES "^(Viewport|Controller|Palette|Command|SceneCommand|Asset|Extension)$")
        add_dependencies(Editor${test}Tests EditorAssets)
        list(APPEND args "${pack}")
    endif()
    if(test MATCHES "^(Controller|Palette|Command|SceneCommand|Asset|Extension)$")
        list(APPEND args "${content}" "${CMAKE_CURRENT_BINARY_DIR}/edits-${test}")
    endif()
    add_test(NAME Editor.${test} COMMAND Editor${test}Tests ${args})
endforeach()

add_dependencies(EditorCommandTests EditorJobTests)
find_package(Python3 3.11 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    set(mcp "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/McpTests.py"
        --editor "$<TARGET_FILE:NGIN.Editor>" --scene "${content}/grove.scene.json" --pack "${pack}")
    add_test(NAME Editor.MCP COMMAND ${mcp} --native "$<TARGET_FILE:EditorCommandTests>")
    add_test(NAME Editor.WorldReplay COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/WorldReplay.py"
        --editor "$<TARGET_FILE:NGIN.Editor>" --pack "${pack}")
    set_tests_properties(Editor.MCP Editor.WorldReplay PROPERTIES TIMEOUT 90)
    if(WIN32 AND NGIN_EDITOR_WINDOW)
        add_test(NAME Editor.LiveMCP COMMAND ${mcp} --live)
        set_tests_properties(Editor.LiveMCP PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
    endif()
endif()

# Compile the replacement against the public SDK alone. The fixture links
# that same entry point into a synthetic native-input session, without a GPU.
add_library(EditorSplineFixture OBJECT ../../Examples/Editor.Spline/Route.cpp)
target_link_libraries(EditorSplineFixture PRIVATE NGIN::Editor::SDK)
add_executable(EditorSplineTests tests/SplineTests.cpp $<TARGET_OBJECTS:EditorSplineFixture>)
target_link_libraries(EditorSplineTests PRIVATE EditorModel)
add_dependencies(EditorSplineTests EditorAssets)
add_test(NAME Editor.Spline COMMAND EditorSplineTests "${pack}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Examples/Engine.Meadow/content/kit/mere.scene.json"
    "${CMAKE_CURRENT_BINARY_DIR}/edits-Spline")

add_executable(EditorResilienceTests tests/ResilienceTests.cpp)
target_link_libraries(EditorResilienceTests PRIVATE EditorModel)
add_dependencies(EditorResilienceTests EditorAssets)
foreach(mode Recovery PlayStress)
    add_test(NAME Editor.${mode} COMMAND "${CMAKE_COMMAND}"
        "-DTEST=$<TARGET_FILE:EditorResilienceTests>" "-DPACK=${pack}" "-DMODE=${mode}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/Resilience.cmake")
endforeach()

set(flags)
add_test(NAME Editor.EditLatency.Options COMMAND NGIN.Editor --verify-edit --frames 1)
set_tests_properties(Editor.EditLatency.Options PROPERTIES PASS_REGULAR_EXPRESSION "standalone cooked viewport test")
add_test(NAME Editor.Shader.Relative COMMAND NGIN.Editor --shader-path example.ps.hlsl)
set_tests_properties(Editor.Shader.Relative PROPERTIES PASS_REGULAR_EXPRESSION "requires an absolute path")
add_test(NAME Editor.Preview.Relative COMMAND NGIN.Editor --preview-library relative)
set_tests_properties(Editor.Preview.Relative PROPERTIES PASS_REGULAR_EXPRESSION "requires an absolute path")
add_test(NAME Editor.Preview.Flat COMMAND NGIN.Editor --scene "${content}/quad.scene.json" --pack "${pack}"
    --2d --preview-library "$<TARGET_FILE:NGIN.Editor>")
set_tests_properties(Editor.Preview.Flat PROPERTIES PASS_REGULAR_EXPRESSION "needs a 3D")
if(NGIN_EDITOR_VALIDATION)
    list(APPEND flags --validation)
endif()
if(NGIN_EDITOR_SOFTWARE)
    list(APPEND flags --allow-software)
endif()
foreach(api IN LISTS apis)
    add_test(NAME Editor.${api}.Shader COMMAND NGIN.Editor --${api} --scene "${content}/grove.scene.json"
        --pack "${pack}" --shader-path "${packages}/NGIN.Renderer.3D/shaders/Surface.ps.hlsl" --verify ${flags})
    set_tests_properties(Editor.${api}.Shader PROPERTIES TIMEOUT 90
        FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|Shader rejected")
    add_test(NAME Editor.${api}.ShaderFallback COMMAND NGIN.Editor --${api} --scene "${content}/grove.scene.json"
        --pack "${pack}" --shader-path "${packages}/NGIN.ShaderCompiler/tests/shaders/Color.ps.hlsl" --verify ${flags})
    set_tests_properties(Editor.${api}.ShaderFallback PROPERTIES TIMEOUT 90
        PASS_REGULAR_EXPRESSION "Shader rejected.*unused or duplicate bindings"
        FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR")
    add_test(NAME Editor.${api}.Preview COMMAND NGIN.Editor --${api} --scene "${content}/grove.scene.json"
        --pack "${pack}" --preview-library "$<TARGET_FILE:EditorPreviewFixture>" --verify ${flags})
    set_tests_properties(Editor.${api}.Preview PROPERTIES TIMEOUT 90
        FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR")
    foreach(view grove quad)
        set(args --${api} --scene "${content}/${view}.scene.json" --pack "${pack}" ${flags})
        if(view STREQUAL quad)
            list(APPEND args --2d)
        endif()
        add_test(NAME Editor.${api}.${view} COMMAND NGIN.Editor ${args} --verify)
        set_tests_properties(Editor.${api}.${view} PROPERTIES TIMEOUT 90
            FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR")
    endforeach()
    if(NGIN_EDITOR_WINDOW)
        add_test(NAME Editor.${api}.EditLatency COMMAND NGIN.Editor --${api} --scene "${content}/grove.scene.json"
            --pack "${pack}" --verify-edit ${flags})
        set_tests_properties(Editor.${api}.EditLatency PROPERTIES RUN_SERIAL TRUE TIMEOUT 90
            FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR")
        add_test(NAME Editor.${api}.PlayStress COMMAND NGIN.Editor --${api} --scene "${content}/grove.scene.json"
            --pack "${pack}" --verify-play ${flags})
        set_tests_properties(Editor.${api}.PlayStress PROPERTIES RUN_SERIAL TRUE TIMEOUT 90
            FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR")
        add_test(NAME Editor.${api}.Window COMMAND NGIN.Editor --${api} --scene "${content}/grove.scene.json"
            --pack "${pack}" --frames 12 ${flags})
        set_tests_properties(Editor.${api}.Window PROPERTIES RUN_SERIAL TRUE TIMEOUT 90
            FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR")
        add_test(NAME Editor.${api}.Docking COMMAND NGIN.Editor --${api} --scene "${content}/grove.scene.json"
            --pack "${pack}" --verify-docking ${flags})
        set_tests_properties(Editor.${api}.Docking PROPERTIES RUN_SERIAL TRUE TIMEOUT 90
            FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR")
        add_test(NAME Editor.${api}.PreviewDocking COMMAND NGIN.Editor --${api} --scene "${content}/grove.scene.json"
            --pack "${pack}" --preview-library "$<TARGET_FILE:EditorPreviewFixture>" --verify-docking ${flags})
        set_tests_properties(Editor.${api}.PreviewDocking PROPERTIES RUN_SERIAL TRUE TIMEOUT 90
            FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR")
    endif()
endforeach()
