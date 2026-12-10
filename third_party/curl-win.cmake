# HTTPS randomness comes from wolfSSL. Omit curl's unused no-TLS Windows
# random provider, preserving its Windows error formatting in the same file.
include_directories(BEFORE "${WOLFSSL_OPTIONS_DIR}")

function(curl_disable_windows_random)
    set_source_files_properties("${PROJECT_SOURCE_DIR}/lib/curlx/winapi.c"
        TARGET_DIRECTORY libcurl_static PROPERTIES COMPILE_DEFINITIONS WITHOUT_LIBCURL)
endfunction()
cmake_language(DEFER CALL curl_disable_windows_random)
