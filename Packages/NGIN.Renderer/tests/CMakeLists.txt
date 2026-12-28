option(NGIN_RENDERER_TEST_SOFTWARE "Allow software devices in renderer tests" OFF)
option(NGIN_RENDERER_TEST_VALIDATION "Enable graphics API validation" OFF)

foreach(d IN ITEMS 2D 3D)
    if(NOT TARGET NGIN.Renderer.${d})
        add_subdirectory("../../NGIN.Renderer.${d}" "${CMAKE_CURRENT_BINARY_DIR}/_${d}" EXCLUDE_FROM_ALL)
    endif()
endforeach()

set(fixtures "${CMAKE_CURRENT_SOURCE_DIR}/../../../Examples/Engine.Scene/content")
set(sources "${fixtures}/quad.asset.json" "${fixtures}/checker.asset.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/fans.asset.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/mapped.asset.json" "${CMAKE_CURRENT_SOURCE_DIR}/normal.asset.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/orm.asset.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/minified.asset.json"
            "${fixtures}/tree.asset.json" "${fixtures}/palette.asset.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/overlay.asset.json" "${CMAKE_CURRENT_SOURCE_DIR}/tint.asset.json")
set(pack "${CMAKE_CURRENT_BINARY_DIR}/reference.ngap")
add_custom_command(OUTPUT "${pack}" COMMAND ngin_asset_cooker --output "${pack}" ${sources}
    DEPENDS ngin_asset_cooker ${sources} VERBATIM)
add_executable(NGINRendererTests Offscreen.cpp MeshletTests.cpp "${pack}")
target_link_libraries(NGINRendererTests PRIVATE NGIN::Renderer::TwoD NGIN::Renderer::ThreeD NGIN::Base::IO)

set(flags)
if(NGIN_RENDERER_TEST_SOFTWARE)
    list(APPEND flags --allow-software)
endif()
if(NGIN_RENDERER_TEST_VALIDATION)
    list(APPEND flags --validation)
endif()
set(apis Vulkan)
if(WIN32)
    list(APPEND apis D3D12)
endif()
foreach(api IN LISTS apis)
    if(NOT TARGET NGIN::Graphics::${api})
        add_subdirectory("../../NGIN.Graphics.Backend.${api}" "${CMAKE_CURRENT_BINARY_DIR}/_${api}" EXCLUDE_FROM_ALL)
    endif()
    target_link_libraries(NGINRendererTests PRIVATE NGIN::Graphics::${api})
    add_test(NAME "Renderer.${api}.Offscreen" COMMAND NGINRendererTests ${api} "${pack}" ${flags})
    set_tests_properties("Renderer.${api}.Offscreen" PROPERTIES
        FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR" TIMEOUT 90)
endforeach()
