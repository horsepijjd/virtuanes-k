#include <wolfssl/options.h>
#include <wolfssl/wolfcrypt/aes.h>
#include "third_party/wolf-aes.h"
#include "virtuanessrc097/KEntropy.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    static const byte ciphertext[] = {
        0x03, 0x88, 0xda, 0xce, 0x60, 0xb6, 0xa3, 0x92,
        0xf3, 0x28, 0xc2, 0xb9, 0x71, 0xb2, 0xfe, 0x78
    };
    static const byte tag[] = {
        0xab, 0x6e, 0x47, 0xd4, 0x2c, 0xec, 0x13, 0xbd,
        0xf5, 0x3a, 0x67, 0xb2, 0x12, 0x57, 0xbd, 0xdf
    };
    const byte key[16] = {0}, iv[12] = {0}, plaintext[16] = {0};
    byte encrypted[16], decrypted[16], actual_tag[16];
    int software = argc == 2 && strcmp(argv[1], "--software") == 0;
    int accelerated;
    int ok;
    Aes *aes;

    if (ConfigureWolfAes() != 0) return 1;
    if (software) cpuid_select_flags(0);
    accelerated = WolfAesAvailable();
    aes = wc_AesNew(NULL, INVALID_DEVID, NULL);
    if (!aes) return 1;
    ok = wc_AesGcmSetKey(aes, key, sizeof key) == 0 &&
        (aes->use_aesni != 0) == accelerated &&
        wc_AesGcmEncrypt(aes, encrypted, plaintext, sizeof plaintext,
            iv, sizeof iv, actual_tag, sizeof actual_tag, NULL, 0) == 0 &&
        memcmp(encrypted, ciphertext, sizeof ciphertext) == 0 &&
        memcmp(actual_tag, tag, sizeof tag) == 0 &&
        wc_AesGcmDecrypt(aes, decrypted, encrypted, sizeof encrypted,
            iv, sizeof iv, actual_tag, sizeof actual_tag, NULL, 0) == 0 &&
        memcmp(decrypted, plaintext, sizeof plaintext) == 0;
    wc_AesDelete(aes, &aes);
    if (!ok) {
        fputs("AES-GCM dispatch or known-answer test failed\n", stderr);
        return 1;
    }
    puts(accelerated ? "PASS AES-GCM (AES-NI)" : "PASS AES-GCM (software)");
    if (WinNetRandomSeed(encrypted, sizeof encrypted) ||
        !memcmp(encrypted, plaintext, sizeof encrypted)) return 1;
    WinNetSetFallbackEntropy(1);
    if (WinNetRandomSeed(decrypted, sizeof decrypted) ||
        !memcmp(decrypted, plaintext, sizeof decrypted) ||
        !memcmp(decrypted, encrypted, sizeof decrypted)) return 1;
    puts("PASS automatic and manual Windows entropy");
    return 0;
}
