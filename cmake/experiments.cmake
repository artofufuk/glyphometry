include("${CMAKE_CURRENT_LIST_DIR}/natural-controls.cmake")

if(GLYPHOMETRY_BUILD_EXPERIMENTS)
    add_executable(glyphometry-conversion-check experiments/conversion/check.cpp)
    target_link_libraries(glyphometry-conversion-check PRIVATE glyphometry)
    add_executable(glyphometry-area-benchmark EXCLUDE_FROM_ALL experiments/area/benchmark.cpp)
    target_link_libraries(glyphometry-area-benchmark PRIVATE glyphometry)
    if(TARGET glyphometry_verifier)
        add_executable(glyphometry-paired-corpus experiments/paired-clearance/corpus.cpp)
        target_link_libraries(glyphometry-paired-corpus PRIVATE glyphometry glyphometry::verifier)
        add_executable(glyphometry-paired-fixed-grid experiments/paired-clearance/fixed_grid.cpp)
        target_link_libraries(glyphometry-paired-fixed-grid PRIVATE glyphometry glyphometry::verifier)
    endif()
    find_package(Freetype REQUIRED)
    add_executable(glyphometry-axis-check EXCLUDE_FROM_ALL experiments/variation/axis_check.cpp)
    target_link_libraries(glyphometry-axis-check PRIVATE glyphometry)
    add_executable(glyphometry-access-benchmark EXCLUDE_FROM_ALL experiments/variation/access_benchmark.cpp)
    target_link_libraries(glyphometry-access-benchmark PRIVATE glyphometry Freetype::Freetype)
    add_executable(glyphometry-sweep-benchmark EXCLUDE_FROM_ALL experiments/variation/sweep_benchmark.cpp)
    target_link_libraries(glyphometry-sweep-benchmark PRIVATE glyphometry Freetype::Freetype)
    add_executable(glyphometry-box-benchmark EXCLUDE_FROM_ALL experiments/variation/box_benchmark.cpp)
    target_link_libraries(glyphometry-box-benchmark PRIVATE glyphometry Freetype::Freetype)
    add_executable(glyphometry-box-check EXCLUDE_FROM_ALL experiments/variation/box_check.cpp)
    target_link_libraries(glyphometry-box-check PRIVATE glyphometry Freetype::Freetype)
    if(APPLE)
        target_link_libraries(glyphometry-box-check PRIVATE "-framework CoreGraphics")
    endif()
    add_custom_target(check_boxes DEPENDS glyphometry-box-check glyphometry-box-benchmark glyphometry-access-benchmark glyphometry-sweep-benchmark)
    add_executable(glyphometry-lattice-benchmark EXCLUDE_FROM_ALL experiments/variation/lattice_benchmark.cpp)
    target_link_libraries(glyphometry-lattice-benchmark PRIVATE glyphometry)
    add_executable(glyphometry-lattice-check EXCLUDE_FROM_ALL experiments/variation/lattice_check.cpp)
    target_link_libraries(glyphometry-lattice-check PRIVATE glyphometry Freetype::Freetype)
    add_executable(glyphometry-variable-differential EXCLUDE_FROM_ALL experiments/variation/differential.cpp)
    target_link_libraries(glyphometry-variable-differential PRIVATE glyphometry Freetype::Freetype)
    add_executable(glyphometry-variable-coordinates EXCLUDE_FROM_ALL experiments/variation/coordinates.cpp)
    target_link_libraries(glyphometry-variable-coordinates PRIVATE glyphometry Freetype::Freetype)
    add_executable(glyphometry-variable-advances EXCLUDE_FROM_ALL experiments/variation/advances.cpp)
    target_link_libraries(glyphometry-variable-advances PRIVATE glyphometry Freetype::Freetype)
    if(GLYPHOMETRY_BUILD_CLI)
        add_executable(glyphometry-check-fixed EXCLUDE_FROM_ALL experiments/variation/check_samples.cpp)
        target_compile_features(glyphometry-check-fixed PRIVATE cxx_std_20)
        target_link_libraries(glyphometry-check-fixed PRIVATE glyphometry_json Boost::headers Freetype::Freetype)
        add_custom_target(check_lattice DEPENDS glyphometry-lattice-check glyphometry-check-fixed
            glyphometry-variable-differential glyphometry-lattice-benchmark glyphometry_cli)
        add_custom_target(check_samples DEPENDS glyphometry-check-fixed glyphometry_cli
            glyphometry-variable-coordinates glyphometry-variable-advances glyphometry-variable-differential)
    endif()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(GLYPHOMETRY_HB QUIET IMPORTED_TARGET harfbuzz>=2.8.2)
        if(TARGET PkgConfig::GLYPHOMETRY_HB)
            add_executable(glyphometry-nominal-benchmark EXCLUDE_FROM_ALL experiments/variation/nominal_benchmark.cpp)
            target_link_libraries(glyphometry-nominal-benchmark PRIVATE
                glyphometry Freetype::Freetype PkgConfig::GLYPHOMETRY_HB)
            if(APPLE)
                target_link_libraries(glyphometry-nominal-benchmark PRIVATE
                    "-framework CoreGraphics" "-framework CoreText" "-framework CoreFoundation")
            endif()
            target_link_libraries(glyphometry-variable-advances PRIVATE PkgConfig::GLYPHOMETRY_HB)
            target_compile_definitions(glyphometry-variable-advances PRIVATE GLYPHOMETRY_HAVE_HARFBUZZ)
            if(TARGET check_samples AND GLYPHOMETRY_HB_VERSION VERSION_GREATER_EQUAL "11.2")
                add_executable(glyphometry-check-binary32 EXCLUDE_FROM_ALL experiments/variation/check_samples.cpp)
                target_compile_features(glyphometry-check-binary32 PRIVATE cxx_std_20)
                target_compile_definitions(glyphometry-check-binary32 PRIVATE HB_READER)
                target_link_libraries(glyphometry-check-binary32 PRIVATE glyphometry_json Boost::headers
                    Freetype::Freetype PkgConfig::GLYPHOMETRY_HB)
                add_dependencies(check_samples glyphometry-check-binary32)
                add_executable(glyphometry-binary32-check EXCLUDE_FROM_ALL experiments/variation/binary32_check.cpp)
                target_link_libraries(glyphometry-binary32-check PRIVATE glyphometry PkgConfig::GLYPHOMETRY_HB)
                add_dependencies(check_lattice glyphometry-binary32-check)
            endif()
        endif()
    endif()
    if(TARGET glyphometry_verifier)
        add_executable(glyphometry-area-inventory EXCLUDE_FROM_ALL experiments/area/variable.cpp)
        target_link_libraries(glyphometry-area-inventory PRIVATE glyphometry glyphometry::verifier Freetype::Freetype)
    endif()
    set(reader_dir "${CMAKE_CURRENT_SOURCE_DIR}/experiments/reader")
    foreach(reader IN ITEMS anchor grid)
        add_executable(reader_${reader}_roundtrip "${reader_dir}/${reader}_roundtrip.c")
        target_link_libraries(reader_${reader}_roundtrip PRIVATE glyphometry)
        set_target_properties(reader_${reader}_roundtrip PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF LINKER_LANGUAGE CXX)
    endforeach()
    add_executable(reader_variation_join "${reader_dir}/variation_join.cpp")
    target_link_libraries(reader_variation_join PRIVATE glyphometry)
    add_executable(reader_unsubdivide "${reader_dir}/unsubdivide.cpp")
    target_link_libraries(reader_unsubdivide PRIVATE glyphometry)
    add_executable(reader_fixtures "${reader_dir}/make_fixtures.cpp")
    target_compile_features(reader_fixtures PRIVATE cxx_std_20)
    add_executable(reader_differential "${reader_dir}/differential.cpp")
    target_link_libraries(reader_differential PRIVATE glyphometry Freetype::Freetype)
    add_executable(reader_point_attachments "${reader_dir}/point_attachments.cpp")
    target_link_libraries(reader_point_attachments PRIVATE glyphometry Freetype::Freetype)
    add_custom_target(check_reader
        COMMAND reader_fixtures "${CMAKE_CURRENT_BINARY_DIR}/reader-fixtures"
        COMMAND "${CMAKE_COMMAND}" -E compare_files "${CMAKE_CURRENT_BINARY_DIR}/reader-fixtures/coordinate-cases.ttf"
                "${reader_dir}/fixtures/coordinate-cases.ttf"
        COMMAND "${CMAKE_COMMAND}" -E compare_files "${CMAKE_CURRENT_BINARY_DIR}/reader-fixtures/cubic-cases.otf"
                "${reader_dir}/fixtures/cubic-cases.otf"
        COMMAND reader_differential "${CMAKE_CURRENT_BINARY_DIR}/reader-fixtures" "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/historical"
        COMMAND reader_point_attachments
        DEPENDS reader_fixtures reader_differential reader_point_attachments VERBATIM)
    if(glyphometry_tests_enabled)
        foreach(check IN ITEMS reader_anchor_roundtrip reader_grid_roundtrip reader_unsubdivide)
            add_test(NAME ${check} COMMAND ${check} "${reader_dir}/fixtures/cubic-cases.otf")
        endforeach()
        add_test(NAME reader_variation_join COMMAND reader_variation_join "${fixtures}/raleway/source/Raleway.ttf")
        set_tests_properties(reader_variation_join PROPERTIES PASS_REGULAR_EXPRESSION "seams=27655 replayed=[0-9]+ merges=0 .*limited=0")
        add_test(NAME conversion_replay COMMAND glyphometry-conversion-check "${reader_dir}/fixtures/cubic-cases.otf")
        set_tests_properties(conversion_replay PROPERTIES PASS_REGULAR_EXPRESSION "certified=4 explicit=6 exact=6 planned=5")
        add_test(NAME reader_point_attachments COMMAND reader_point_attachments)
        add_test(NAME reader_differential COMMAND reader_differential "${reader_dir}/fixtures"
            "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/historical")
    endif()
endif()

if(GLYPHOMETRY_BUILD_BENCHMARK AND TARGET glyphometry_verifier)
    add_executable(glyphometry_benchmark experiments/benchmark/main.cpp)
    target_link_libraries(glyphometry_benchmark PRIVATE glyphometry glyphometry::verifier glyphometry_json)
    set_target_properties(glyphometry_benchmark PROPERTIES OUTPUT_NAME glyphometry-benchmark)
    if(TARGET check_reports)
        add_custom_target(check_benchmark
            COMMAND "${CMAKE_COMMAND}"
                "-DBENCH=$<TARGET_FILE:glyphometry_benchmark>" "-DCLI=$<TARGET_FILE:glyphometry_cli>"
                "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DREPORTS=${CMAKE_CURRENT_BINARY_DIR}/reports"
                "-DDEST=${CMAKE_CURRENT_BINARY_DIR}/benchmark"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/experiments/benchmark/run.cmake"
            DEPENDS glyphometry_benchmark check_reports VERBATIM)
    endif()

    add_executable(glyphometry-natural-corpus experiments/natural-corpus/runner.cpp)
    target_include_directories(glyphometry-natural-corpus PRIVATE src/support)
    target_link_libraries(glyphometry-natural-corpus PRIVATE glyphometry glyphometry::verifier)
    add_executable(glyphometry-natural-pair experiments/natural-corpus/pair.cpp)
    target_include_directories(glyphometry-natural-pair PRIVATE src/support)
    target_link_libraries(glyphometry-natural-pair PRIVATE glyphometry glyphometry::verifier)

    add_executable(glyphometry_production_case experiments/production-cases/runner.cpp)
    target_link_libraries(glyphometry_production_case PRIVATE glyphometry_app_common glyphometry::verifier)
    set_target_properties(glyphometry_production_case PROPERTIES OUTPUT_NAME glyphometry-production-case)
    add_custom_target(check_production_cases
        COMMAND "${CMAKE_COMMAND}" "-DRUNNER=$<TARGET_FILE:glyphometry_production_case>"
            "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/fixtures" "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/production-cases"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/experiments/production-cases/run.cmake"
        DEPENDS glyphometry_production_case VERBATIM)
endif()

if(TARGET check_benchmark)
    add_executable(glyphometry-ink-corpus experiments/benchmark/ink.cpp)
    target_link_libraries(glyphometry-ink-corpus PRIVATE glyphometry glyphometry::verifier glyphometry_json)
    add_custom_target(check_ink
        COMMAND "${CMAKE_COMMAND}" "-DRUNNER=$<TARGET_FILE:glyphometry-ink-corpus>"
            "-DFONTS=${CMAKE_CURRENT_SOURCE_DIR}/fixtures" "-DREPORTS=${CMAKE_CURRENT_BINARY_DIR}/reports"
            "-DDEST=${CMAKE_CURRENT_BINARY_DIR}/ink" -P "${CMAKE_CURRENT_SOURCE_DIR}/experiments/benchmark/ink.cmake"
        DEPENDS glyphometry-ink-corpus check_benchmark VERBATIM)
endif()

if(GLYPHOMETRY_BUILD_EXPERIMENTS AND glyphometry_tests_enabled AND TARGET glyphometry_mcp)
    add_executable(reader_typeface experiments/reader/typeface.cpp)
    target_link_libraries(reader_typeface PRIVATE glyphometry Freetype::Freetype)
    if(TARGET PkgConfig::GLYPHOMETRY_HB)
        target_link_libraries(reader_typeface PRIVATE PkgConfig::GLYPHOMETRY_HB)
        target_compile_definitions(reader_typeface PRIVATE GLYPHOMETRY_HAVE_HARFBUZZ)
    endif()
    if(APPLE)
        target_link_libraries(reader_typeface PRIVATE "-framework CoreGraphics" "-framework CoreText" "-framework CoreFoundation")
    endif()
    add_test(NAME typeface_readers COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_mcp>"
        "-DCHECK=$<TARGET_FILE:reader_typeface>" "-DDESIGN=${CMAKE_CURRENT_SOURCE_DIR}/examples/typeface/design.json"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli/typeface_readers.cmake")
endif()
