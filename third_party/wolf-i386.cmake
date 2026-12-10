# The pinned wolfSSL has i386 AES block routines and x86-64 bulk GCM routines.
# Keep its portable GCM and GHASH around the runtime-dispatched i386 AES block
# operations. Generate the adapted source in the build tree.
function(use_i386_gcm)
    set(original "wolfcrypt/src/aes.c")
    get_target_property(sources wolfssl SOURCES)
    list(FIND sources "${original}" index)
    if(index EQUAL -1)
        message(FATAL_ERROR "wolfSSL AES source path changed")
    endif()
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/${original}" source)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    set(key_guard "#if defined(WOLFSSL_AESNI) && defined(GCM_TABLE_4BIT)\n            if (aes->use_aesni)")
    set(bulk_guard "#ifdef WOLFSSL_AESNI\n    if (aes->use_aesni) {\n#ifdef HAVE_INTEL_AVX512\n        if ((sz >= WC_AES_BLOCK_SIZE * WC_VAES_GCM_MIN_BLOCKS)")
    foreach(guard IN ITEMS "${key_guard}" "${bulk_guard}")
        string(FIND "${source}" "${guard}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR "wolfSSL AES-GCM dispatch changed. Review the i386 source adaptation.")
        endif()
    endforeach()
    string(REPLACE "${key_guard}" "#if 0 /* i386 uses the portable GHASH table */\n            if (aes->use_aesni)" source "${source}")
    string(REPLACE "#ifdef WOLFSSL_AESNI\n    if (aes->use_aesni) {\n#ifdef HAVE_INTEL_AVX512\n        if ((sz >= WC_AES_BLOCK_SIZE * WC_VAES_GCM_MIN_BLOCKS)"
        "#if 0 /* i386 uses the portable GCM loop */\n    if (aes->use_aesni) {\n#ifdef HAVE_INTEL_AVX512\n        if ((sz >= WC_AES_BLOCK_SIZE * WC_VAES_GCM_MIN_BLOCKS)" source "${source}")
    set(key_dispatch "        if (haveAESNI\n")
    string(FIND "${source}" "${key_dispatch}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "wolfSSL AES-NI key dispatch changed")
    endif()
    # Retain the software fallback for an Aes supplied at an unaligned address.
    string(REPLACE "${key_dispatch}"
        "        if (haveAESNI && ((wc_ptr_t)aes->key % AESNI_ALIGN) == 0\n" source "${source}")
    set(adapted "${CMAKE_CURRENT_BINARY_DIR}/aes-i386.c")
    # Configure only updates the timestamp when the adapted source changes.
    file(CONFIGURE OUTPUT "${adapted}" CONTENT "@source@" @ONLY)
    list(REMOVE_AT sources "${index}")
    list(INSERT sources "${index}" "${adapted}")
    set_property(TARGET wolfssl PROPERTY SOURCES "${sources}")
endfunction()

cmake_language(DEFER CALL use_i386_gcm)
