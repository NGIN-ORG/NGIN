add_executable(NGINShaderBundleTests BundleTests.cpp)
ngin_compile_shaders(NGINShaderBundleTests shaders/Copy.cs.hlsl shaders/Color.ps.hlsl)
add_test(NAME ShaderCompiler.Bundle COMMAND NGINShaderBundleTests)
add_executable(NGINShaderLiveTests LiveTests.cpp)
target_link_libraries(NGINShaderLiveTests PRIVATE NGIN::ShaderCompiler::Live)
add_test(NAME ShaderCompiler.Live COMMAND NGINShaderLiveTests)
set_tests_properties(ShaderCompiler.Live PROPERTIES TIMEOUT 90)
add_test(NAME ShaderCompiler.Context
    COMMAND "${CMAKE_COMMAND}" "-DTOOL=$<TARGET_FILE:ngin_shader_compiler>"
            "-DSHADERS=${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "-DSPIRV_CROSS=${NGIN_SPIRV_CROSS}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/shader context"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Context.cmake")

add_executable(NGINShaderGraphicsTests GraphicsTests.cpp)
target_include_directories(NGINShaderGraphicsTests PRIVATE ../../NGIN.Graphics/include)
ngin_compile_shaders(NGINShaderGraphicsTests shaders/Large.ps.hlsl shaders/Position.vs.hlsl shaders/Increment.cs.hlsl)
add_test(NAME ShaderCompiler.Graphics COMMAND NGINShaderGraphicsTests)

if(NGIN_SPIRV_CROSS)
    add_executable(NGINShaderOpenGLTests OpenGLTests.cpp)
    target_include_directories(NGINShaderOpenGLTests PRIVATE ../../NGIN.Graphics/include)
    ngin_compile_shaders(NGINShaderOpenGLTests OPENGL
        shaders/Position.vs.hlsl shaders/Masked.ps.hlsl shaders/Increment.cs.hlsl)
    add_test(NAME ShaderCompiler.OpenGL COMMAND NGINShaderOpenGLTests)
endif()
