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

# The same detached record approved by a second, independent CryptoKit key.
set(list "${FIXTURES}/ownership/example.gma")
file(STRINGS "${FIXTURES}/ownership/authority.txt" authority)
execute_process(COMMAND "${CLI}" start-approval "${publisher}" "${authority}" "${list}"
    OUTPUT_VARIABLE pin OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT pin STREQUAL "gma1@${publisher}@${authority}@1@d8e3e6daf763f57489b2377e03cfc34c6a699db3e40439f0f864cf4507c198b7")
    message(FATAL_ERROR "Unexpected approval checkpoint")
endif()
string(RANDOM LENGTH 16 nonce)
set(proof "${CMAKE_CURRENT_BINARY_DIR}/sample-${nonce}.gmp")
execute_process(COMMAND "${CLI}" prove "${pin}" "${list}" "${proof}" "${source}" "${record}"
    OUTPUT_VARIABLE ticket OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CLI}" approved "${pin}" "${ticket}" "${proof}" "${source}" "${record}"
    OUTPUT_VARIABLE report COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE "${proof}")
string(JSON valid GET "${report}" approvalVerified)
if(NOT valid OR NOT ticket STREQUAL "gmc1@061ca1fc1e66b1e03133eec38605dd1abe2de7c5582041b79f74d5f72a9d90aa")
    message(FATAL_ERROR "Unexpected approval ticket")
endif()
