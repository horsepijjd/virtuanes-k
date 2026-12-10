#ifndef VIRTUANES_K_ENTROPY_H
#define VIRTUANES_K_ENTROPY_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

int WinNetRandomSeed(unsigned char *out, unsigned int size);
void WinNetSetFallbackEntropy(int enabled);
HMODULE WinNetSystemLibrary(const char *name);

#ifdef __cplusplus
}
#endif
#endif
