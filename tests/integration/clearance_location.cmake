cmake_minimum_required(VERSION 3.20)
file(REMOVE_RECURSE "${OUT}")
execute_process(COMMAND "${DEMO}" "${FIXTURES}" "${OUT}" COMMAND_ERROR_IS_FATAL ANY)

function(compare_packets before after expected)
    set(left "${OUT}/${before}")
    set(right "${OUT}/${after}")
    execute_process(COMMAND "${VERIFY}" --clearance-change
        "${left}-inputs.json" "${left}-proof.json" "${right}-inputs.json" "${right}-proof.json"
        OUTPUT_VARIABLE result COMMAND_ERROR_IS_FATAL ANY)
    string(JSON direction GET "${result}" direction)
    if(NOT direction STREQUAL expected)
        message(FATAL_ERROR "${before} -> ${after}: expected ${expected}, got ${result}")
    endif()
    if(expected STREQUAL "unchanged")
        foreach(endpoint 0 1)
            string(JSON bound GET "${result}" delta ${endpoint})
            if(NOT bound STREQUAL "0")
                message(FATAL_ERROR "expected zero delta")
            endif()
        endforeach()
    endif()
endfunction()

foreach(edit left_x_plus_64 left_y_plus_16 unchanged)
    compare_packets(baseline-right_dot "${edit}-right_dot" unchanged)
endforeach()
compare_packets(baseline-left_dot unchanged-left_dot unchanged)
compare_packets(baseline-left_dot left_x_plus_64-left_dot decreased)
compare_packets(baseline-left_dot left_y_plus_16-left_dot increased)
compare_packets(left_y_plus_16-left_dot baseline-left_dot decreased)

# Two rectangular selections with a shared flat floor exercise the generic CLI.
set(body "${FIXTURES}/measure/body.json")
execute_process(COMMAND "${CERTIFY}" inputs "${body}" "${body}"
    OUTPUT_FILE "${OUT}/generic-inputs.json" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CERTIFY}" vertical-location "${body}" "${body}"
    OUTPUT_FILE "${OUT}/generic-proof.json" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${VERIFY}" "${OUT}/generic-inputs.json" "${OUT}/generic-proof.json"
    COMMAND_ERROR_IS_FATAL ANY)

# The exact rectangular minimum occupies [0,8]. Its width cannot be refined.
foreach(target 1/100 8)
    execute_process(COMMAND "${CERTIFY}" vertical-location "${body}" "${body}" --x-tolerance "${target}"
        ERROR_VARIABLE metadata OUTPUT_FILE "${OUT}/target-proof.json" COMMAND_ERROR_IS_FATAL ANY)
    string(JSON request GET "${metadata}" requested_x_tolerance)
    string(JSON met GET "${metadata}" x_tolerance_met)
    if(NOT request STREQUAL target OR (target STREQUAL "8" AND NOT met) OR (target STREQUAL "1/100" AND met))
        message(FATAL_ERROR "Incorrect target report: ${metadata}")
    endif()
    execute_process(COMMAND "${VERIFY}" "${OUT}/generic-inputs.json" "${OUT}/target-proof.json"
        COMMAND_ERROR_IS_FATAL ANY)
endforeach()

set(font "${FIXTURES}/components/before.ttf")
execute_process(COMMAND "${CERTIFY}" inputs "${font}" "${font}" --gid 2 2
    OUTPUT_FILE "${OUT}/gid-inputs.json" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CERTIFY}" vertical-location "${font}" "${font}" --x-tolerance 0 --gid 2 2
    OUTPUT_FILE "${OUT}/gid-proof.json" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${VERIFY}" "${OUT}/gid-inputs.json" "${OUT}/gid-proof.json" COMMAND_ERROR_IS_FATAL ANY)

function(reject_target op)
    execute_process(COMMAND "${CERTIFY}" "${op}" "${body}" "${body}" --x-tolerance ${ARGN}
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status STREQUAL "2" OR out OR NOT err)
        message(FATAL_ERROR "Expected input error for ${op} --x-tolerance ${ARGN}")
    endif()
endfunction()
reject_target(vertical-location)
reject_target(vertical-location -1)
reject_target(vertical-location 1/0)
reject_target(vertical-location xyz)
reject_target(vertical-location 0 --x-tolerance 1)
reject_target(vertical 1)

include("${CMAKE_CURRENT_LIST_DIR}/clearance_change.cmake")
