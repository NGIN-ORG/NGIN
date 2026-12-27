add_executable(NGINEditorTests SessionTests.cpp)
target_link_libraries(NGINEditorTests PRIVATE NGIN::Editor)
add_dependencies(NGINEditorTests ngin_asset_cooker)
set(scenes "${CMAKE_CURRENT_SOURCE_DIR}/../../../Examples/Engine.Scene/content")
set(pack "${CMAKE_CURRENT_BINARY_DIR}/content.ngap")
add_test(NAME Editor.Cook COMMAND ngin_asset_cooker --output "${pack}"
    "${scenes}/tree.asset.json" "${scenes}/palette.asset.json")
set_tests_properties(Editor.Cook PROPERTIES FIXTURES_SETUP EditorPack)
add_test(NAME Editor.Session COMMAND NGINEditorTests "${pack}")
set_tests_properties(Editor.Session PROPERTIES FIXTURES_REQUIRED EditorPack)

add_executable(NGINInspectorTests InspectorTests.cpp)
target_link_libraries(NGINInspectorTests PRIVATE NGIN::Editor::Inspector)
add_test(NAME Editor.Inspector COMMAND NGINInspectorTests)
