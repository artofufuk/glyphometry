cmake_minimum_required(VERSION 3.20)
set(change_dir "${OUT}/change-controls")
file(MAKE_DIRECTORY "${change_dir}")

function(change_outline name ring upm frame)
    file(WRITE "${change_dir}/${name}.json"
        "{\"schema\":1,\"units_per_em\":${upm},\"frame_id\":\"${frame}\",\"contours\":[[${ring}]]}")
endfunction()

function(change_packet name body mark family)
    set(pair "${change_dir}/${body}.json" "${change_dir}/${mark}.json")
    execute_process(COMMAND "${CERTIFY}" inputs ${pair}
        OUTPUT_FILE "${change_dir}/${name}-inputs.json" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${CERTIFY}" "${family}" ${pair}
        OUTPUT_FILE "${change_dir}/${name}-proof.json" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

function(change_check before after expected_exit field expected_value)
    execute_process(COMMAND "${VERIFY}" --clearance-change
        "${change_dir}/${before}-inputs.json" "${change_dir}/${before}-proof.json"
        "${change_dir}/${after}-inputs.json" "${change_dir}/${after}-proof.json"
        RESULT_VARIABLE exit_code OUTPUT_VARIABLE result)
    string(JSON actual GET "${result}" ${field})
    if(NOT exit_code STREQUAL expected_exit OR NOT actual STREQUAL expected_value)
        message(FATAL_ERROR "${before} to ${after}: exit ${exit_code}, ${result}")
    endif()
    set(change_result "${result}" PARENT_SCOPE)
endfunction()

set(frame glyph-origin-x-right-y-up)
set(box [=[[[1,0],[3,0]],[[3,0],[3,1]],[[3,1],[1,1]],[[1,1],[1,0]]]=])
set(wide [=[[[0,0],[4,0]],[[4,0],[4,1]],[[4,1],[0,1]],[[0,1],[0,0]]]=])
set(arch [=[[[0,0],[8,0]],[[8,0],[8,8]],[[8,8],[3,5],[0,0]]]=])
set(mark [=[[[1,10],[3,10]],[[3,10],[3,11]],[[3,11],[1,11]],[[1,11],[1,10]]]=])
change_outline(box "${box}" 1000 "${frame}")
change_outline(wide "${wide}" 1000 "${frame}")
change_outline(arch "${arch}" 1000 "${frame}")
change_outline(mark "${mark}" 1000 "${frame}")
change_packet(flat box mark vertical-location)
change_packet(wider wide mark vertical-location)
change_check(flat wider 0 direction unchanged)
string(JSON basis GET "${change_result}" basis)
string(JSON lo GET "${change_result}" delta 0)
string(JSON hi GET "${change_result}" delta 1)
if(NOT basis STREQUAL "intervals" OR NOT lo STREQUAL "0" OR NOT hi STREQUAL "0")
    message(FATAL_ERROR "distinct polygons with the same exact gap: ${change_result}")
endif()

# Shift the flat mark by a billionth of a unit above a curved body. The two
# independently verified enclosures overlap at the default refinement budget.
string(REPLACE ",10]" ",\"10.000000001\"]" near "${mark}")
string(REPLACE ",11]" ",\"11.000000001\"]" near "${near}")
change_outline(near "${near}" 1000 "${frame}")
change_packet(curved arch mark vertical-location)
change_packet(almost arch near vertical-location)
change_check(curved almost 0 direction indeterminate)
string(JSON lo GET "${change_result}" delta 0)
string(JSON hi GET "${change_result}" delta 1)
if(NOT lo MATCHES "^-" OR NOT hi MATCHES "^[1-9]")
    message(FATAL_ERROR "overlapping measurements must allow both signs: ${change_result}")
endif()

change_outline(other_units "${box}" 2000 "${frame}")
change_outline(other_frame "${box}" 1000 other-frame)
change_packet(units other_units other_units vertical-location)
change_packet(frame other_frame other_frame vertical-location)
change_packet(scalar box mark vertical)
change_check(flat units 1 reason "different comparison units per em")
change_check(flat frame 1 reason "different comparison frames")
change_check(flat scalar 1 reason "expected clearance-location-v1")
