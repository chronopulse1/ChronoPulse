# Release labels may carry a suffix (for example, 15.8p). CMake's project
# VERSION and native executable/bundle version fields accept only numbers.
# Keep the full label for the UI and extract its numeric part explicitly.
function(chronopulse_parse_version display_version numeric_output)
    if(NOT "${display_version}" MATCHES
            "^([0-9]+\\.[0-9]+(\\.[0-9]+)?(\\.[0-9]+)?)([A-Za-z][A-Za-z0-9]*)?$")
        message(FATAL_ERROR
            "Invalid ChronoPulseVersion '${display_version}': expected two to "
            "four numeric components and an optional letter suffix.")
    endif()
    set(${numeric_output} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()
