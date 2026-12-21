add_executable(NGINShaderBundleTests BundleTests.cpp)
ngin_compile_shaders(NGINShaderBundleTests shaders/Copy.cs.hlsl shaders/Color.ps.hlsl)
add_test(NAME ShaderCompiler.Bundle COMMAND NGINShaderBundleTests)
add_test(NAME ShaderCompiler.Context
    COMMAND "${CMAKE_COMMAND}" "-DTOOL=$<TARGET_FILE:ngin_shader_compiler>"
            "-DSHADERS=${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/shader context"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Context.cmake")

add_executable(NGINShaderGraphicsTests GraphicsTests.cpp)
target_include_directories(NGINShaderGraphicsTests PRIVATE ../../NGIN.Graphics/include)
ngin_compile_shaders(NGINShaderGraphicsTests shaders/Large.ps.hlsl shaders/Position.vs.hlsl shaders/Increment.cs.hlsl)
add_test(NAME ShaderCompiler.Graphics COMMAND NGINShaderGraphicsTests)
