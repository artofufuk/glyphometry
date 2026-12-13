# TTS requires the provider's RFC 9180 API. TYQ alone still supports OpenSSL 3.0.
set(_tts_default OFF)
if(GLYPHOMETRY_BUILD_TYQ)
    include(CheckCXXSourceCompiles)
    include(CMakePushCheckState)
    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_LIBRARIES OpenSSL::Crypto)
    check_cxx_source_compiles([=[
        #include <openssl/hpke.h>
        int main() {
            OSSL_HPKE_SUITE suite = {OSSL_HPKE_KEM_ID_X25519, OSSL_HPKE_KDF_ID_HKDF_SHA256,
                                     OSSL_HPKE_AEAD_ID_AES_GCM_256};
            return OSSL_HPKE_suite_check(suite) != 1;
        }
    ]=] GLYPHOMETRY_HAS_HPKE)
    cmake_pop_check_state()
    if(glyphometry_standalone AND GLYPHOMETRY_BUILD_CLI AND GLYPHOMETRY_HAS_HPKE)
        set(_tts_default ON)
    endif()
endif()
option(GLYPHOMETRY_BUILD_TTS "Enable encrypted TTS deliveries (OpenSSL 3.2+ HPKE)" ${_tts_default})
unset(_tts_default)

if(GLYPHOMETRY_BUILD_TTS)
    if(NOT GLYPHOMETRY_BUILD_TYQ OR NOT GLYPHOMETRY_HAS_HPKE)
        message(FATAL_ERROR "TTS requires GLYPHOMETRY_BUILD_TYQ and OpenSSL 3.2+ with HPKE")
    endif()
    add_library(glyphometry_tts STATIC src/tts/format.cpp)
    add_library(glyphometry::tts ALIAS glyphometry_tts)
    target_include_directories(glyphometry_tts PRIVATE src/tyq src/support)
    target_link_libraries(glyphometry_tts PUBLIC glyphometry::tyq PRIVATE OpenSSL::Crypto)
    set_target_properties(glyphometry_tts PROPERTIES EXPORT_NAME tts
        POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
    install(TARGETS glyphometry_tts EXPORT glyphometryTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    install(FILES include/glyphometry/tts.hpp DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/glyphometry")
    if(GLYPHOMETRY_BUILD_CLI)
        glyphometry_program(glyphometry_tts_cli glyphometry-tts apps/tts/main.cpp
            apps/tyq/output.cpp apps/tyq/password.cpp)
        target_include_directories(glyphometry_tts_cli PRIVATE apps/tyq src/tyq)
        target_link_libraries(glyphometry_tts_cli PRIVATE glyphometry::tts OpenSSL::Crypto)
    endif()
endif()
