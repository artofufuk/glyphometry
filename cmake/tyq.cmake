# Optional signed publications. A core-only install requires no cryptography provider.
set(_tyq_default OFF)
if(glyphometry_standalone AND GLYPHOMETRY_BUILD_CLI AND NOT DEFINED GLYPHOMETRY_BUILD_TYQ)
    find_package(OpenSSL 3 QUIET COMPONENTS Crypto)
    if(OpenSSL_FOUND OR OPENSSL_FOUND)
        set(_tyq_default ON)
    endif()
endif()
option(GLYPHOMETRY_BUILD_TYQ "Build the signed TYQ font runtime (OpenSSL 3+)" ${_tyq_default})
unset(_tyq_default)

if(GLYPHOMETRY_BUILD_TYQ)
    find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
    add_library(glyphometry_tyq STATIC src/tyq/address.cpp src/tyq/crypto.cpp src/tyq/curve.cpp
        src/tyq/approval.cpp src/tyq/ownership.cpp src/tyq/format.cpp src/tyq/patch.cpp src/tyq/profile.cpp)
    add_library(glyphometry::tyq ALIAS glyphometry_tyq)
    target_link_libraries(glyphometry_tyq PUBLIC glyphometry PRIVATE OpenSSL::Crypto)
    target_include_directories(glyphometry_tyq PRIVATE src/font src/support)
    set_target_properties(glyphometry_tyq PROPERTIES EXPORT_NAME tyq
        POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
    install(TARGETS glyphometry_tyq EXPORT glyphometryTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    install(FILES include/glyphometry/tyq.hpp include/glyphometry/ownership.hpp
        include/glyphometry/approval.hpp DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/glyphometry")

    if(GLYPHOMETRY_BUILD_CLI)
        add_library(glyphometry_publications STATIC apps/tyq/bridge.cpp apps/tyq/preview.cpp)
        target_include_directories(glyphometry_publications PUBLIC apps/tyq PRIVATE src/support)
        target_link_libraries(glyphometry_publications PUBLIC glyphometry_tyq glyphometry_design_tools)
        target_compile_definitions(glyphometry_mcp PRIVATE GLYPHOMETRY_TYQ)
        glyphometry_program(glyphometry_tyq_cli glyphometry-tyq apps/tyq/main.cpp
            apps/tyq/approval_cli.cpp apps/tyq/output.cpp apps/tyq/password.cpp)
        target_link_libraries(glyphometry_tyq_cli PRIVATE glyphometry_publications OpenSSL::Crypto)
        target_include_directories(glyphometry_tyq_cli PRIVATE src/tyq)
    endif()
endif()
