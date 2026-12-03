cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT_DIR}")

function(compare_fonts label left right)
  set(options "")
  if(label STREQUAL "holdout")
    list(APPEND options --html "${OUTPUT_DIR}/fira.html")
  endif()
  execute_process(COMMAND "${CLI}" scan "${FIXTURES}/${left}" "${FIXTURES}/${right}"
      --ci -o "${OUTPUT_DIR}/${label}.json" ${options}
    RESULT_VARIABLE code)
  if(NOT "${code}" STREQUAL "1")
    message(FATAL_ERROR "${label}: expected a confirmed change, exit code was ${code}")
  endif()
endfunction()

compare_fonts(holdout fira/baseline.ttf fira/candidate.ttf)
compare_fonts(historical historical/DejaVuSans-2.35.ttf historical/DejaVuSans-2.36.ttf)
compare_fonts(bangers bangers/Bangers-2.000.ttf bangers/Bangers-2.100.ttf)

execute_process(COMMAND "${AUDIT}" "${FIXTURES}" "${OUTPUT_DIR}"
  RESULT_VARIABLE code OUTPUT_VARIABLE summary)
if(NOT "${code}" STREQUAL "0")
  message(FATAL_ERROR "Independent witness verification failed: ${code}")
endif()
file(WRITE "${OUTPUT_DIR}/audit.txt" "${summary}")
message(STATUS "${summary}")
