cmake_minimum_required(VERSION 3.20)
get_filename_component(source "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT DEFINED WORK OR NOT IS_ABSOLUTE "${WORK}" OR EXISTS "${WORK}")
    message(FATAL_ERROR "Set WORK to a new absolute directory for this comparison")
endif()
if(NOT DEFINED JOBS)
    set(JOBS 4)
endif()
set(archive "${source}/experiments/frozen-0.5/glyphometry-0.5.0-baseline.zip")
file(SHA256 "${archive}" hash)
if(NOT hash STREQUAL "9e4cd6d5fcb18263e71d45c1b1d696049a983829a07898a7fa01299c6cc2516e")
    message(FATAL_ERROR "Frozen native replay archive hash mismatch")
endif()
file(MAKE_DIRECTORY "${WORK}/original")
file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${WORK}/original")
set(frozen "${WORK}/original/glyphometry-0.5.0")
function(run)
    execute_process(COMMAND "${CMAKE_COMMAND}" ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()
# The benchmark needs two separately compiled single-configuration installations.
run(-S "${frozen}" -B "${WORK}/old" -G Ninja -DCMAKE_BUILD_TYPE=Release)
run(--build "${WORK}/old" --parallel "${JOBS}" --target glyphometry glyphometry_verify)
run(-S "${source}" -B "${WORK}/new" -G Ninja -DCMAKE_BUILD_TYPE=Release)
run(--build "${WORK}/new" --parallel "${JOBS}" --target glyphometry_cli glyphometry-natural-corpus glyphometry-natural-pair)
run(-S "${CMAKE_CURRENT_LIST_DIR}" -B "${WORK}/controls" -G Ninja -DCMAKE_BUILD_TYPE=Release
    "-DFROZEN_SOURCE=${frozen}" "-DFROZEN_BUILD=${WORK}/old")
run(--build "${WORK}/controls" --parallel "${JOBS}")
run("-DSOURCE=${source}" "-DFROZEN_SOURCE=${frozen}"
    "-DFROZEN=${WORK}/controls/natural-frozen" "-DDIAGNOSE=${WORK}/controls/natural-diagnose"
    "-DGRID=${WORK}/controls/natural-grid-control" "-DRUNNER=${WORK}/new/glyphometry-natural-corpus"
    "-DPAIR=${WORK}/new/glyphometry-natural-pair" "-DCLI=${WORK}/new/glyphometry"
    "-DVERIFY=${WORK}/old/glyphometry-verify" "-DWORK=${WORK}/runs" "-DDEST=${WORK}/results"
    -P "${CMAKE_CURRENT_LIST_DIR}/run.cmake")
message(STATUS "Paired reports and standalone proof packets: ${WORK}/results")
