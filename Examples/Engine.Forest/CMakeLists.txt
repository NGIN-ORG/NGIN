cmake_minimum_required(VERSION 3.25)
project(Engine.Forest LANGUAGES CXX)
option(NGIN_FOREST_SOFTWARE "Allow software devices in rendering tests" OFF)
option(NGIN_FOREST_WINDOW "Exercise interactive presentation" OFF)
option(NGIN_FOREST_VALIDATION "Enable GPU validation in tests" OFF)
enable_testing()
set(packages "${CMAKE_CURRENT_LIST_DIR}/../../Packages")
foreach(package Graphics RenderGraph ShaderCompiler Graphics.Backend.Vulkan Engine Platform World Renderer.Visibility Renderer.Overlay)
    add_subdirectory("${packages}/NGIN.${package}" "${package}")
endforeach()
add_library(ForestRoute STATIC src/Grove.cpp src/Route.cpp src/Stream.cpp src/Probes.cpp)
target_link_libraries(ForestRoute PUBLIC NGIN::World NGIN::Base::IO NGIN::Base::Execution)
configure_file(content/briar.scene.json briar.scene.json COPYONLY)
configure_file(content/review.scene.json review.scene.json COPYONLY)
add_executable(ForestRouteAssets EXCLUDE_FROM_ALL tools/RouteAssets.cpp)
target_link_libraries(ForestRouteAssets PRIVATE ForestRoute)
set(preview "${CMAKE_CURRENT_BINARY_DIR}/preview")
set(previewPack "${CMAKE_CURRENT_BINARY_DIR}/briar.ngap")
set(previewInputs)
foreach(asset palette 3900 3901 3902 3903 3904 3905)
    list(APPEND previewInputs "${preview}/${asset}.asset.json")
endforeach()
add_custom_command(OUTPUT "${previewPack}" BYPRODUCTS ${previewInputs}
    COMMAND ForestRouteAssets "${preview}"
    COMMAND ngin_asset_cooker --output "${previewPack}" ${previewInputs}
    DEPENDS ForestRouteAssets ngin_asset_cooker VERBATIM)
add_custom_target(ForestRoutePack DEPENDS "${previewPack}")
add_executable(Engine.Forest src/main.cpp src/Renderer.cpp src/Game.cpp src/Ambience.cpp)
add_executable(ForestCompare tools/Compare.cpp)
target_compile_features(ForestCompare PRIVATE cxx_std_23)
target_link_libraries(Engine.Forest PRIVATE ForestRoute)
target_link_libraries(Engine.Forest PRIVATE NGIN::Engine NGIN::Platform NGIN::RenderGraph NGIN::Graphics::Vulkan NGIN::Renderer::Visibility)
target_link_libraries(Engine.Forest PRIVATE NGIN::Base::Serialization NGIN::Renderer::Overlay)
target_compile_definitions(Engine.Forest PRIVATE FOREST_BUILD_CONFIGURATION="$<CONFIG>")
set(apis vulkan)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(OpenGL QUIET)
    find_package(X11 QUIET)
    if(OpenGL_FOUND AND TARGET X11::xcb AND NGIN_SPIRV_CROSS)
        set(gl_default ON)
    endif()
    option(NGIN_FOREST_OPENGL "Build the GLX renderer and GLSL shader variants" ${gl_default})
    if(NGIN_FOREST_OPENGL)
        add_subdirectory("${packages}/NGIN.Graphics.Backend.OpenGL" opengl)
        target_link_libraries(Engine.Forest PRIVATE NGIN::Graphics::OpenGL)
        set(shader_options OPENGL)
        # GLX also needs a display for offscreen tests.
        if(NGIN_FOREST_WINDOW)
            list(APPEND apis opengl)
        endif()
    endif()
endif()
ngin_compile_shaders(Engine.Forest ${shader_options}
    shaders/Cull.cs.hlsl shaders/Compact.cs.hlsl shaders/CompactMesh.cs.hlsl
    shaders/Shadow.vs.hlsl shaders/Contact.vs.hlsl shaders/Forest.vs.hlsl shaders/Forest.ps.hlsl
    shaders/MeshCull.cs.hlsl shaders/Forest.ms.hlsl shaders/Shadow.ps.hlsl
    shaders/Occluders.vs.hlsl shaders/DepthCull.cs.hlsl shaders/DepthMeshCull.cs.hlsl
    shaders/Sky.vs.hlsl shaders/Sky.ps.hlsl shaders/Display.vs.hlsl shaders/Region.vs.hlsl shaders/Display.ps.hlsl
    shaders/Glow.ps.hlsl shaders/Blur.ps.hlsl shaders/Lights.cs.hlsl
    shaders/Water.vs.hlsl shaders/Water.ps.hlsl
    shaders/Motion.vs.hlsl shaders/Motion.ms.hlsl shaders/Motion.ps.hlsl shaders/Temporal.ps.hlsl shaders/DisplayTemporal.ps.hlsl
    shaders/Diagnostic.vs.hlsl shaders/Diagnostic.ms.hlsl shaders/Diagnostic.ps.hlsl
    shaders/DisplayHdr.ps.hlsl shaders/DisplayTemporalHdr.ps.hlsl shaders/HudHdr.vs.hlsl
    shaders/Sprite.vs.hlsl shaders/Sprite.ps.hlsl shaders/Hud.vs.hlsl shaders/Hud.ps.hlsl)
if(WIN32)
    add_subdirectory("${packages}/NGIN.Graphics.Backend.D3D12" d3d12)
    target_link_libraries(Engine.Forest PRIVATE NGIN::Graphics::D3D12)
    list(APPEND apis d3d12)
endif()
set(flags --width 512 --height 288 --shadow-size 768)
if(NGIN_FOREST_SOFTWARE)
    list(APPEND flags --allow-software)
endif()
if(NGIN_FOREST_VALIDATION)
    list(APPEND flags --validation)
endif()
foreach(api IN LISTS apis)
    add_test(NAME Forest.${api} COMMAND Engine.Forest --${api} ${flags} --verify)
    add_test(NAME Forest.${api}.Mesh COMMAND Engine.Forest --${api} ${flags} --mesh --verify)
    add_test(NAME Forest.${api}.HiZ COMMAND Engine.Forest --${api} ${flags} --width 513 --height 289 --hiz --verify)
    add_test(NAME Forest.${api}.MeshHiZ COMMAND Engine.Forest --${api} ${flags} --mesh --hiz --verify)
    add_test(NAME Forest.${api}.Temporal COMMAND Engine.Forest --${api} ${flags} --taa --verify)
    add_test(NAME Forest.${api}.Probes COMMAND Engine.Forest --${api} ${flags} --probes --mesh --verify)
    add_test(NAME Forest.${api}.Hdr COMMAND Engine.Forest --${api} ${flags} --hdr --no-probes --verify)
    set_tests_properties(Forest.${api}.Hdr PROPERTIES TIMEOUT 150
        FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error")
    set_tests_properties(Forest.${api}.Probes PROPERTIES TIMEOUT 150
        FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error")
    add_test(NAME Forest.${api}.MeshTemporal COMMAND Engine.Forest --${api} ${flags} --mesh --hiz --taa --hdr --verify)
    set_tests_properties(Forest.${api}.Temporal Forest.${api}.MeshTemporal PROPERTIES TIMEOUT 150
        FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error")
    add_test(NAME Forest.${api}.Camera COMMAND Engine.Forest --${api} ${flags} --camera-route
        --trail-step 345 --capture "${CMAKE_CURRENT_BINARY_DIR}/bridge-${api}.ppm")
    add_test(NAME Forest.${api}.Kingfisher COMMAND Engine.Forest --${api} ${flags} --camera-route --taa
        --scene "${CMAKE_CURRENT_SOURCE_DIR}/content/kingfisher.scene.json" --trail-step 258
        --capture "${CMAKE_CURRENT_BINARY_DIR}/kingfisher-${api}.ppm")
    set_tests_properties(Forest.${api}.Camera Forest.${api}.Kingfisher PROPERTIES TIMEOUT 90
        FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error")
    set_tests_properties(Forest.${api}.HiZ Forest.${api}.MeshHiZ PROPERTIES TIMEOUT 120
        FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error")
    set_tests_properties(Forest.${api}.Mesh PROPERTIES TIMEOUT 120
        FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error")
    set_tests_properties(Forest.${api} PROPERTIES TIMEOUT 120 FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error")
    if(NGIN_FOREST_WINDOW)
        add_test(NAME Forest.${api}.Benchmark COMMAND Engine.Forest --${api} ${flags} --still-air --benchmark 4
            --record "${CMAKE_CURRENT_BINARY_DIR}/benchmark-${api}.json" --trace)
        set_tests_properties(Forest.${api}.Benchmark PROPERTIES TIMEOUT 90
            PASS_REGULAR_EXPRESSION "4 samples .* fps .* p50 .* p95 .* p99 .* worst"
            FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error")
        add_test(NAME Forest.${api}.Window COMMAND Engine.Forest --${api} ${flags} --frames 12)
        set_tests_properties(Forest.${api}.Window PROPERTIES TIMEOUT 90 FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error")
        add_test(NAME Forest.${api}.PresentedScene COMMAND Engine.Forest --${api} ${flags} --frames 12 --hdr
            --scene "${CMAKE_CURRENT_SOURCE_DIR}/content/briar.scene.json" --camera-route)
        set_tests_properties(Forest.${api}.PresentedScene PROPERTIES TIMEOUT 90
            PASS_REGULAR_EXPRESSION "HDR active|HDR unavailable"
            FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error")
        add_test(NAME Forest.${api}.Expedition COMMAND Engine.Forest --${api} ${flags} --expedition --benchmark 4)
        if(WIN32 AND NOT NGIN_FOREST_SOFTWARE)
            add_test(NAME Forest.${api}.PreparedCut COMMAND Engine.Forest --${api} ${flags}
                --scene "${CMAKE_CURRENT_SOURCE_DIR}/tests/cut.scene.json" --camera-route --taa --benchmark 4
                --record "${CMAKE_CURRENT_BINARY_DIR}/cut-${api}.json" --trace --gpu-timings)
            set_tests_properties(Forest.${api}.PreparedCut PROPERTIES TIMEOUT 120
                PASS_REGULAR_EXPRESSION "Camera cuts . 1 prepared, 0 cold"
                FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|Forest stream fell behind")
        endif()
        set_tests_properties(Forest.${api}.Expedition PROPERTIES TIMEOUT 90
            PASS_REGULAR_EXPRESSION "0 inner cell misses"
            FAIL_REGULAR_EXPRESSION "Vulkan validation error|D3D12 ERROR|OpenGL validation error|Forest stream fell behind")
    endif()
endforeach()
add_test(NAME Forest.SoakNeedsLimits COMMAND Engine.Forest --soak-seconds 1)
add_test(NAME Forest.FreezeNeedsStationary COMMAND Engine.Forest --benchmark 4 --freeze-stream)
add_test(NAME Forest.NoCullNeedsIndexed COMMAND Engine.Forest --benchmark 4 --no-cull --mesh)
set_tests_properties(Forest.FreezeNeedsStationary Forest.NoCullNeedsIndexed PROPERTIES WILL_FAIL TRUE)
set_tests_properties(Forest.SoakNeedsLimits PROPERTIES WILL_FAIL TRUE)
if(WIN32)
    foreach(api IN ITEMS vulkan d3d12)
        add_test(NAME Forest.${api}.Diagnostics COMMAND "${CMAKE_COMMAND}"
            "-DPLAYER=$<TARGET_FILE:Engine.Forest>" "-DCOMPARE=$<TARGET_FILE:ForestCompare>"
            "-DAPI=${api}" "-DVALIDATION=${NGIN_FOREST_VALIDATION}" "-DSOFTWARE=${NGIN_FOREST_SOFTWARE}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/Diagnostics.cmake")
        set_tests_properties(Forest.${api}.Diagnostics PROPERTIES TIMEOUT 300)
    endforeach()
    if(NGIN_FOREST_WINDOW)
        # Launch directly. Wrapping a Win32 player in execute_process can
        # suppress its initial WM_SIZE and stall the first present.
        foreach(cap IN ITEMS 1 1536)
            add_test(NAME Forest.d3d12.Soak${cap}MiB COMMAND Engine.Forest --d3d12 --width 640 --height 360
                --mute --soak-seconds 1 --memory-mib ${cap} --soak-log "${CMAKE_CURRENT_BINARY_DIR}/soak-${cap}.csv")
            set_tests_properties(Forest.d3d12.Soak${cap}MiB PROPERTIES TIMEOUT 90)
        endforeach()
        set_tests_properties(Forest.d3d12.Soak1MiB PROPERTIES PASS_REGULAR_EXPRESSION "Soak memory cap exceeded")
    endif()
endif()
add_executable(ForestGroveTests tests/GroveTests.cpp src/Grove.cpp)
target_link_libraries(ForestGroveTests PRIVATE NGIN::Scene)
target_compile_features(ForestGroveTests PRIVATE cxx_std_23)
add_test(NAME Forest.Grove COMMAND ForestGroveTests)
add_executable(ForestProbeTests tests/ProbeTests.cpp)
target_link_libraries(ForestProbeTests PRIVATE ForestRoute)
add_test(NAME Forest.Probes COMMAND ForestProbeTests)
add_executable(ForestGameTests tests/GameTests.cpp src/Game.cpp)
target_link_libraries(ForestGameTests PRIVATE ForestRoute NGIN::Engine NGIN::Platform::Input)
configure_file(tests/tint.scene.json tint.scene.json COPYONLY)
add_test(NAME Forest.Game COMMAND ForestGameTests)
add_executable(ForestAmbienceTests tests/AmbienceTests.cpp src/Ambience.cpp)
target_link_libraries(ForestAmbienceTests PRIVATE ForestRoute)
add_test(NAME Forest.Ambience COMMAND ForestAmbienceTests)
add_executable(ForestStreamTests tests/StreamTests.cpp)
target_link_libraries(ForestStreamTests PRIVATE ForestRoute)
add_test(NAME Forest.Stream COMMAND ForestStreamTests --survey)
add_executable(ForestRunRecordTests tests/RunRecordTests.cpp)
target_link_libraries(ForestRunRecordTests PRIVATE NGIN::Base::Serialization NGIN::Graphics NGIN::Scene)
add_test(NAME Forest.RunRecord COMMAND ForestRunRecordTests)
add_test(NAME Forest.RecordNeedsBenchmark COMMAND Engine.Forest --record invalid.json)
set_tests_properties(Forest.RecordNeedsBenchmark PROPERTIES WILL_FAIL TRUE)
add_test(NAME Forest.TraceNeedsRecord COMMAND Engine.Forest --benchmark 4 --trace)
set_tests_properties(Forest.TraceNeedsRecord PROPERTIES WILL_FAIL TRUE)
add_test(NAME Forest.TimingNeedsRecord COMMAND Engine.Forest --benchmark 4 --gpu-timings)
set_tests_properties(Forest.TimingNeedsRecord PROPERTIES WILL_FAIL TRUE)
add_test(NAME Forest.TrailStepNeedsCapture COMMAND Engine.Forest --trail-step 120)
set_tests_properties(Forest.TrailStepNeedsCapture PROPERTIES WILL_FAIL TRUE)
add_test(NAME Forest.ExpeditionNeedsForest COMMAND Engine.Forest --voxel --expedition --benchmark 1)
set_tests_properties(Forest.ExpeditionNeedsForest PROPERTIES WILL_FAIL TRUE)
add_test(NAME Forest.OneGeometryPath COMMAND Engine.Forest --indexed --mesh --verify)
add_test(NAME Forest.OneLightingPath COMMAND Engine.Forest --probes --no-probes --verify)
set_tests_properties(Forest.OneLightingPath PROPERTIES WILL_FAIL TRUE)
add_test(NAME Forest.CaptureSdr COMMAND Engine.Forest --hdr --capture invalid.ppm)
set_tests_properties(Forest.CaptureSdr PROPERTIES WILL_FAIL TRUE)
set_tests_properties(Forest.OneGeometryPath PROPERTIES WILL_FAIL TRUE)
add_test(NAME Forest.OneCameraSource COMMAND Engine.Forest --expedition --camera-route --benchmark 4)
set_tests_properties(Forest.OneCameraSource PROPERTIES WILL_FAIL TRUE)
