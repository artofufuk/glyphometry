cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/distribution.cmake")

# Exercise the same final archive check for a renamed encrypted test key.
string(RANDOM LENGTH 12 nonce)
set(stage "${CMAKE_CURRENT_BINARY_DIR}/key-check-${nonce}")
file(MAKE_DIRECTORY "${stage}/fixture")
configure_file("${KEY_FILE}" "${stage}/fixture/profile.json" COPYONLY)
glyphometry_archive("${stage}" fixture "${CMAKE_CURRENT_BINARY_DIR}/unexpected.zip")
