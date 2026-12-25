function(glyphometry_program target output)
    add_executable(${target} ${ARGN})
    set_target_properties(${target} PROPERTIES OUTPUT_NAME ${output} CXX_EXTENSIONS OFF)
    install(TARGETS ${target} RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endfunction()

glyphometry_program(glyphometry_cli glyphometry apps/scan/main.cpp apps/scan/scan.cpp apps/scan/variation.cpp apps/scan/atlas.cpp)
target_link_libraries(glyphometry_cli PRIVATE glyphometry_app_common)
target_compile_definitions(glyphometry_cli PRIVATE GLYPHOMETRY_VERSION_STRING="${PROJECT_VERSION}")
glyphometry_program(glyphometry_explain glyphometry-explain apps/explain/main.cpp)
target_link_libraries(glyphometry_explain PRIVATE glyphometry_app_common)

glyphometry_program(glyphometry_glyph_info glyphometry-glyph-info examples/glyph-info/main.cpp)
target_link_libraries(glyphometry_glyph_info PRIVATE glyphometry)
glyphometry_program(glyphometry_layout_info glyphometry-layout-info examples/layout-info/main.cpp)
target_link_libraries(glyphometry_layout_info PRIVATE glyphometry)
glyphometry_program(glyphometry_shape glyphometry-shape examples/shape/main.cpp)
target_link_libraries(glyphometry_shape PRIVATE glyphometry)
glyphometry_program(glyphometry_color glyphometry-color examples/color/main.cpp)
target_link_libraries(glyphometry_color PRIVATE glyphometry)
glyphometry_program(glyphometry_subset glyphometry-subset examples/subset/main.cpp)
target_link_libraries(glyphometry_subset PRIVATE glyphometry)

glyphometry_program(glyphometry_profile glyphometry-profile apps/profile/main.cpp)
target_include_directories(glyphometry_profile PRIVATE src/support)
target_link_libraries(glyphometry_profile PRIVATE glyphometry)
if(NOT TARGET glyphometry_verifier)
    target_link_libraries(glyphometry_profile PRIVATE glyphometry_json)
endif()
install(FILES profiles/atkinson-regular.json profiles/tr-morphology-1.json
    DESTINATION "${CMAKE_INSTALL_DATADIR}/glyphometry/profiles")
install(FILES examples/typeface/design.json examples/typeface/drawing.json examples/typeface/join.json
    examples/typeface/measure.json examples/typeface/optical.json examples/typeface/studio.json
    DESTINATION "${CMAKE_INSTALL_DATADIR}/glyphometry/examples/typeface")

if(TARGET glyphometry_verifier)
    target_sources(glyphometry_cli PRIVATE apps/scan/shapes.cpp)
    target_link_libraries(glyphometry_cli PRIVATE glyphometry::verifier)
    target_compile_definitions(glyphometry_cli PRIVATE GLYPHOMETRY_CLI_SHAPES)
    target_link_libraries(glyphometry_profile PRIVATE glyphometry::verifier)
    target_compile_definitions(glyphometry_profile PRIVATE GLYPHOMETRY_PROFILE_REPLAY)

    glyphometry_program(glyphometry_ink glyphometry-ink apps/ink/main.cpp)
    target_link_libraries(glyphometry_ink PRIVATE glyphometry glyphometry::verifier)

    glyphometry_program(glyphometry_verify glyphometry-verify apps/verify/main.cpp)
    target_link_libraries(glyphometry_verify PRIVATE glyphometry::verifier)

    glyphometry_program(glyphometry_proof_demo glyphometry-proof-demo examples/proof/main.cpp)
    target_link_libraries(glyphometry_proof_demo PRIVATE glyphometry glyphometry::verifier)

    glyphometry_program(glyphometry_certify glyphometry-certify apps/certify/main.cpp)
    target_link_libraries(glyphometry_certify PRIVATE glyphometry_app_common glyphometry::verifier)

    glyphometry_program(glyphometry_measure glyphometry-measure apps/measure/main.cpp)
    target_link_libraries(glyphometry_measure PRIVATE glyphometry_app_common glyphometry::verifier)

    glyphometry_program(glyphometry_natural_vertical glyphometry-natural-vertical experiments/natural-vertical/main.cpp)
    target_include_directories(glyphometry_natural_vertical PRIVATE src/support)
    target_link_libraries(glyphometry_natural_vertical PRIVATE glyphometry_app_common glyphometry::verifier)

    glyphometry_program(glyphometry_clearance_location glyphometry-clearance-location experiments/natural-vertical/location.cpp)
    target_include_directories(glyphometry_clearance_location PRIVATE src/support)
    target_link_libraries(glyphometry_clearance_location PRIVATE glyphometry_app_common glyphometry::verifier)

    glyphometry_program(glyphometry_paired_clearance glyphometry-paired-clearance experiments/paired-clearance/produce.cpp)
    target_include_directories(glyphometry_paired_clearance PRIVATE src/support)
    target_link_libraries(glyphometry_paired_clearance PRIVATE glyphometry_app_common)
    glyphometry_program(glyphometry_verify_paired glyphometry-verify-paired experiments/paired-clearance/verify.cpp)
    target_include_directories(glyphometry_verify_paired PRIVATE src/support)
    target_link_libraries(glyphometry_verify_paired PRIVATE glyphometry_app_common glyphometry::verifier)

    glyphometry_program(glyphometry_motion glyphometry-motion apps/motion/main.cpp)
    target_link_libraries(glyphometry_motion PRIVATE glyphometry glyphometry::motion_weights)
endif()

glyphometry_program(glyphometry_section glyphometry-section apps/section/main.cpp)
target_link_libraries(glyphometry_section PRIVATE glyphometry)

if(TARGET glyphometry_verify AND glyphometry_standalone)
    set(demo_font "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/historical/DejaVuSans-2.35.ttf")
    add_custom_target(demo
        COMMAND glyphometry_cli find "${demo_font}" U+0041
        COMMAND glyphometry_cli match "${demo_font}" U+2200 "${demo_font}" U+2C6F
        DEPENDS glyphometry_cli glyphometry_verify VERBATIM)
    add_custom_target(check_shapes
        COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_cli>" "-DFONT=${demo_font}"
            "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/shape-catalog.json"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/shape_catalog.cmake"
        DEPENDS glyphometry_cli VERBATIM)
    add_custom_target(shape_study
        COMMAND "${CMAKE_COMMAND}" "-DCLI=$<TARGET_FILE:glyphometry_cli>" "-DFONT=${demo_font}"
            "-DINK=$<TARGET_FILE:glyphometry_ink>" "-DVERIFY=$<TARGET_FILE:glyphometry_verify>"
            "-DOUT=${CMAKE_CURRENT_BINARY_DIR}" "-DCATALOG=${CMAKE_CURRENT_BINARY_DIR}/shape-catalog.json"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/experiments/shapes/study.cmake"
        DEPENDS check_shapes glyphometry_ink glyphometry_verify VERBATIM)
endif()

find_package(Threads REQUIRED)
add_library(glyphometry_mcp_transport STATIC apps/mcp/transport.cpp)
target_compile_features(glyphometry_mcp_transport PUBLIC cxx_std_20)
target_compile_definitions(glyphometry_mcp_transport PRIVATE GLYPHOMETRY_VERSION_STRING="${PROJECT_VERSION}")
target_include_directories(glyphometry_mcp_transport PUBLIC apps/mcp)
target_link_libraries(glyphometry_mcp_transport PUBLIC glyphometry_json Boost::headers Threads::Threads)
set_target_properties(glyphometry_mcp_transport PROPERTIES CXX_EXTENSIONS OFF)

add_library(glyphometry_design_tools STATIC apps/mcp/catalogue.cpp apps/mcp/tools.cpp
    apps/mcp/studio.cpp apps/mcp/edit.cpp apps/mcp/study.cpp apps/mcp/proof.cpp apps/mcp/raster.cpp
    apps/mcp/png.cpp apps/mcp/commands.cpp)
target_include_directories(glyphometry_design_tools PUBLIC apps/mcp PRIVATE src/support)
target_link_libraries(glyphometry_design_tools PUBLIC glyphometry glyphometry_json Threads::Threads)
set_target_properties(glyphometry_design_tools PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(glyphometry_design_tools PRIVATE -fno-fast-math)
endif()
glyphometry_program(glyphometry_mcp glyphometry-mcp apps/mcp/main.cpp)
target_link_libraries(glyphometry_mcp PRIVATE glyphometry_mcp_transport
    "$<TARGET_NAME_IF_EXISTS:glyphometry_publications>" glyphometry_design_tools)

if(GLYPHOMETRY_BUILD_SHARED_C_API)
    add_library(glyphometry_studio SHARED apps/mcp/native.cpp)
    add_library(glyphometry::studio ALIAS glyphometry_studio)
    target_compile_definitions(glyphometry_studio PRIVATE GLYPHOMETRY_STUDIO_EXPORTS)
    target_link_libraries(glyphometry_studio PRIVATE glyphometry_design_tools)
    target_include_directories(glyphometry_studio INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
    set_target_properties(glyphometry_studio PROPERTIES EXPORT_NAME studio VERSION "${PROJECT_VERSION}"
        SOVERSION 0 CXX_EXTENSIONS OFF CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
    if(APPLE)
        target_link_options(glyphometry_studio PRIVATE "LINKER:-exported_symbol,_gm_studio_*" "LINKER:-exported_symbol,_gm_reply_*")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(studio_map "${CMAKE_CURRENT_LIST_DIR}/glyphometry_studio.map")
        target_link_options(glyphometry_studio PRIVATE "LINKER:--version-script=${studio_map}")
        set_property(TARGET glyphometry_studio APPEND PROPERTY LINK_DEPENDS "${studio_map}")
    endif()
    install(TARGETS glyphometry_studio EXPORT glyphometryTargets
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    install(FILES include/glyphometry/studio.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/glyphometry")
endif()
