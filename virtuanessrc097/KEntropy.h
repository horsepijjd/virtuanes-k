#ifndef VIRTUANES_K_ENTROPY_H
#define VIRTUANES_K_ENTROPY_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

int WinNetRandomSeed(unsigned char *out, unsigned int size);
void WinNetSetFallbackEntropy(int enabled);
HMODULE WinNetSystemLibrary(const char *name);
#ifdef VNK_W32S
/* The Win32s build has no CryptoAPI or RDRAND: key seeds come from wolfSSL's timing entropy, collected once by WinNetEntropyPrepare before a connection. WinNetWeakSeed (timer jitter) is only for the UDP session id. */
int WinNetEntropyPrepare(void);
int WinNetWeakSeed(unsigned char *out, unsigned int size);
#endif

#ifdef __cplusplus
}
#endif
#endif
