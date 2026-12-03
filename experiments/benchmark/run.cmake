cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${DEST}")
function(pair label a b)
  execute_process(COMMAND "${BENCH}" "${SOURCE}/fixtures/${a}" "${SOURCE}/fixtures/${b}"
      "${SOURCE}/evidence/p0/${label}.json" "${REPORTS}/${label}.json"
      OUTPUT_FILE "${DEST}/${label}.json" RESULT_VARIABLE result)
  if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Paired benchmark ${label} returned ${result}. Inspect its rows.")
  endif()
endfunction()
pair(holdout fira/baseline.ttf fira/candidate.ttf)
pair(bangers bangers/Bangers-2.000.ttf bangers/Bangers-2.100.ttf)
pair(historical historical/DejaVuSans-2.35.ttf historical/DejaVuSans-2.36.ttf)
set(control "atkinson/AtkinsonHyperlegible-Regular.ttf")
execute_process(COMMAND "${CLI}" scan "${SOURCE}/fixtures/${control}" "${SOURCE}/fixtures/${control}"
     --ci -o "${REPORTS}/atkinson-self.json" COMMAND_ERROR_IS_FATAL ANY)
pair(atkinson-self "${control}" "${control}")
