/* Settings for building wolfSSL, and code that includes its headers, with
   Visual C++ 6.0. Every VC6 translation unit that uses wolfSSL includes this
   first, so the library and its callers agree on the type layout. */
#ifndef VNK_VC6_WOLFSSL_H
#define VNK_VC6_WOLFSSL_H
/* VC6 rejects the ULL suffix in the limits checks, even in a false branch. */
#define SIZEOF_LONG 4
#define SIZEOF_LONG_LONG 8
/* VC6 has no variadic macros or __declspec(align). Without AES-NI, nothing
   in this build requires more than the natural alignment. */
#define WOLF_NO_VARIADIC_MACROS
#define XALIGNED(x)
/* VC6 has no __declspec(noinline). */
#define WC_NO_INLINE
/* The VC6 runtime has no strtok_s. */
#define USE_WOLF_STRTOK
/* VC6 has _vsnprintf only. wolfSSL wraps it to report truncation. */
#define XVSNPRINTF _vsnprintf
/* wolfio.c formats a socket error with strcpy_s, which VC6 lacks. */
#define strcpy_s(dest, size, src) \
    (strncpy((dest), (src), (size)), (dest)[(size) - 1] = 0, 0)
/* InetPtonA needs Windows Vista (w32swolf.c: IPv4 only, Winsock 1.1). */
#ifdef __cplusplus
extern "C"
#endif
int VnkVC6InetPton(int family, const char *src, void *dst);
#define XINET_PTON(a,b,c) VnkVC6InetPton((a),(b),(c))
/* The Winsock 2 types missing from the VC6 headers (win32s/vc6/nettypes.h). */
#include <stddef.h>
/* uintptr_t and the fixed-width types (win32s/vc6/stdint.h). */
#include <stdint.h>
#include <nettypes.h>
#endif
