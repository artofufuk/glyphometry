include(CMakePackageConfigHelpers)

install(TARGETS glyphometry glyphometry_support EXPORT glyphometryTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
set(glyphometry_headers
    c_api.h components.hpp font.hpp gaps.hpp fast_math.hpp geometry.hpp glyph_math.hpp measure.hpp motion.hpp profile.hpp representation.hpp)
if(TARGET glyphometry_verifier)
    install(TARGETS glyphometry_verifier glyphometry_motion_weights glyphometry_json
        EXPORT glyphometryTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    list(APPEND glyphometry_headers gap_verifier.hpp measure_evidence.hpp motion_evidence.hpp
        motion_weights.hpp polygon_verifier.hpp verifier.hpp)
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
