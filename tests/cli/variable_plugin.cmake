# Exercise the guard before any module is loaded, then a real preview.
function(run_join module expected)
    execute_process(COMMAND "${HOST}" "${module}" --variable ${ARGN}
        OUTPUT_VARIABLE report ERROR_VARIABLE error RESULT_VARIABLE status)
    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "Variable preview failed (${status}) ${error}")
    endif()
    foreach(marker IN LISTS expected)
        string(FIND "${report}" "${marker}" pos)
        if(pos EQUAL -1)
            message(FATAL_ERROR "Missing ${marker} in ${report}")
        endif()
    endforeach()
endfunction()

# Invalid module paths deliberately ensure rejection does not invoke a plugin.
run_join("never-load" "vertices=3;keep node wght=" "${FONT}" 555 0 1)
run_join("never-load" "vertices=9;keep node wght=[800, 800] wdth=[112.5, 112.5]" "${STEM}" 1 0 2 400 1000 100 125)
foreach(weight 100 900)
    run_join("${MODULE}" "vertices=1;common cut=[0.5, 0.5];Remove subdivision;revision=1"
             "${FONT}" 555 0 1 ${weight} ${weight})
endforeach()
run_join("${MODULE}" "vertices=6;master 0 anchors 5 -> 4;revision=1" "${STEM}" 1 0 2 100 1000 75 100)

execute_process(COMMAND "${HOST}" "${MODULE}" --variable "${FONT}" 555 0 1 900 100
    RESULT_VARIABLE failed OUTPUT_VARIABLE output)
if(failed STREQUAL "0" OR output MATCHES "common cut|keep node")
    message(FATAL_ERROR "Reversed bounds produced a decision")
endif()
