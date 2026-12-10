#ifndef VNK_WOLF_AES_H
#define VNK_WOLF_AES_H

#include <windows.h>
#include <intrin.h>
#include <wolfssl/wolfcrypt/cpuid.h>

#ifndef _WIN64
#include <malloc.h>
#include <wolfssl/wolfcrypt/memory.h>

static void *WolfAesMalloc(size_t size)
{
    return _aligned_malloc(size, 16);
}

static void *WolfAesRealloc(void *ptr, size_t size)
{
    return _aligned_realloc(ptr, size, 16);
}
#endif

#ifdef _WIN64
static int WolfAesGcmInstructions(void)
{
    int registers[4];
    const unsigned int gcm_features = (1u << 1) | (1u << 9); /* PCLMULQDQ, SSSE3 */
    __cpuid(registers, 1);
    return ((unsigned int)registers[2] & gcm_features) == gcm_features;
}
#endif

static int WolfAesAvailable(void)
{
    return IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE) &&
#ifdef _WIN64
        WolfAesGcmInstructions() &&
#endif
        IS_INTEL_AESNI(cpuid_get_flags());
}

static int ConfigureWolfAes(void)
{
    if (!IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE)) {
        cpuid_select_flags(0);
    }
#ifdef _WIN64
    else if (!WolfAesGcmInstructions()) {
        (void)cpuid_get_flags();
        cpuid_clear_flag(CPUID_AESNI);
    }
    return 0;
#else
    /* The i386 assembly requires a 16-byte-aligned expanded AES key. */
    return wolfSSL_SetAllocators(WolfAesMalloc, _aligned_free, WolfAesRealloc);
#endif
}

#endif
