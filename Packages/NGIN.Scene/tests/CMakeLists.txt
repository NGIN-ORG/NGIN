add_executable(NGINSceneTests SceneTests.cpp)
target_link_libraries(NGINSceneTests PRIVATE NGIN::Scene NGIN::Base::IO)
add_dependencies(NGINSceneTests ngin_asset_cooker)
set(scenes "${CMAKE_CURRENT_SOURCE_DIR}/../../../Examples/Engine.Scene/content")
set(pack "${CMAKE_CURRENT_BINARY_DIR}/content.ngap")
add_test(NAME Scene.Cook COMMAND ngin_asset_cooker --output "${pack}"
    "${scenes}/quad.asset.json" "${scenes}/checker.asset.json"
    "${scenes}/tree.asset.json" "${scenes}/palette.asset.json")
set_tests_properties(Scene.Cook PROPERTIES FIXTURES_SETUP ScenePack)
add_test(NAME Scene.Documents COMMAND NGINSceneTests "${pack}" "${scenes}/quad.scene.json" "${scenes}/grove.scene.json")
set_tests_properties(Scene.Documents PROPERTIES FIXTURES_REQUIRED ScenePack)
