cmake_minimum_required(VERSION 3.25)
project(NGIN.ShaderCompiler VERSION 0.1 LANGUAGES CXX)

if(TARGET NGIN::ShaderCompiler::Bundle)
    return()
endif()
add_library(ngin_shader_bundle INTERFACE)
add_library(NGIN::ShaderCompiler::Bundle ALIAS ngin_shader_bundle)
target_include_directories(ngin_shader_bundle INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(ngin_shader_bundle INTERFACE cxx_std_23)

# The consumer of a cross-compiled bundle only needs Bundle.hpp.
if(CMAKE_CROSSCOMPILING)
    return()
endif()
if(NOT TARGET NGIN::Base::Serialization)
    add_subdirectory("../NGIN.Base" "${CMAKE_CURRENT_BINARY_DIR}/_ngin_base" EXCLUDE_FROM_ALL)
endif()

# Windows Kits can ship a DXC without SPIR-V. Vulkan SDK builds can lack dxil.dll.
find_program(NGIN_DXC_SPIRV NAMES dxc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
if(WIN32)
    file(GLOB _windows_kit_dirs "C:/Program Files (x86)/Windows Kits/10/bin/*/x64")
    list(SORT _windows_kit_dirs COMPARE NATURAL ORDER DESCENDING)
    find_program(NGIN_DXC_DXIL NAMES dxc HINTS ${_windows_kit_dirs})
else()
    find_program(NGIN_DXC_DXIL NAMES dxc)
endif()

add_executable(ngin_shader_compiler src/main.cpp src/Reflection.cpp)
set_target_properties(ngin_shader_compiler PROPERTIES OUTPUT_NAME ngin-shader-compiler)
target_link_libraries(ngin_shader_compiler PRIVATE
    NGIN::Base::IO NGIN::Base::Serialization NGIN::ShaderCompiler::Bundle)
foreach(_kind IN ITEMS SPIRV DXIL)
    if(EXISTS "${NGIN_DXC_${_kind}}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${NGIN_DXC_${_kind}}")
        file(SHA256 "${NGIN_DXC_${_kind}}" _compiler_digest)
        target_compile_definitions(ngin_shader_compiler PRIVATE
            NGIN_DXC_${_kind}="${NGIN_DXC_${_kind}}" NGIN_DXC_${_kind}_ID="${_compiler_digest}")
    else()
        target_compile_definitions(ngin_shader_compiler PRIVATE NGIN_DXC_${_kind}="" NGIN_DXC_${_kind}_ID="")
    endif()
endforeach()

# Native CMake consumers use the same generator as the ngin CompileShaders action.
function(ngin_compile_shaders target)
    set(_output "${CMAKE_CURRENT_BINARY_DIR}/${target}.shaders.generated.cpp")
    cmake_parse_arguments(PARSE_ARGV 1 SHADER "" "BUNDLE" "")
    if(NOT SHADER_BUNDLE)
        set(SHADER_BUNDLE Shaders)
    endif()
    set(_sources)
    foreach(_source IN LISTS SHADER_UNPARSED_ARGUMENTS)
        cmake_path(ABSOLUTE_PATH _source NORMALIZE OUTPUT_VARIABLE _path)
        list(APPEND _sources "${_path}")
    endforeach()
    add_custom_command(OUTPUT "${_output}"
        COMMAND ngin_shader_compiler --bundle "${SHADER_BUNDLE}" --output "${_output}" --depfile "${_output}.d" ${_sources}
        DEPENDS ngin_shader_compiler ${_sources}
        DEPFILE "${_output}.d"
        VERBATIM)
    target_sources(${target} PRIVATE "${_output}")
    target_link_libraries(${target} PRIVATE NGIN::ShaderCompiler::Bundle)
endfunction()

option(NGIN_SHADER_COMPILER_BUILD_TESTS "Run offline DXC and shader bundle tests" ${PROJECT_IS_TOP_LEVEL})
if(NGIN_SHADER_COMPILER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
