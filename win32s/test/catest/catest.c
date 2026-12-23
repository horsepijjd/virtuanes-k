/* Checks the Win32s build's managed CA store (KCa.c): CACERT.PEM next to the program when present,
   the built-in snapshot otherwise. Prints one line per check; exit code = number of failures. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <wolfssl/options.h>
#include <wolfssl/ssl.h>
#include "KCa.h"

static int check(const char* name, const char* file, int format, int expect)
{
    WOLFSSL_CTX* ctx = wolfSSL_CTX_new(wolfTLSv1_3_client_method());
    WOLFSSL_CERT_MANAGER* cm;
    int loaded, ok;
    if (!ctx) { printf("%s: no context\n", name); return 1; }
    loaded = KLoadRoots(ctx, 1, 0);
    cm = wolfSSL_CTX_GetCertManager(ctx);
    ok = cm && wolfSSL_CertManagerVerify(cm, file, format) == WOLFSSL_SUCCESS;
    printf("%s: roots loaded %d, %s %s (expected %s) -> %s\n", name, loaded, file, ok ? "verifies" : "does not verify",
           expect ? "verifies" : "does not verify", ok == expect ? "PASS" : "FAIL");
    wolfSSL_CTX_free(ctx);
    return ok == expect ? 0 : 1;
}

int main(int argc, char** argv)
{
    int failures = 0, withFile = argc > 1 && argv[1][0] == '1';
    wolfSSL_Init();
    printf("%s\n", KRootUpdateStatus());
    if (withFile) {
        failures += check("CACERT.PEM present", "leaf.pem", WOLFSSL_FILETYPE_PEM, 1);
        failures += check("CACERT.PEM present", "mozroot.der", WOLFSSL_FILETYPE_ASN1, 0);
    } else {
        failures += check("no CACERT.PEM", "leaf.pem", WOLFSSL_FILETYPE_PEM, 0);
        failures += check("no CACERT.PEM", "mozroot.der", WOLFSSL_FILETYPE_ASN1, 1);
    }
    wolfSSL_Cleanup();
    return failures;
}

/* w32srt's W32sEntry refers to it; this console test enters at mainCRTStartup. */
void WinMainCRTStartup(void) {}
