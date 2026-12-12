cmake_minimum_required(VERSION 3.20)
# Explicit, opt-in experiment. Build the three FreeType probes and CLI first.
if(NOT IS_DIRECTORY "${BIN}" OR NOT DEFINED WORK)
    message(FATAL_ERROR "Supply BIN (build directory) and WORK (font and report directory)")
endif()
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
file(MAKE_DIRECTORY "${WORK}")
foreach(tool glyphometry glyphometry-variable-coordinates glyphometry-variable-advances glyphometry-variable-differential)
    if(NOT EXISTS "${BIN}/${tool}")
        message(FATAL_ERROR "Missing ${BIN}/${tool}")
    endif()
endforeach()

function(fetch name revision path digest)
    set(file "${WORK}/${name}.ttf")
    if(NOT EXISTS "${file}")
        file(DOWNLOAD "https://raw.githubusercontent.com/google/fonts/${revision}/ofl/${path}.ttf"
            "${file}" EXPECTED_HASH "SHA256=${digest}" TLS_VERIFY ON TIMEOUT 120)
    endif()
    file(SHA256 "${file}" actual)
    if(NOT actual STREQUAL digest)
        message(FATAL_ERROR "Wrong revision of ${name} in ${WORK}")
    endif()
    set(${name} "${file}" PARENT_SCOPE)
endfunction()

set(rev 97b86ff6f36da243cc5de16185f9e82eebec2970)
fetch(roboto 6183fc0d26361f6ddfd6f6b7a736e1467c6d8a43 "roboto/Roboto%5Bwdth%2Cwght%5D"
    d7598e12c5dbef095ff8272cfc55da0250bd07fbdecbac8a530b9b277872a134)
fetch(archivo 6c70c829f09ea345d3590406693220ea35c6553f "archivo/Archivo%5Bwdth%2Cwght%5D"
    0e094a7d3c7c4c25cf1310c4b30014f1dae9332220b1c2c88f4fa996f0b05053)
fetch(recursive ${rev} "recursive/Recursive%5BCASL%2CCRSV%2CMONO%2Cslnt%2Cwght%5D"
    653221ca467f4732fe6856ac493f6c409e9f56a7674abe36b2364acc89796f7c)
fetch(robotoflex ${rev} "robotoflex/RobotoFlex%5BGRAD%2Copsz%2Cslnt%2Cwdth%2Cwght%5D"
    9b523f7d82593df0107173849ebb8c817471a1df4b4fb2c3cbf40cfd810c8281)
fetch(sourcesans3 ${rev} "sourcesans3/SourceSans3%5Bwght%5D"
    042fe2cc0b933e328410d7acbd0aa6a1873dca5aef81875f4bc214b08825c7b9)
set(raleway "${root}/fixtures/raleway/source/Raleway.ttf")
set(fonts "${roboto}" "${archivo}" "${recursive}" "${robotoflex}" "${sourcesans3}" "${raleway}")
foreach(test coordinates advances)
    execute_process(COMMAND "${BIN}/glyphometry-variable-${test}" ${fonts}
        OUTPUT_FILE "${WORK}/${test}.txt" COMMAND_ERROR_IS_FATAL ANY)
endforeach()

function(inventory name glyphs above)
    execute_process(COMMAND "${BIN}/glyphometry-variable-differential" "${${name}}" --all
        OUTPUT_FILE "${WORK}/${name}.txt" COMMAND_ERROR_IS_FATAL ANY)
    set(report "${WORK}/${name}.jsonl")
    execute_process(COMMAND "${BIN}/glyphometry" deviation "${${name}}" --all --threshold 1 --json ${ARGN}
        OUTPUT_FILE "${report}" COMMAND_ERROR_IS_FATAL ANY)
    file(STRINGS "${report}" lines)
    list(LENGTH lines count)
    math(EXPR expected "${glyphs} + 1")
    if(NOT count EQUAL expected)
        message(FATAL_ERROR "${name} has an incomplete inventory")
    endif()
    list(GET lines -1 summary)
    string(JSON total GET "${summary}" glyphs)
    string(JSON failures GET "${summary}" above)
    if(NOT total EQUAL glyphs OR NOT failures EQUAL above)
        message(FATAL_ERROR "Unexpected ${name} result: ${summary}")
    endif()
    message(STATUS "${name} ${failures} of ${total} above one unit")
endfunction()

inventory(roboto 1326 1288 --axis wght=400:900 --axis wdth=75:100)
inventory(archivo 834 0 --axis wght=600:900 --axis wdth=62:100)
inventory(recursive 1304 1287 --axis wght=300:1000)
inventory(robotoflex 948 415 --axis wght=400:1000 --axis opsz=14:144)
inventory(sourcesans3 2478 457 --axis wght=200:900)
inventory(raleway 1071 985 --axis wght=100:900)
execute_process(COMMAND "${BIN}/glyphometry-variable-differential" "${archivo}" 645 --join 0 16
    --at wght=0.5 --at wdth=-1 COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${BIN}/glyphometry-variable-differential" "${recursive}" 7 540
    --at wght=0.605712890625 --exact COMMAND_ERROR_IS_FATAL ANY)
