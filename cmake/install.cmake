include(CMakePackageConfigHelpers)

install(TARGETS glyphometry glyphometry_support glyphometry_plugin_sdk EXPORT glyphometryTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
if(TARGET glyphometry_c)
    install(TARGETS glyphometry_c EXPORT glyphometryTargets
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
endif()
set(glyphometry_headers
    anchors.h editor.h grid.h typeface.h typeface.hpp design.hpp plugin.h unsubdivide.hpp variation_join.hpp
    area.hpp atlas.hpp axes.hpp c_api.h color.hpp components.hpp deviation.hpp fast_math.hpp fixed_font.hpp font.hpp freetype.hpp gaps.hpp geometry.hpp glyph_math.hpp grid_bounds.hpp ink.hpp
    joins.hpp layout.hpp measure.hpp metrics.hpp names.hpp shaper.hpp motion.hpp paired_clearance.hpp placement.hpp profile.hpp quadratic_plan.hpp truetype_plan.hpp representation.hpp section.hpp shape.hpp subset.hpp support.hpp sweep.hpp variable.hpp)
if(TARGET glyphometry_verifier)
    install(TARGETS glyphometry_verifier glyphometry_motion_weights glyphometry_json
        EXPORT glyphometryTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    list(APPEND glyphometry_headers area_verifier.hpp gap_verifier.hpp ink_verifier.hpp measure_evidence.hpp motion_evidence.hpp
        motion_weights.hpp paired_clearance_verifier.hpp polygon_verifier.hpp shape_verifier.hpp sweep_verifier.hpp verifier.hpp)
endif()
list(TRANSFORM glyphometry_headers PREPEND "include/glyphometry/")
install(FILES ${glyphometry_headers} DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/glyphometry")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/glyphometry")
install(DIRECTORY notices/ DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/glyphometry")

set(glyphometry_cmake_dir "${CMAKE_INSTALL_LIBDIR}/cmake/glyphometry")
configure_package_config_file(cmake/glyphometryConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/glyphometryConfig.cmake"
    INSTALL_DESTINATION "${glyphometry_cmake_dir}")
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/glyphometryConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMinorVersion)
install(EXPORT glyphometryTargets FILE glyphometryTargets.cmake
    NAMESPACE glyphometry:: DESTINATION "${glyphometry_cmake_dir}")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/glyphometryConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/glyphometryConfigVersion.cmake"
    DESTINATION "${glyphometry_cmake_dir}")
