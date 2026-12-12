cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/distribution.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/version.cmake")

set(name "glyphometry-${GLYPHOMETRY_VERSION}-study")
string(RANDOM LENGTH 16 nonce)
set(stage "${OUT}/study-${nonce}")
if(EXISTS "${stage}")
    message(FATAL_ERROR "Staging directory exists")
endif()
set(dir "${stage}/${name}")
file(MAKE_DIRECTORY "${dir}")
file(COPY "${CATALOG}" "${CMAKE_CURRENT_LIST_DIR}/verify.cmake"
    "${CMAKE_CURRENT_LIST_DIR}/README.md"
    "${CMAKE_CURRENT_LIST_DIR}/../../LICENSE" DESTINATION "${dir}")

function(capture filename)
    execute_process(COMMAND ${ARGN} OUTPUT_FILE "${dir}/${filename}"
        TIMEOUT 300 COMMAND_ERROR_IS_FATAL ANY)
endfunction()

function(pair label from to)
    capture("${label}.json" "${CLI}" match "${FONT}" "${from}" "${FONT}" "${to}"
        --json --proof "${dir}/${label}")
endfunction()

capture(family.json "${CLI}" find "${FONT}" U+0041 --json)
pair(reflection U+0041 U+2200)
pair(half-turn U+0041 U+2C6F)
pair(mirror U+2200 U+2C6F)
pair(arrows U+27A1 U+2B06)
capture(ink.json "${INK}" "${FONT}" U+2200 "${FONT}" U+2C6F --proof)
capture(ink.txt "${INK}" "${FONT}" U+2200 "${FONT}" U+2C6F)
execute_process(COMMAND "${INK}" "${FONT}" U+2200 "${FONT}" U+2C6F --replay "${dir}/ink.json"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" "-DVERIFY=${VERIFY}" -P "${dir}/verify.cmake"
    COMMAND_ERROR_IS_FATAL ANY)
glyphometry_archive("${stage}" "${name}" "${OUT}/${name}.zip")
