if((glyphometry_tests_enabled OR GLYPHOMETRY_BUILD_EXPERIMENTS) AND TARGET glyphometry::verifier)
    set(controls_dir "${CMAKE_CURRENT_LIST_DIR}/../experiments/natural-controls")
    add_executable(make_real_control_font "${controls_dir}/build_font.cpp")
    target_link_libraries(make_real_control_font PRIVATE glyphometry::glyphometry)
    add_executable(real_control_producer "${controls_dir}/produce.cpp")
    target_link_libraries(real_control_producer PRIVATE glyphometry::glyphometry glyphometry::verifier)
    target_compile_definitions(real_control_producer PRIVATE NATURAL_CONTROL_VERSION="${glyphometry_VERSION}")
    add_executable(real_control_audit "${controls_dir}/audit.cpp")
    target_link_libraries(real_control_audit PRIVATE glyphometry::verifier)
    target_include_directories(real_control_audit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../src/support")
    set_target_properties(make_real_control_font real_control_producer real_control_audit
        PROPERTIES CXX_EXTENSIONS OFF)
    if(glyphometry_tests_enabled)
        add_test(NAME controlled_real_font_geometry COMMAND "${CMAKE_COMMAND}"
            "-DMAKER=$<TARGET_FILE:make_real_control_font>"
            "-DPRODUCER=$<TARGET_FILE:real_control_producer>"
            "-DAUDITOR=$<TARGET_FILE:real_control_audit>"
            "-DFONT=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/historical/DejaVuSans-2.35.ttf"
            "-DEXPECTED=${controls_dir}/expected.json"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/real-control-test"
            -P "${controls_dir}/test.cmake")
    endif()
endif()
