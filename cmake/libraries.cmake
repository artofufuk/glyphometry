# Neutral digest code is used on both sides of certificate replay. Keep one
# archive owner so consumers may link the producer and verifier together.
add_library(glyphometry_support STATIC src/support/sha256.cpp src/support/outline_digest.cpp src/support/ink_values.cpp src/support/sweep_values.cpp)
target_compile_features(glyphometry_support PRIVATE cxx_std_20)
target_include_directories(glyphometry_support PRIVATE include)
target_link_libraries(glyphometry_support PRIVATE Boost::headers)
set_target_properties(glyphometry_support PROPERTIES
    EXPORT_NAME support POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)

# A native module needs just the C headers. The host supplies the function
# table at run time, even when it uses the static engine internally.
add_library(glyphometry_plugin_sdk INTERFACE)
add_library(glyphometry::plugin_sdk ALIAS glyphometry_plugin_sdk)
set_target_properties(glyphometry_plugin_sdk PROPERTIES EXPORT_NAME plugin_sdk)
target_include_directories(glyphometry_plugin_sdk INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
set(glyphometry_c_sources
    src/c_api/anchors.cpp
    src/c_api/c_api.cpp
    src/c_api/editor.cpp
    src/c_api/typeface.cpp
    src/c_api/grid.cpp)

add_library(glyphometry STATIC
    src/font/cff.cpp
    src/font/font.cpp
    src/font/sfnt_writer.cpp
    src/font/glyf_writer.cpp
    src/font/unicode_ranges.cpp
    src/font/zip_writer.cpp
    src/font/pair_positioning.cpp
    src/font/ufo.cpp
    src/font/typeface.cpp
    src/font/sfnt_file.cpp
    src/font/face.cpp
    src/font/glyph_map.cpp
    src/font/axes.cpp
    src/font/glyf.cpp
    src/font/gvar.cpp
    src/font/variation_store.cpp
    src/font/hvar.cpp
    src/font/names.cpp
    src/font/font_metrics.cpp
    src/font/glyph_metrics.cpp
    src/font/variable.cpp
    src/font/fixed.cpp
    src/font/drawing.cpp
    src/font/advance_fit.cpp
    src/font/sfnt_cmap.cpp
    src/font/layout.cpp
    src/font/layout_data.cpp
    src/font/brotli.cpp
    src/font/woff2.cpp
    src/font/woff.cpp
    src/font/data_fork.cpp
    src/font/container.cpp
    src/font/color.cpp
    src/font/colr.cpp
    src/font/subset.cpp
    src/font/cff_subset.cpp
    src/font/cmap_writer.cpp
    src/font/glyph_closure.cpp
    src/font/pictures.cpp
    src/font/deflate.cpp
    src/font/sfnt_build.cpp
    src/shaping/arabic.cpp
    src/shaping/fallback.cpp
    src/shaping/glyph_run.cpp
    src/shaping/indic.cpp
    src/shaping/khmer.cpp
    src/shaping/lookalike_vowels.cpp
    src/shaping/lookup_engine.cpp
    src/shaping/myanmar.cpp
    src/shaping/kerx.cpp
    src/shaping/morx.cpp
    src/shaping/normalization.cpp
    src/shaping/plan.cpp
    src/shaping/positioning.cpp
    src/shaping/script_shaper.cpp
    src/shaping/scripts.cpp
    src/shaping/shaper.cpp
    src/shaping/shaper_face.cpp
    src/shaping/substitution.cpp
    src/shaping/syllables.cpp
    src/shaping/text.cpp
    src/shaping/unicode_data.cpp
    src/shaping/universal.cpp
    src/geometry/gaps.cpp
    src/geometry/paired_clearance.cpp
    src/geometry/geometry.cpp
    src/geometry/measure.cpp
    src/geometry/ink.cpp
    src/geometry/ink_sweep.cpp
    src/geometry/section.cpp
    src/geometry/shape.cpp
    src/geometry/sweep.cpp
    src/geometry/contact.cpp
    src/geometry/winding.cpp
    src/geometry/winding_moments.cpp
    src/geometry/fill_moments.cpp
    src/geometry/glyph_math.cpp
    src/geometry/area.cpp
    src/geometry/area_level.cpp
    src/geometry/joins.cpp
    src/geometry/support.cpp
    src/geometry/deviation.cpp
    src/geometry/deviation_curve.cpp
    src/geometry/lattice.cpp
    src/geometry/grid_bounds.cpp
    src/geometry/atlas.cpp
    src/geometry/placement.cpp
    src/geometry/quadratic_plan.cpp
    src/geometry/truetype_plan.cpp
    src/geometry/unsubdivide.cpp
    src/geometry/variation_join.cpp
    src/geometry/nodes.cpp
    src/geometry/extrema.cpp
    src/geometry/crossings.cpp
    src/geometry/nearest.cpp
    src/geometry/arc_length.cpp
    src/geometry/quadratic_conversion.cpp
    src/geometry/master_matching.cpp
    src/geometry/master_hazards.cpp
    src/geometry/self_intersection.cpp
    src/geometry/curve_distance.cpp
    src/geometry/horizontal_distance.cpp
    src/geometry/hausdorff.cpp
    src/geometry/offset_curve.cpp
    src/geometry/offset_outline.cpp
    src/geometry/polynomial.cpp
    src/geometry/intersections.cpp
    src/geometry/boolean.cpp
    src/geometry/fast_math.cpp
    src/geometry/representation.cpp
    src/geometry/spatial_witness.cpp
    src/components/components.cpp
    src/motion/motion.cpp
    src/profile/extents.cpp
    ${glyphometry_c_sources}
)
add_library(glyphometry::glyphometry ALIAS glyphometry)
target_compile_features(glyphometry PUBLIC cxx_std_20)
target_include_directories(glyphometry
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
           "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    PRIVATE src/support src/font)
target_link_libraries(glyphometry PUBLIC Boost::headers PRIVATE glyphometry_support)
set_target_properties(glyphometry PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(glyphometry PRIVATE -fno-fast-math)
endif()

if(GLYPHOMETRY_BUILD_SHARED_C_API)
    add_library(glyphometry_c SHARED ${glyphometry_c_sources})
    target_compile_features(glyphometry_c PRIVATE cxx_std_20)
    add_library(glyphometry::c_api ALIAS glyphometry_c)
    target_compile_definitions(glyphometry_c PRIVATE GLYPHOMETRY_C_API_EXPORTS INTERFACE GLYPHOMETRY_C_API_SHARED)
    target_include_directories(glyphometry_c INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
    target_link_libraries(glyphometry_c PRIVATE glyphometry)
    if(APPLE)
        target_link_options(glyphometry_c PRIVATE "LINKER:-exported_symbol,_gm_*")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(export_map "${CMAKE_CURRENT_LIST_DIR}/glyphometry_c.map")
        target_link_options(glyphometry_c PRIVATE "LINKER:--version-script=${export_map}")
        set_property(TARGET glyphometry_c APPEND PROPERTY LINK_DEPENDS "${export_map}")
    endif()
    set_target_properties(glyphometry_c PROPERTIES
        EXPORT_NAME c_api
        VERSION "${PROJECT_VERSION}"
        SOVERSION 0
        CXX_EXTENSIONS OFF
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
endif()

if(GLYPHOMETRY_BUILD_VERIFIER OR GLYPHOMETRY_BUILD_CLI OR GLYPHOMETRY_BUILD_FUZZ)
    add_library(glyphometry_json STATIC src/support/json.cpp)
    target_compile_features(glyphometry_json PRIVATE cxx_std_20)
    target_link_libraries(glyphometry_json PRIVATE Boost::headers)
    target_compile_definitions(glyphometry_json PUBLIC "$<$<PLATFORM_ID:Windows>:BOOST_JSON_NO_LIB>")
    set_target_properties(glyphometry_json PROPERTIES
        EXPORT_NAME json_support POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
endif()

if(GLYPHOMETRY_BUILD_VERIFIER)
    add_library(glyphometry_verifier STATIC
        verifier/area.cpp
        verifier/binding.cpp
        verifier/curve_gap_replay.cpp
        verifier/gap_predicates.cpp
        verifier/gap_replay.cpp
        verifier/paired_clearance.cpp
        verifier/measure_replay.cpp
        verifier/ink_replay.cpp
        verifier/measure_wire.cpp
        verifier/motion_replay.cpp
        verifier/motion_weights_replay.cpp
        verifier/motion_wire.cpp
        verifier/polygon_replay.cpp
        verifier/representation_replay.cpp
        verifier/shape.cpp
        verifier/sweep.cpp
        verifier/winding_replay.cpp
        verifier/wire.cpp
    )
    add_library(glyphometry::verifier ALIAS glyphometry_verifier)
    target_compile_features(glyphometry_verifier PUBLIC cxx_std_20)
    target_include_directories(glyphometry_verifier
        PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
               "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
        PRIVATE src/support)
    # Consumers that inspect a wire document use the same Boost.JSON
    # implementation and its Windows autolink setting as the verifier.
    target_link_libraries(glyphometry_verifier
        PUBLIC Boost::headers glyphometry_json PRIVATE glyphometry_support)
    set_target_properties(glyphometry_verifier PROPERTIES
        EXPORT_NAME verifier POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(glyphometry_verifier PRIVATE -fno-fast-math)
    endif()

    add_library(glyphometry_motion_weights STATIC src/motion/motion_weights.cpp)
    add_library(glyphometry::motion_weights ALIAS glyphometry_motion_weights)
    target_link_libraries(glyphometry_motion_weights PUBLIC glyphometry::verifier)
    set_target_properties(glyphometry_motion_weights PROPERTIES
        EXPORT_NAME motion_weights POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
endif()

if(GLYPHOMETRY_BUILD_CLI OR GLYPHOMETRY_BUILD_FUZZ OR
   (GLYPHOMETRY_BUILD_BENCHMARK AND GLYPHOMETRY_BUILD_VERIFIER))
    add_library(glyphometry_app_common STATIC apps/common/report.cpp apps/common/component_manifest.cpp)
    target_include_directories(glyphometry_app_common PUBLIC apps/common PRIVATE src/support)
    target_link_libraries(glyphometry_app_common PUBLIC glyphometry glyphometry_json)
    set_target_properties(glyphometry_app_common PROPERTIES CXX_EXTENSIONS OFF)
endif()
