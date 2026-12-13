# Both source and binary distributions carry a manifest of the staged bytes.
function(glyphometry_archive stage name destination)
    set(directory "${stage}/${name}")
    file(REAL_PATH "${directory}" canonical_root)
    file(GLOB_RECURSE files LIST_DIRECTORIES false RELATIVE "${directory}" "${directory}/*")
    list(SORT files)
    set(manifest "")
    foreach(path IN LISTS files)
        if(IS_SYMLINK "${directory}/${path}")
            # A native SDK includes relative symlinks to versioned libraries.
            file(READ_SYMLINK "${directory}/${path}" link)
            file(REAL_PATH "${directory}/${path}" resolved)
            cmake_path(IS_PREFIX canonical_root "${resolved}" NORMALIZE internal)
            if(IS_ABSOLUTE "${link}" OR NOT internal OR NOT EXISTS "${resolved}" OR IS_DIRECTORY "${resolved}")
                file(REMOVE_RECURSE "${stage}")
                message(FATAL_ERROR "Refusing to package an unsafe link at ${path}")
            endif()
        endif()
        # Reject renamed key records before creating any distributable archive.
        file(READ "${directory}/${path}" prefix LIMIT 6 HEX)
        string(TOLOWER "${path}" lower_path)
        if(prefix STREQUAL "5459514b4559" OR prefix STREQUAL "5454534b4559" OR
                prefix STREQUAL "474d414b4559" OR lower_path MATCHES "[.](tyq|tts|gma)key$")
            file(REMOVE_RECURSE "${stage}")
            message(FATAL_ERROR "Refusing to package a private font key at ${path}")
        endif()
        file(SHA256 "${directory}/${path}" hash)
        if(prefix STREQUAL "474d414c0001" OR prefix MATCHES "^676d613140" OR
                lower_path MATCHES "[.]gm(a|p|ah|ac)$")
            if(NOT path MATCHES "^(share/glyphometry/)?fixtures/ownership/example[.]gma$" OR
               NOT hash STREQUAL "96eaa9cfa29e4cab5b35eb2e898bbe48d5ac097b7823442403d02bbc9a8f5b0f")
                file(REMOVE_RECURSE "${stage}")
                message(FATAL_ERROR "Refusing to package an approval list or receipt at ${path}")
            endif()
        endif()
        if(prefix STREQUAL "474d4f570001" OR lower_path MATCHES "[.]gmow$")
            if(NOT path MATCHES "^(share/glyphometry/)?fixtures/ownership/example[.]gmow$" OR
               NOT hash STREQUAL "0f89b52c42bb893d021c7b601cd4f93627a239f383f519f5bdd9ac5a6fb71ca1")
                file(REMOVE_RECURSE "${stage}")
                message(FATAL_ERROR "Refusing to package a customer claim at ${path}")
            endif()
        endif()
        # Only the independently generated public TTS fixture belongs
        # in source and native distributions, even after a local rename.
        if(prefix STREQUAL "545453464e54" OR lower_path MATCHES "[.]tts$")
            if(NOT path MATCHES "^(share/glyphometry/)?fixtures/tts/parcel[.]tts$" OR
               NOT hash STREQUAL "05cfbba6a0f9bd9569956cf99f15029de7959d2a78966d2052832f15c04822c6")
                file(REMOVE_RECURSE "${stage}")
                message(FATAL_ERROR "Refusing to package a private delivery at ${path}")
            endif()
        endif()
        string(APPEND manifest "${hash}  ${path}\n")
    endforeach()
    file(WRITE "${directory}/SHA256SUMS" "${manifest}")

    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${stage}/package.zip" --format=zip "${name}"
        WORKING_DIRECTORY "${stage}" COMMAND_ERROR_IS_FATAL ANY)
    file(RENAME "${stage}/package.zip" "${destination}")
    file(REMOVE_RECURSE "${stage}")
    file(SHA256 "${destination}" archive_hash)
    message(STATUS "${archive_hash}  ${destination}")
endfunction()
