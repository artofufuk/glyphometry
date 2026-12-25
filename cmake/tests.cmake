set(fixtures "${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
set(integration "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration")

function(glyphometry_cpp_test name target source)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE ${ARGN})
    add_test(NAME ${name} COMMAND ${target})
endfunction()

add_executable(font_test tests/unit/font_test.cpp)
target_include_directories(font_test PRIVATE src/font)
target_link_libraries(font_test PRIVATE glyphometry)
add_test(NAME font COMMAND font_test
    "${fixtures}/historical/DejaVuSans-2.35.ttf" "${fixtures}/historical/DejaVuSans-2.36.ttf")
glyphometry_cpp_test(geometry geometry_test tests/unit/geometry_test.cpp glyphometry)
glyphometry_cpp_test(cff cff_test tests/unit/cff_test.cpp glyphometry)
target_include_directories(cff_test PRIVATE src/font)
glyphometry_cpp_test(representation representation_test tests/unit/representation_test.cpp glyphometry)
glyphometry_cpp_test(filled-measures measure_test tests/unit/measure_test.cpp glyphometry)
target_include_directories(measure_test PRIVATE tests/fixtures)
add_executable(winding_moments_test tests/unit/winding_moments_test.cpp)
target_link_libraries(winding_moments_test PRIVATE glyphometry)
target_include_directories(winding_moments_test PRIVATE tests/fixtures)
add_executable(glyph_math_test tests/unit/glyph_math_test.cpp)
target_link_libraries(glyph_math_test PRIVATE glyphometry)
target_include_directories(glyph_math_test PRIVATE tests/fixtures src/geometry)
add_test(NAME glyph_math COMMAND glyph_math_test "${fixtures}/historical/DejaVuSans-2.35.ttf")
add_executable(integrity_test tests/unit/integrity_test.cpp)
target_link_libraries(integrity_test PRIVATE glyphometry)
add_test(NAME integrity COMMAND integrity_test "${fixtures}/historical/DejaVuSans-2.35.ttf")
glyphometry_cpp_test(variation_axes axes_test tests/unit/axes_test.cpp glyphometry)
target_include_directories(axes_test PRIVATE src/font)
glyphometry_cpp_test(variation_tuples gvar_test tests/unit/gvar_test.cpp glyphometry)
target_include_directories(gvar_test PRIVATE src/font)
glyphometry_cpp_test(variable_font variable_test tests/unit/variable_test.cpp glyphometry)
glyphometry_cpp_test(sampled_outlines sample_test tests/unit/sample_test.cpp glyphometry)
add_executable(support_test tests/unit/support_test.cpp)
target_link_libraries(support_test PRIVATE glyphometry)
add_test(NAME directional_support COMMAND support_test "${fixtures}/historical/DejaVuSans-2.35.ttf")

add_executable(make_variable_font tests/fixtures/make_variable_font.cpp)
target_compile_features(make_variable_font PRIVATE cxx_std_20)
set(variable_fixture "${CMAKE_CURRENT_BINARY_DIR}/variable-stem.ttf")
add_test(NAME variable_fixture COMMAND make_variable_font "${variable_fixture}")
set_tests_properties(variable_fixture PROPERTIES FIXTURES_SETUP variable_font_data)
glyphometry_cpp_test(packed_glyph packed_glyph_test tests/unit/packed_glyph_test.cpp glyphometry)
target_include_directories(packed_glyph_test PRIVATE src/font)
glyphometry_cpp_test(placement placement_test tests/unit/placement_test.cpp glyphometry)
glyphometry_cpp_test(quadratic_plan quadratic_plan_test tests/unit/quadratic_plan_test.cpp glyphometry)
glyphometry_cpp_test(truetype_plan truetype_plan_test tests/unit/truetype_plan_test.cpp glyphometry)
glyphometry_cpp_test(truetype_oracle truetype_oracle_test tests/unit/truetype_oracle_test.cpp glyphometry)
add_executable(atlas_test tests/unit/atlas_test.cpp)
target_link_libraries(atlas_test PRIVATE glyphometry)
target_include_directories(atlas_test PRIVATE tests/fixtures)
add_test(NAME atlas COMMAND atlas_test "${fixtures}/raleway/source/Raleway.ttf")
if(TARGET glyphometry_cli)
    add_test(NAME atlas_cli COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_cli>"
        "-DFONT=${fixtures}/raleway/source/Raleway.ttf" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/atlas.cmake")
endif()
add_executable(fixed_font_test tests/unit/fixed_font_test.cpp)
target_link_libraries(fixed_font_test PRIVATE glyphometry)
add_test(NAME fixed_font COMMAND fixed_font_test "${variable_fixture}")
set_tests_properties(fixed_font PROPERTIES FIXTURES_REQUIRED variable_font_data)
add_subdirectory(examples/native-plugins)
set(raleway_font "${fixtures}/raleway/source/Raleway.ttf")
add_executable(variation_join_test tests/unit/variation_join_test.cpp)
target_link_libraries(variation_join_test PRIVATE glyphometry)
add_test(NAME variation_join COMMAND variation_join_test "${raleway_font}")
glyphometry_cpp_test(variation_join_box variation_join_box_test tests/unit/variation_join_box_test.cpp glyphometry)
add_executable(variation_join_c_test tests/unit/variation_join_c_test.c)
target_link_libraries(variation_join_c_test PRIVATE glyphometry)
set_target_properties(variation_join_c_test PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF LINKER_LANGUAGE CXX)
add_test(NAME variation_join_c COMMAND variation_join_c_test "${raleway_font}")
if(TARGET glyphometry_c)
    add_executable(shared_variation_join_test tests/unit/variation_join_c_test.c)
    target_link_libraries(shared_variation_join_test PRIVATE glyphometry::c_api)
    if(UNIX)
        target_link_libraries(shared_variation_join_test PRIVATE m)
    endif()
    set_target_properties(shared_variation_join_test PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF)
    add_test(NAME shared_variation_join COMMAND shared_variation_join_test "${raleway_font}")
endif()
add_test(NAME plugin_variable_join COMMAND "${CMAKE_COMMAND}"
    "-DHOST=$<TARGET_FILE:glyphometry-host>" "-DMODULE=$<TARGET_FILE:gm_remove_node>"
    "-DFONT=${raleway_font}" "-DSTEM=${variable_fixture}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/variable_plugin.cmake")
set_tests_properties(plugin_variable_join PROPERTIES FIXTURES_REQUIRED variable_font_data)
find_package(Threads REQUIRED)
glyphometry_cpp_test(editor_concurrency editor_concurrency_test tests/unit/editor_concurrency_test.cpp glyphometry Threads::Threads)
set_tests_properties(editor_concurrency PROPERTIES TIMEOUT 30)
glyphometry_cpp_test(unsubdivide unsubdivide_test tests/unit/unsubdivide_test.cpp glyphometry)
foreach(part IN ITEMS anchors editor grid typeface)
    add_executable(${part}_test tests/unit/${part}_test.c)
    target_link_libraries(${part}_test PRIVATE glyphometry)
    set_target_properties(${part}_test PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF LINKER_LANGUAGE CXX)
    add_test(NAME ${part} COMMAND ${part}_test)
    if(TARGET glyphometry_c)
        add_executable(shared_${part}_test tests/unit/${part}_test.c)
        target_link_libraries(shared_${part}_test PRIVATE glyphometry::c_api)
        set_target_properties(shared_${part}_test PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF)
        add_test(NAME shared_${part} COMMAND shared_${part}_test)
    endif()
endforeach()

add_executable(c_api_test tests/unit/c_api_test.c)
target_link_libraries(c_api_test PRIVATE glyphometry)
set_target_properties(c_api_test PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF LINKER_LANGUAGE CXX)
if(TARGET glyphometry_c)
    add_executable(shared_api_test tests/unit/c_api_test.c)
    target_link_libraries(shared_api_test PRIVATE glyphometry::c_api)
    set_target_properties(shared_api_test PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF)
    add_test(NAME shared_c_api COMMAND shared_api_test "${fixtures}/historical/DejaVuSans-2.35.ttf" "${variable_fixture}")
    set_tests_properties(shared_c_api PROPERTIES FIXTURES_REQUIRED variable_font_data)
endif()
add_test(NAME c_api COMMAND c_api_test "${fixtures}/historical/DejaVuSans-2.35.ttf" "${variable_fixture}")
set_tests_properties(c_api PROPERTIES FIXTURES_REQUIRED variable_font_data)
add_test(NAME winding_moments COMMAND winding_moments_test "${fixtures}/historical/DejaVuSans-2.35.ttf")
add_executable(natural_moments_test tests/integration/natural_moments_test.cpp)
target_link_libraries(natural_moments_test PRIVATE glyphometry)
add_test(NAME natural_moments COMMAND natural_moments_test "${fixtures}/historical/DejaVuSans-2.35.ttf")
add_executable(natural_location_test tests/integration/natural_location_test.cpp)
target_link_libraries(natural_location_test PRIVATE glyphometry)
add_test(NAME natural_location_reference COMMAND natural_location_test "${fixtures}/historical/DejaVuSans-2.35.ttf")
glyphometry_cpp_test(optimal_contour_motion motion_test tests/unit/motion_test.cpp glyphometry)

add_executable(component_test tests/unit/component_test.cpp)
target_link_libraries(component_test PRIVATE glyphometry)
add_test(NAME components COMMAND component_test "${fixtures}/components")
add_executable(reader_coordinates experiments/reader/coordinates_test.cpp)
target_link_libraries(reader_coordinates PRIVATE glyphometry)
add_test(NAME reader_coordinates COMMAND reader_coordinates "${CMAKE_CURRENT_SOURCE_DIR}/experiments/reader/fixtures")

if(TARGET glyphometry_verifier)
    add_executable(paired_clearance_test tests/verifier/paired_clearance_test.cpp)
    target_link_libraries(paired_clearance_test PRIVATE glyphometry glyphometry::verifier)
    add_test(NAME paired_clearance COMMAND paired_clearance_test "${fixtures}/historical/DejaVuSans-2.35.ttf")
    glyphometry_cpp_test(paired_algebra paired_algebra_test tests/verifier/paired_algebra_test.cpp glyphometry::verifier)
    target_compile_definitions(representation_test PRIVATE GLYPHOMETRY_TEST_VERIFY)
    target_link_libraries(representation_test PRIVATE glyphometry::verifier)
    glyphometry_cpp_test(independent_verifier verifier_test tests/verifier/verification_test.cpp glyphometry::verifier)
    glyphometry_cpp_test(chord_envelope_replay curve_gap_replay_test tests/verifier/curve_gap_test.cpp glyphometry::verifier)
    glyphometry_cpp_test(polygon_fill_replay polygon_replay_test tests/verifier/polygon_test.cpp glyphometry::verifier)
    glyphometry_cpp_test(clearance gap_test tests/unit/gap_test.cpp glyphometry glyphometry::verifier)
    glyphometry_cpp_test(clearance_location clearance_location_test tests/verifier/clearance_location_test.cpp glyphometry glyphometry::verifier)
    glyphometry_cpp_test(filled-measure-replay measure_replay_test tests/verifier/measure_replay_test.cpp
        glyphometry glyphometry::verifier glyphometry_json)
    target_include_directories(measure_replay_test PRIVATE tests/fixtures)

    add_executable(natural_envelope_test tests/unit/natural_envelope_test.cpp)
    target_link_libraries(natural_envelope_test PRIVATE glyphometry glyphometry::verifier)
    add_test(NAME natural_envelope COMMAND natural_envelope_test
        "${fixtures}/historical/DejaVuSans-2.35.ttf" "${fixtures}/historical/DejaVuSans-2.36.ttf")

    add_executable(motion_wire_test tests/verifier/motion_wire_test.cpp)
    target_link_libraries(motion_wire_test PRIVATE glyphometry glyphometry::verifier)
    add_test(NAME contour_motion_replay COMMAND motion_wire_test "${fixtures}/historical")
    add_executable(motion_weights_test tests/verifier/motion_weights_test.cpp)
    target_link_libraries(motion_weights_test PRIVATE glyphometry glyphometry::motion_weights)
    add_test(NAME contour_weight_intervals COMMAND motion_weights_test "${fixtures}/historical")
endif()

if(GLYPHOMETRY_BUILD_CLI)
    add_executable(native_audit tests/integration/native_audit_test.cpp)
    target_link_libraries(native_audit PRIVATE glyphometry glyphometry_json)
    add_test(NAME native_audit COMMAND native_audit "${fixtures}")
    add_custom_target(check_reports
        COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_cli>" "-DAUDIT=$<TARGET_FILE:native_audit>"
            "-DFIXTURES=${fixtures}" "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/reports"
            -P "${integration}/replay.cmake"
        DEPENDS glyphometry_cli native_audit VERBATIM)

    add_executable(cmap_test tests/integration/cmap_test.cpp)
    target_link_libraries(cmap_test PRIVATE glyphometry)
    add_test(NAME cmap COMMAND "${CMAKE_COMMAND}"
        "-DMAKER=$<TARGET_FILE:cmap_test>" "-DCLI=$<TARGET_FILE:glyphometry_cli>"
        "-DFIXTURES=${fixtures}" "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/cmap-test"
        -P "${integration}/cmap.cmake")
    add_test(NAME cli COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_cli>"
        "-DFIXTURES=${fixtures}" "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/cli-test"
        -P "${integration}/cli.cmake")

    add_executable(make_component_fonts tests/fixtures/make_component_fonts.cpp)
    target_compile_features(make_component_fonts PRIVATE cxx_std_20)
    add_test(NAME component_cli COMMAND "${CMAKE_COMMAND}"
        "-DEXPLAIN=$<TARGET_FILE:glyphometry_explain>" "-DMAKER=$<TARGET_FILE:make_component_fonts>"
        "-DSOURCE=${fixtures}/components" "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/component-cli"
        -P "${integration}/component_cli.cmake")

    add_executable(profile_test tests/integration/profile/profile_test.cpp)
    target_link_libraries(profile_test PRIVATE glyphometry glyphometry_json)
    add_test(NAME turkish_profile COMMAND "${CMAKE_COMMAND}"
        "-DPROFILE=$<TARGET_FILE:glyphometry_profile>" "-DCHECK=$<TARGET_FILE:profile_test>"
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}" "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/profile-example"
        -P "${integration}/profile/replay.cmake")
endif()

if(TARGET glyphometry_verify)
    add_test(NAME paired_clearance_cli COMMAND "${CMAKE_COMMAND}"
        "-DPRODUCE=$<TARGET_FILE:glyphometry_paired_clearance>" "-DVERIFY=$<TARGET_FILE:glyphometry_verify_paired>"
        "-DFIXTURES=${fixtures}" "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/paired-cli"
        -P "${integration}/paired_clearance.cmake")
    add_test(NAME clearance_location_cli COMMAND "${CMAKE_COMMAND}"
        "-DDEMO=$<TARGET_FILE:glyphometry_clearance_location>" "-DVERIFY=$<TARGET_FILE:glyphometry_verify>"
        "-DCERTIFY=$<TARGET_FILE:glyphometry_certify>" "-DFIXTURES=${fixtures}" "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/location-test"
        -P "${integration}/clearance_location.cmake")
    add_test(NAME verifier_serialized_cli COMMAND "${CMAKE_COMMAND}"
        "-DVERIFY=$<TARGET_FILE:glyphometry_verify>"
        "-DCASES=${CMAKE_CURRENT_SOURCE_DIR}/evidence/deep/representation" "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}"
        -P "${integration}/verifier_cli.cmake")
    add_executable(component_evidence_audit tests/integration/component_evidence_test.cpp)
    target_link_libraries(component_evidence_audit PRIVATE glyphometry glyphometry::verifier)
    add_test(NAME component_evidence_replay COMMAND "${CMAKE_COMMAND}"
        "-DEXPLAIN=$<TARGET_FILE:glyphometry_explain>" "-DAUDIT=$<TARGET_FILE:component_evidence_audit>"
        "-DFIXTURES=${fixtures}" "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}"
        -P "${integration}/component_replay.cmake")
    add_test(NAME natural_vertical_section COMMAND "${CMAKE_COMMAND}"
        "-DDEMO=$<TARGET_FILE:glyphometry_natural_vertical>" "-DVERIFY=$<TARGET_FILE:glyphometry_verify>"
        "-DFIXTURES=${fixtures}" "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/natural-vertical"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/experiments/natural-vertical/replay.cmake")
    add_test(NAME contour_motion_cli COMMAND "${CMAKE_COMMAND}"
        "-DMOTION=$<TARGET_FILE:glyphometry_motion>" "-DVERIFY=$<TARGET_FILE:glyphometry_verify>"
        "-DFONTS=${fixtures}/historical" "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}"
        -P "${integration}/motion_cli.cmake")
    add_test(NAME measure_cli COMMAND "${CMAKE_COMMAND}"
        "-DMEASURE=$<TARGET_FILE:glyphometry_measure>" "-DVERIFY=$<TARGET_FILE:glyphometry_verify>"
        "-DFIXTURES=${fixtures}" "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/measure-cli"
        -P "${integration}/measure_cli.cmake")
endif()

# The outline fuzz target replayed on fixed inputs, so that hangs and crashes
# it once found stay caught without a libFuzzer toolchain.
add_executable(outline_math_smoke tests/fuzz/outline_math_smoke.cpp experiments/fuzz/outline_math.cpp)
target_link_libraries(outline_math_smoke PRIVATE glyphometry)
add_test(NAME outline_math_smoke COMMAND outline_math_smoke 200)
set_tests_properties(outline_math_smoke PROPERTIES TIMEOUT 300)

add_executable(section_test tests/unit/section_test.cpp)
target_link_libraries(section_test PRIVATE glyphometry)
set(historical_fonts "${fixtures}/historical/DejaVuSans-2.35.ttf" "${fixtures}/historical/DejaVuSans-2.36.ttf")
add_test(NAME section COMMAND section_test ${historical_fonts})
if(TARGET glyphometry_section)
    add_test(NAME lira_section COMMAND glyphometry_section
        "${fixtures}/historical/DejaVuSans-2.35.ttf" 2959 "${fixtures}/historical/DejaVuSans-2.36.ttf" 2960 400 0 0 1)
    set_tests_properties(lira_section PROPERTIES PASS_REGULAR_EXPRESSION "changed  \\[10, 10\\]")
endif()

find_package(Threads REQUIRED)
glyphometry_cpp_test(font_face face_test tests/unit/face_test.cpp glyphometry)
glyphometry_cpp_test(font_access access_test tests/unit/access_test.cpp glyphometry Threads::Threads)
target_include_directories(access_test PRIVATE src/support)
glyphometry_cpp_test(exact_winding winding_test tests/unit/winding_test.cpp glyphometry Threads::Threads)

add_executable(ink_test tests/unit/ink_test.cpp)
target_link_libraries(ink_test PRIVATE glyphometry Threads::Threads)
if(TARGET glyphometry_verifier)
    target_compile_definitions(ink_test PRIVATE GLYPHOMETRY_TEST_VERIFY)
    target_link_libraries(ink_test PRIVATE glyphometry::verifier)
endif()
add_test(NAME ink COMMAND ink_test ${historical_fonts} "${fixtures}/production/source-code/SourceCodePro-Regular.otf")
if(TARGET glyphometry_ink)
    add_test(NAME ink_cli COMMAND "${CMAKE_COMMAND}" "-DINK=$<TARGET_FILE:glyphometry_ink>"
        "-DFIXTURES=${fixtures}" "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/ink-cli" -P "${integration}/ink.cmake")
endif()

add_executable(subset_test tests/unit/subset_test.cpp)
target_link_libraries(subset_test PRIVATE glyphometry)
add_test(NAME subset COMMAND subset_test "${fixtures}/historical/DejaVuSans-2.35.ttf"
    "${fixtures}/raleway/source/Raleway.ttf" "${fixtures}/production/source-code/SourceCodePro-Regular.otf")
add_executable(color_test tests/unit/color_test.cpp)
target_link_libraries(color_test PRIVATE glyphometry)
target_include_directories(color_test PRIVATE src/font src/support)
add_test(NAME color COMMAND color_test "${fixtures}/atkinson/AtkinsonHyperlegible-Regular.ttf"
    "${fixtures}/production/source-code/SourceCodePro-Regular.otf")
add_executable(svg_coverage_test tests/unit/svg_coverage_test.cpp)
target_link_libraries(svg_coverage_test PRIVATE glyphometry)
target_include_directories(svg_coverage_test PRIVATE src/font)
add_test(NAME svg_coverage COMMAND svg_coverage_test
    "${fixtures}/production/source-code/SourceCodePro-Regular.otf"
    "${fixtures}/production/source-code/SourceCodePro-Regular.ttf")
if(TARGET glyphometry_verifier)
    glyphometry_cpp_test(ink_properties ink_properties tests/unit/ink_properties_test.cpp glyphometry glyphometry::verifier)
endif()

add_executable(shape_test tests/unit/shape_test.cpp)
target_link_libraries(shape_test PRIVATE glyphometry Threads::Threads)
if(TARGET glyphometry_verifier)
    target_compile_definitions(shape_test PRIVATE GLYPHOMETRY_TEST_VERIFY)
    target_link_libraries(shape_test PRIVATE glyphometry::verifier)
endif()
add_test(NAME affine_shapes COMMAND shape_test ${historical_fonts})

if(TARGET glyphometry_verify)
    add_test(NAME shape_cli COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_cli>"
        "-DVERIFY=$<TARGET_FILE:glyphometry_verify>" "-DFIXTURES=${fixtures}"
        "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/shape-cli" -P "${integration}/shapes.cmake")
    set_tests_properties(shape_cli PROPERTIES TIMEOUT 240)
endif()

add_executable(sweep_test tests/unit/sweep_test.cpp)
target_link_libraries(sweep_test PRIVATE glyphometry)
if(TARGET glyphometry_verifier)
    target_compile_definitions(sweep_test PRIVATE GLYPHOMETRY_TEST_VERIFY)
    target_link_libraries(sweep_test PRIVATE glyphometry::verifier)
endif()
add_test(NAME continuous_clearance COMMAND sweep_test "${fixtures}/historical/DejaVuSans-2.35.ttf")

add_executable(contact_test tests/unit/contact_test.cpp)
target_link_libraries(contact_test PRIVATE glyphometry)
if(TARGET glyphometry_verifier)
    target_compile_definitions(contact_test PRIVATE GLYPHOMETRY_TEST_VERIFY)
    target_link_libraries(contact_test PRIVATE glyphometry::verifier)
endif()
add_test(NAME first_contact COMMAND contact_test "${fixtures}/historical/DejaVuSans-2.35.ttf")

add_executable(area_test tests/unit/area_test.cpp)
target_link_libraries(area_test PRIVATE glyphometry)
if(TARGET glyphometry_verifier)
    target_compile_definitions(area_test PRIVATE GLYPHOMETRY_TEST_VERIFY)
    target_link_libraries(area_test PRIVATE glyphometry::verifier)
endif()
add_test(NAME design_space_area COMMAND area_test "${fixtures}/historical/DejaVuSans-2.35.ttf")
glyphometry_cpp_test(area_signs area_sign_test tests/unit/area_sign_test.cpp glyphometry)
glyphometry_cpp_test(master_compatibility master_compatibility_test tests/unit/master_compatibility_test.cpp glyphometry)
glyphometry_cpp_test(horizontal_tangencies horizontal_tangency_test tests/unit/horizontal_tangency_test.cpp glyphometry)
glyphometry_cpp_test(design_space_joins joins_test tests/unit/joins_test.cpp glyphometry)
if(TARGET glyphometry_cli)
    add_test(NAME joins_cli COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_cli>"
        "-DFIXTURES=${fixtures}" "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/join-cli" -P "${integration}/joins.cmake")
endif()
glyphometry_cpp_test(horizontal_variation hvar_test tests/unit/hvar_test.cpp glyphometry)
target_include_directories(hvar_test PRIVATE src/font)
glyphometry_cpp_test(grid_bounds grid_bounds_test tests/unit/grid_bounds_test.cpp glyphometry)
target_include_directories(grid_bounds_test PRIVATE src/font)
glyphometry_cpp_test(lattice_deviation lattice_test tests/unit/lattice_test.cpp glyphometry)
glyphometry_cpp_test(interpolation_deviation deviation_test tests/unit/deviation_test.cpp glyphometry)
target_include_directories(deviation_test PRIVATE src/geometry src/support)
glyphometry_cpp_test(deviation_oracle deviation_oracle_test tests/unit/deviation_oracle_test.cpp glyphometry)
target_include_directories(deviation_oracle_test PRIVATE src/geometry src/support)
if(TARGET glyphometry_cli)
    add_test(NAME variation_cli COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_cli>"
        "-DFONT=${variable_fixture}" "-DFIXTURES=${fixtures}"
        "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/variation-cli" -P "${integration}/variation.cmake")
    set_tests_properties(variation_cli PROPERTIES FIXTURES_REQUIRED variable_font_data)
endif()
glyphometry_cpp_test(axis_plan axis_plan_test tests/unit/axis_plan_test.cpp glyphometry)

add_executable(variable_inventory_test tests/integration/variable_inventory_test.cpp)
target_link_libraries(variable_inventory_test PRIVATE glyphometry)
add_test(NAME variable_inventory COMMAND variable_inventory_test "${fixtures}/raleway/source/Raleway.ttf")
glyphometry_cpp_test(transfer_integral transfer_integral_test tests/unit/transfer_integral_test.cpp glyphometry)
glyphometry_cpp_test(sfnt_writer sfnt_writer_test tests/unit/sfnt_writer_test.cpp glyphometry)
if(TARGET glyphometry_mcp)
    glyphometry_cpp_test(mcp_transport mcp_transport_test tests/unit/mcp_transport_test.cpp glyphometry_mcp_transport)
    target_compile_definitions(mcp_transport_test PRIVATE GLYPHOMETRY_VERSION_STRING="${PROJECT_VERSION}")
    add_test(NAME mcp_tools COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_mcp>"
        "-DFONT=${fixtures}/raleway/source/Raleway.ttf" "-DEXAMPLES=${CMAKE_CURRENT_SOURCE_DIR}/examples/typeface"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/mcp.cmake")
    set_tests_properties(mcp_transport mcp_tools PROPERTIES TIMEOUT 60)
endif()
glyphometry_cpp_test(pair_positioning pair_positioning_test tests/unit/pair_positioning_test.cpp glyphometry)
add_executable(brotli_test tests/unit/brotli_test.cpp)
target_include_directories(brotli_test PRIVATE src/font tests/fixtures)
target_link_libraries(brotli_test PRIVATE glyphometry)
add_test(NAME brotli COMMAND brotli_test)
add_executable(woff2_test tests/unit/woff2_test.cpp)
target_link_libraries(woff2_test PRIVATE glyphometry)
target_compile_definitions(woff2_test PRIVATE GLYPHOMETRY_FIXTURES="${fixtures}")
add_test(NAME woff2 COMMAND woff2_test)
add_executable(web_font_test tests/unit/web_font_test.cpp)
target_include_directories(web_font_test PRIVATE src/font)
target_link_libraries(web_font_test PRIVATE glyphometry)
add_test(NAME web_font COMMAND web_font_test "${fixtures}/bangers/Bangers-2.000.ttf"
    "${fixtures}/bangers/Bangers-2.100.ttf")
add_executable(metrics_test tests/unit/metrics_test.cpp)
target_link_libraries(metrics_test PRIVATE glyphometry)
add_test(NAME metrics COMMAND metrics_test "${fixtures}/raleway/source/Raleway.ttf")
add_executable(unicode_test tests/unit/unicode_test.cpp)
target_include_directories(unicode_test PRIVATE src/shaping)
target_link_libraries(unicode_test PRIVATE glyphometry)
add_test(NAME unicode COMMAND unicode_test)
add_executable(shaper_test tests/unit/shaper_test.cpp)
target_link_libraries(shaper_test PRIVATE glyphometry)
add_test(NAME shaper COMMAND shaper_test "${fixtures}/historical/DejaVuSans-2.35.ttf"
    "${fixtures}/raleway/source/Raleway.ttf" "${fixtures}/atkinson/AtkinsonHyperlegible-Regular.ttf")
add_executable(syllables_test tests/unit/syllables_test.cpp)
target_link_libraries(syllables_test PRIVATE glyphometry)
add_test(NAME syllables COMMAND syllables_test)
add_executable(layout_test tests/unit/layout_test.cpp)
target_link_libraries(layout_test PRIVATE glyphometry)
add_test(NAME layout COMMAND layout_test
    "${fixtures}/raleway/source/Raleway.ttf" "${fixtures}/historical/DejaVuSans-2.35.ttf")
target_include_directories(pair_positioning_test PRIVATE src/font)
glyphometry_cpp_test(ufo_source ufo_test tests/unit/ufo_test.cpp glyphometry)
if(TARGET glyphometry_design_tools)
    glyphometry_cpp_test(design_proof proof_test tests/unit/proof_test.cpp glyphometry_design_tools)
    if(GLYPHOMETRY_BUILD_EXPERIMENTS)
        find_program(glyphometry_hb_shape hb-shape)
    endif()
    add_test(NAME studio_export COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_mcp>"
        "-DRECIPE=${CMAKE_CURRENT_SOURCE_DIR}/examples/typeface/studio.json" "-DHB=${glyphometry_hb_shape}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/studio.cmake")
    add_executable(design_workflow_test tests/unit/design_workflow_test.cpp)
    target_link_libraries(design_workflow_test PRIVATE glyphometry_design_tools)
    add_test(NAME design_workflow COMMAND design_workflow_test
        "${CMAKE_CURRENT_SOURCE_DIR}/examples/typeface/studio.json" "${fixtures}/raleway/source/Raleway.ttf")
endif()
if(TARGET glyphometry_studio)
    add_executable(studio_test tests/unit/studio_test.c)
    target_link_libraries(studio_test PRIVATE glyphometry::studio)
    set_target_properties(studio_test PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF)
    add_test(NAME studio_c_api COMMAND studio_test)
endif()

if(TARGET glyphometry_tyq)
    add_executable(approval_test tests/unit/approval_test.cpp)
    target_link_libraries(approval_test PRIVATE glyphometry_tyq OpenSSL::Crypto)
    target_include_directories(approval_test PRIVATE src/tyq)
    add_test(NAME approval COMMAND approval_test "${fixtures}/components/before.ttf")
    set_tests_properties(approval PROPERTIES RUN_SERIAL TRUE)
    add_executable(ownership_test tests/unit/ownership_test.cpp)
    target_link_libraries(ownership_test PRIVATE glyphometry_tyq OpenSSL::Crypto)
    target_include_directories(ownership_test PRIVATE src/tyq src/support)
    add_test(NAME ownership COMMAND ownership_test "${fixtures}/components/before.ttf"
        "${raleway_font}" "${fixtures}/production/source-code/SourceCodePro-Regular.otf")
    set_tests_properties(ownership PROPERTIES RUN_SERIAL TRUE)
    foreach(part patch curve crypto profile)
        glyphometry_cpp_test(tyq_${part} tyq_${part}_test tests/unit/tyq_${part}_test.cpp
            glyphometry_tyq OpenSSL::Crypto)
        target_include_directories(tyq_${part}_test PRIVATE src/tyq)
    endforeach()
    glyphometry_cpp_test(tyq tyq_test tests/unit/tyq_test.cpp glyphometry_tyq OpenSSL::Crypto Threads::Threads)
    if(TARGET glyphometry_tyq_cli)
        set(approval_tts "")
        if(TARGET glyphometry_tts_cli)
            set(approval_tts "$<TARGET_FILE:glyphometry_tts_cli>")
        endif()
        add_test(NAME approval_cli COMMAND "${CMAKE_COMMAND}"
            "-DCLI=$<TARGET_FILE:glyphometry_tyq_cli>" "-DMCP=$<TARGET_FILE:glyphometry_mcp>"
            "-DTTS=${approval_tts}" "-DRECIPE=${CMAKE_CURRENT_SOURCE_DIR}/examples/typeface/studio.json"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/approval.cmake")
        set_tests_properties(approval_cli PROPERTIES RUN_SERIAL TRUE)
        add_test(NAME ownership_vector COMMAND "${CMAKE_COMMAND}"
            "-DCLI=$<TARGET_FILE:glyphometry_tyq_cli>" "-DFIXTURES=${fixtures}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/ownership_vector.cmake")
        add_test(NAME tyq_cli COMMAND "${CMAKE_COMMAND}"
            "-DCLI=$<TARGET_FILE:glyphometry_tyq_cli>" "-DMCP=$<TARGET_FILE:glyphometry_mcp>"
            "-DRECIPE=${CMAKE_CURRENT_SOURCE_DIR}/examples/typeface/studio.json"
            "-DPROGRAM=${CMAKE_CURRENT_SOURCE_DIR}/examples/typeface/optical.json"
            "-DHB=${glyphometry_hb_shape}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/tyq.cmake")
        set_tests_properties(tyq_cli PROPERTIES RUN_SERIAL TRUE)
    endif()
    set_tests_properties(tyq_crypto PROPERTIES RUN_SERIAL TRUE)
endif()
if(TARGET glyphometry_mcp)
    add_test(NAME mcp_describe COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_mcp>"
        "-DVERSION=${PROJECT_VERSION}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/describe.cmake")
    add_test(NAME agent_docs COMMAND "${CMAKE_COMMAND}" "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DVERSION=${PROJECT_VERSION}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/agent_docs.cmake")
endif()
if(TARGET glyphometry_tts)
    glyphometry_cpp_test(tts tts_test tests/unit/tts_test.cpp glyphometry_tts OpenSSL::Crypto)
    target_include_directories(tts_test PRIVATE src/tyq src/support)
    set_tests_properties(tts PROPERTIES RUN_SERIAL TRUE)
    if(TARGET glyphometry_tts_cli)
        add_test(NAME tts_vector COMMAND "${CMAKE_COMMAND}"
            "-DCLI=$<TARGET_FILE:glyphometry_tts_cli>" "-DFIXTURES=${fixtures}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/tts_vector.cmake")
        add_test(NAME tts_cli COMMAND "${CMAKE_COMMAND}"
            "-DCLI=$<TARGET_FILE:glyphometry_tts_cli>" "-DTYQ=$<TARGET_FILE:glyphometry_tyq_cli>"
            "-DMCP=$<TARGET_FILE:glyphometry_mcp>"
            "-DTTF=${fixtures}/raleway/source/Raleway.ttf"
            "-DOTF=${fixtures}/production/source-code/SourceCodePro-Regular.otf"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/tts.cmake")
        set_tests_properties(tts_cli PROPERTIES RUN_SERIAL TRUE)
    endif()
endif()

# With sanitizers, C programs that load a shared library are linked as C++:
# Clang gives C programs only a part of the runtime that the library needs.
string(TOUPPER "CMAKE_CXX_FLAGS_${CMAKE_BUILD_TYPE}" build_flags)
if("${CMAKE_CXX_FLAGS} ${${build_flags}}" MATCHES "-fsanitize=")
    foreach(program IN ITEMS shared_variation_join_test shared_anchors_test shared_editor_test
                             shared_grid_test shared_typeface_test shared_api_test studio_test glyphometry-host)
        if(TARGET ${program})
            set_target_properties(${program} PROPERTIES LINKER_LANGUAGE CXX)
        endif()
    endforeach()
endif()
