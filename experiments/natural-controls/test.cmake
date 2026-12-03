file(MAKE_DIRECTORY "${SCRATCH}")
execute_process(COMMAND "${MAKER}" "${FONT}" "${SCRATCH}/fixture.ttf" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${PRODUCER}" "${FONT}" "${SCRATCH}/fixture.ttf" "${SCRATCH}/report.json" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${AUDITOR}" "${EXPECTED}" "${FONT}" "${SCRATCH}/fixture.ttf" "${SCRATCH}/report.json" COMMAND_ERROR_IS_FATAL ANY)
