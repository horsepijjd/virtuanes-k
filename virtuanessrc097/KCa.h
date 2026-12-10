#ifndef VIRTUANES_K_CA_H
#define VIRTUANES_K_CA_H

#include <wolfssl/ssl.h>

#ifdef __cplusplus
extern "C" {
#endif

int WinNetLoadRoots(WOLFSSL_CTX *context);
int KNetTlsReady(void);
int KLoadRoots(WOLFSSL_CTX *context, int managed, int interval);
void KUpdateRoots(int interval, int manual);
const char *KRootUpdateStatus(void);

#ifdef __cplusplus
}
#endif
#endif
