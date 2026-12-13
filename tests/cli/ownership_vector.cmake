cmake_minimum_required(VERSION 3.20)
# Detached signature from Apple CryptoKit. Only the public inputs remain.
file(STRINGS "${FIXTURES}/ownership/publisher.txt" publisher)
set(source "${FIXTURES}/components/before.ttf")
set(record "${FIXTURES}/ownership/example.gmow")
file(SHA256 "${source}" hash)
execute_process(COMMAND "${CLI}" owner "${publisher}@${hash}" "${source}" "${record}"
    OUTPUT_VARIABLE result COMMAND_ERROR_IS_FATAL ANY)
string(JSON claim GET "${result}" owner)
string(JSON serial GET "${result}" copyId)
string(JSON issuer GET "${result}" publisher)
string(JSON pinned GET "${result}" fontPinned)
string(JSON signature GET "${result}" signatureVerified)
string(JSON embedded GET "${result}" embedded)
string(JSON digest GET "${result}" recordSha256)
if(NOT issuer STREQUAL publisher OR NOT pinned OR NOT signature OR embedded OR
   NOT claim STREQUAL "Fixture ıİ" OR NOT serial STREQUAL "e1428d116d9d40e8a42ab8ccd1b69504" OR
   NOT digest STREQUAL "0f89b52c42bb893d021c7b601cd4f93627a239f383f519f5bdd9ac5a6fb71ca1")
    message(FATAL_ERROR "Unexpected owner record")
endif()
