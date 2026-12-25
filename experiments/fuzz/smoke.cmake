# Run after building the fuzz targets and fuzz_verifier_seed.
if(NOT DEFINED BIN OR NOT DEFINED OUT)
    message(FATAL_ERROR "Set BIN to the executable directory and OUT to a fresh scratch directory")
endif()
if(EXISTS "${OUT}")
    message(FATAL_ERROR "OUT must be a fresh directory to reproduce the pinned seed set")
endif()
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
file(MAKE_DIRECTORY "${OUT}/parser" "${OUT}/role" "${OUT}/shaper" "${OUT}/studio")
file(COPY "${root}/experiments/reader/fixtures/coordinate-cases.ttf" "${root}/experiments/reader/fixtures/cubic-cases.otf" "${root}/fixtures/fira/baseline.ttf" DESTINATION "${OUT}/parser")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/seed-role/" DESTINATION "${OUT}/role")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/seed-studio/" DESTINATION "${OUT}/studio")
file(COPY "${root}/fixtures/atkinson/AtkinsonHyperlegible-Regular.ttf"
    "${root}/fixtures/atkinson/AtkinsonHyperlegible-Regular.woff2" DESTINATION "${OUT}/shaper")
file(COPY "${root}/fixtures/components/odiaeresis.json" DESTINATION "${OUT}/role")
execute_process(COMMAND "${BIN}/fuzz_verifier_seed" "${OUT}/verifier" "${root}/evidence" COMMAND_ERROR_IS_FATAL ANY)
foreach(kind IN ITEMS parser role verifier shaper studio)
    set(max_len 16384)
    if(kind STREQUAL "parser" OR kind STREQUAL "shaper")
        set(max_len 65536)
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1"
        "ASAN_OPTIONS=abort_on_error=1" "${BIN}/fuzz_${kind}" "${OUT}/${kind}"
        -seed=20261203 -runs=2000 -print_funcs=0 "-max_len=${max_len}" -timeout=10 -rss_limit_mb=1024
        "-artifact_prefix=${OUT}/" OUTPUT_FILE "${OUT}/${kind}.out" ERROR_FILE "${OUT}/${kind}.log"
        RESULT_VARIABLE rv)
    if(NOT rv EQUAL 0)
        message(FATAL_ERROR "fuzz_${kind} returned ${rv}; read ${OUT}/${kind}.log")
    endif()
    message(STATUS "fuzz_${kind} completed; log: ${OUT}/${kind}.log")
endforeach()
