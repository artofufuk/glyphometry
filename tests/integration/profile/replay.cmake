file(MAKE_DIRECTORY "${OUT}")
set(args "${ROOT}/fixtures/atkinson/AtkinsonHyperlegible-Regular.ttf"
    "${ROOT}/profiles/tr-morphology-1.json" "${ROOT}/profiles/atkinson-regular.json")
foreach(format json csv)
    execute_process(COMMAND "${PROFILE}" ${args} "${format}"
      OUTPUT_FILE "${OUT}/atkinson.${format}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()
execute_process(COMMAND "${PROFILE}" ${args} json OUTPUT_FILE "${OUT}/repeat.json" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT}/atkinson.json" "${OUT}/repeat.json" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CHECK}" "${OUT}/atkinson.json" "${OUT}/atkinson.csv" COMMAND_ERROR_IS_FATAL ANY)
