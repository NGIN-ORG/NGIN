add_executable(NGINAssetTests PackTests.cpp)
target_link_libraries(NGINAssetTests PRIVATE NGIN::Assets NGIN::Base::IO)
set(work "${CMAKE_CURRENT_BINARY_DIR}/scratch")
add_test(NAME Assets.Cook COMMAND "${CMAKE_COMMAND}"
    "-DTOOL=$<TARGET_FILE:ngin_asset_cooker>" "-DWORK=${work}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/CookTests.cmake")
set_tests_properties(Assets.Cook PROPERTIES FIXTURES_SETUP CookedAssets)
add_test(NAME Assets.Read COMMAND NGINAssetTests "${work}/clean.ngap" "${work}/incremental.ngap")
set_tests_properties(Assets.Read PROPERTIES FIXTURES_REQUIRED CookedAssets)
