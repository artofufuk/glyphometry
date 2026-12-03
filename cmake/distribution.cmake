# Both source and binary distributions carry a manifest of the staged bytes.
function(glyphometry_archive stage name destination)
    set(directory "${stage}/${name}")
    file(GLOB_RECURSE files LIST_DIRECTORIES false RELATIVE "${directory}" "${directory}/*")
    list(SORT files)
    set(manifest "")
    foreach(path IN LISTS files)
        file(SHA256 "${directory}/${path}" hash)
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
