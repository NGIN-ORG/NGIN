cmake_minimum_required(VERSION 3.25)
string(RANDOM LENGTH 12 suffix)
set(scratch "${CMAKE_CURRENT_BINARY_DIR}/diagnostics-${API}-${suffix}")
file(MAKE_DIRECTORY "${scratch}")

function(expect status pattern)
    execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${scratch}"
        OUTPUT_VARIABLE output ERROR_VARIABLE output RESULT_VARIABLE result)
    if(NOT result STREQUAL "${status}" OR NOT output MATCHES "${pattern}" OR
       output MATCHES "Vulkan validation error|D3D12 ERROR")
        message(FATAL_ERROR "${ARGN} returned ${result}\n${output}\nCaptured files in ${scratch}")
    endif()
endfunction()

# Check a real scene ID beyond 32 bits. It must survive Morton sorting,
# indirect draw compaction and both indexed and mesh paths.
file(READ "${CMAKE_CURRENT_LIST_DIR}/../content/briar.scene.json" scene)
string(JSON count LENGTH "${scene}" objects)
math(EXPR last "${count} - 1")
foreach(i RANGE ${last})
    string(JSON mesh GET "${scene}" objects ${i} mesh)
    if(mesh EQUAL 3900)
        string(JSON scene SET "${scene}" objects ${i} id "4294967386")
    endif()
endforeach()
file(WRITE "${scratch}/test.scene.json" "${scene}")

# Odd extents exercise independent SDR, half and full float row pitches.
set(args "--${API}" --width 321 --height 241 --shadow-size 768 --scene test.scene.json)
if(VALIDATION)
    list(APPEND args --validation)
endif()
if(SOFTWARE)
    list(APPEND args --allow-software)
endif()
if(API STREQUAL "d3d12")
    list(APPEND args --mesh --hiz)
endif()
expect(0 "Captured vista" "${PLAYER}" ${args} --diagnostics reference)
foreach(shot IN ITEMS bark stand)
    file(READ "${scratch}/reference/${shot}/objects.u64le" ids HEX)
    if(NOT ids MATCHES "5a00000001000000")
        message(FATAL_ERROR "${shot} did not preserve the woodland object ID")
    endif()
endforeach()
expect(0 "Captured vista" "${PLAYER}" ${args} --diagnostics repeat)
expect(1 "directory must be empty" "${PLAYER}" ${args} --diagnostics reference)
expect(2 "independent repeat" "${COMPARE}" calibrate limits.txt reference reference)
expect(2 "outside capture directories" "${COMPARE}" calibrate reference/limits.txt reference repeat)
expect(0 "measured noise" "${COMPARE}" calibrate limits.txt reference repeat)
expect(2 "new, writable profile" "${COMPARE}" calibrate limits.txt reference repeat)
expect(0 "PASS vista clip" "${COMPARE}" check limits.txt reference repeat)

# Compare a separate run against the measured profile. Rechecking just
# the calibration input would accept a renderer that changes on every draw.
expect(0 "Captured vista" "${PLAYER}" ${args} --diagnostics holdout)
expect(0 "PASS vista clip" "${COMPARE}" check limits.txt reference holdout)

# Exercise all five poster layers and a non-poster frame. Every file here
# belongs to this test invocation, never to a maintained reference set.
foreach(file IN ITEMS frame-012.ppm linear.pfm depth.pfm objects.u64le motion.pfm frame-005.ppm)
    file(COPY_FILE "${scratch}/reference/bark/${file}" "${scratch}/repeat/canopy/${file}")
endforeach()
expect(1 "FAIL canopy display.*FAIL canopy linear.*FAIL canopy depth.*FAIL canopy objects.*FAIL canopy motion.*FAIL canopy clip"
       "${COMPARE}" check limits.txt reference repeat)
file(APPEND "${scratch}/repeat/vista/depth.pfm" "extra")
expect(2 "Invalid diagnostic plane size" "${COMPARE}" check limits.txt reference repeat)
file(COPY_FILE "${scratch}/reference/bark/frame-012.ppm" "${scratch}/reference/stand/frame-012.ppm")
expect(2 "Reference changed" "${COMPARE}" check limits.txt reference reference)
file(REMOVE_RECURSE "${scratch}")
