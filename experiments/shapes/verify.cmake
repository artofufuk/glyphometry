cmake_minimum_required(VERSION 3.20)
set(dir "${CMAKE_CURRENT_LIST_DIR}")
if(NOT DEFINED VERIFY)
    find_program(VERIFY glyphometry-verify REQUIRED)
endif()

foreach(label reflection half-turn mirror arrows)
    execute_process(COMMAND "${VERIFY}" "${dir}/${label}/inputs.json" "${dir}/${label}/proof.json"
        COMMAND_ERROR_IS_FATAL ANY)
endforeach()
message(STATUS "Verified all four outline certificates")

if(DEFINED FONT)
    get_filename_component(bin "${VERIFY}" DIRECTORY)
    find_program(cli glyphometry HINTS "${bin}" REQUIRED)
    find_program(ink glyphometry-ink HINTS "${bin}" REQUIRED)
    execute_process(COMMAND "${ink}" "${FONT}" U+2200 "${FONT}" U+2C6F --replay "${dir}/ink.json"
        COMMAND_ERROR_IS_FATAL ANY)

    function(compare label)
        execute_process(COMMAND "${cli}" ${ARGN} --json
            OUTPUT_VARIABLE actual TIMEOUT 300 COMMAND_ERROR_IS_FATAL ANY)
        file(READ "${dir}/${label}.json" expected)
        string(JSON equal EQUAL "${actual}" "${expected}")
        if(NOT equal)
            message(FATAL_ERROR "Different result for ${label}")
        endif()
        message(STATUS "${label} agrees with the supplied font")
    endfunction()

    compare(reflection match "${FONT}" U+0041 "${FONT}" U+2200)
    compare(half-turn match "${FONT}" U+0041 "${FONT}" U+2C6F)
    compare(mirror match "${FONT}" U+2200 "${FONT}" U+2C6F)
    compare(arrows match "${FONT}" U+27A1 "${FONT}" U+2B06)
    compare(family find "${FONT}" U+0041)
    compare(shape-catalog shapes "${FONT}")
endif()
