#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#if _MSC_VER >= 1400
#include <intrin.h>
#endif
#include <string.h>
#ifdef VNK_WOLFSSL
#include <wolfssl/options.h>
#include <wolfssl/ssl.h>
#define HAVE_ENTROPY_MEMUSE
#include <wolfssl/wolfcrypt/wolfentropy.h>
#endif
#include "KEntropy.h"

#ifndef CRYPT_SILENT
#define CRYPT_SILENT 0x40
#endif

HMODULE WinNetSystemLibrary(const char *name)
{
    char path[MAX_PATH];
    UINT length = GetSystemDirectoryA(path, sizeof path);
    if (!length || length >= sizeof path || strlen(name) + 2 > sizeof path - length)
        return NULL;
    path[length++] = '\\';
    strcpy(path + length, name);
    return LoadLibraryA(path);
}

static int system_seed(unsigned char *out, unsigned int size)
{
    typedef LONG (WINAPI *CngRandom)(void *, unsigned char *, ULONG, ULONG);
    typedef BOOLEAN (WINAPI *SystemRandom)(void *, ULONG);
    typedef BOOL (WINAPI *Acquire)(HCRYPTPROV *, LPCSTR, LPCSTR, DWORD, DWORD);
    typedef BOOL (WINAPI *Generate)(HCRYPTPROV, DWORD, BYTE *);
    typedef BOOL (WINAPI *Release)(HCRYPTPROV, DWORD);
    HMODULE dll = WinNetSystemLibrary("bcrypt.dll");
    int ok = 0;
    if (dll) {
        CngRandom random = (CngRandom)GetProcAddress(dll, "BCryptGenRandom");
        /* BCRYPT_USE_SYSTEM_PREFERRED_RNG */
        ok = random && random(NULL, out, size, 2) >= 0;
        FreeLibrary(dll);
        if (ok) return 1;
    }
    dll = WinNetSystemLibrary("advapi32.dll");
    if (dll) {
        SystemRandom random = (SystemRandom)GetProcAddress(dll, "SystemFunction036");
        ok = random && random(out, size);
        if (!ok) {
            HCRYPTPROV provider;
            Acquire acquire = (Acquire)GetProcAddress(dll, "CryptAcquireContextA");
            Generate generate = (Generate)GetProcAddress(dll, "CryptGenRandom");
            Release release = (Release)GetProcAddress(dll, "CryptReleaseContext");
            if (acquire && generate && release &&
                acquire(&provider, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT | CRYPT_SILENT)) {
                ok = generate(provider, size, out);
                release(provider, 0);
            }
        }
        FreeLibrary(dll);
    }
    return ok;
}

/* Legacy x86 processors may lack CPUID. */
#ifdef _M_IX86
static int has_cpuid(void)
{
    unsigned changed;
    __asm {
        pushfd
        pop eax
        mov ecx,eax
        xor eax,0200000h
        push eax
        popfd
        pushfd
        pop eax
        push ecx
        popfd
        xor eax,ecx
        mov changed,eax
    }
    return (changed & (1u << 21)) != 0;
}

#endif

static int cpu_features(int cpu[4])
{
#ifdef _M_IX86
    if (!has_cpuid()) return 0;
#endif
#if _MSC_VER >= 1400
    __cpuid(cpu, 0);
    if (cpu[0] < 1) return 0;
    __cpuid(cpu, 1);
#else
    __asm {
        xor eax,eax
        cpuid
        test eax,eax
        jz no_leaf
        mov eax,1
        cpuid
        mov eax,cpu
        mov [eax+8],ecx
        mov [eax+12],edx
    }
#endif
    return 1;
#if _MSC_VER < 1400
no_leaf:
    return 0;
#endif
}

static int hardware_random(unsigned *value)
{
#if _MSC_VER >= 1700
    return _rdrand32_step(value);
#else
    unsigned ok;
    __asm {
        _emit 0x0f
        _emit 0xc7
        _emit 0xf0
        mov ecx,value
        mov [ecx],eax
        sbb eax,eax
        mov ok,eax
    }
    return ok != 0;
#endif
}

static int hardware_seed(unsigned char *out, unsigned int size)
{
    int cpu[4];
    unsigned value = 0, previous = 0, count, i;
    int have_previous = 0;
    if (!cpu_features(cpu) || !(cpu[2] & (1u << 30))) return 0;
    while (size) {
        for (i = 0; i < 10; ++i)
            if (hardware_random(&value) && (!have_previous || value != previous)) break;
        if (i == 10) return 0;
        previous = value;
        have_previous = 1;
        count = size < sizeof value ? size : sizeof value;
        memcpy(out, &value, count);
        out += count;
        size -= count;
    }
    return 1;
}

#ifdef VNK_WOLFSSL
static int timing_uses_tsc;

unsigned __int64 WinNetEntropyClock(void)
{
    LARGE_INTEGER counter;
    if (timing_uses_tsc) return __rdtsc();
    return QueryPerformanceCounter(&counter) ? counter.QuadPart : 0;
}

static int timing_seed(unsigned char *out, unsigned int size)
{
    static volatile LONG busy;
    LARGE_INTEGER frequency, counter;
    int result, cpu[4];
    int qpc = QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0 &&
              QueryPerformanceCounter(&counter);
    int tsc = cpu_features(cpu) && (cpu[3] & (1u << 4));
    if (!qpc && !tsc) return 0;
    while (InterlockedExchange(&busy, 1)) Sleep(0);
    timing_uses_tsc = tsc && (!qpc || frequency.QuadPart < 10000000);
    result = Entropy_Init();
    if (result == 0) result = wc_Entropy_Get(MAX_ENTROPY_BITS, out, size);
    Entropy_Final();
    InterlockedExchange(&busy, 0);
    return result == 0;
}

static volatile LONG fallback_entropy;

void WinNetSetFallbackEntropy(int enabled)
{
    InterlockedExchange(&fallback_entropy, enabled);
}
#endif

typedef int (*SeedSource)(unsigned char *, unsigned int);

static int seed_from(unsigned char *out, unsigned int size,
                     SeedSource system, SeedSource hardware, SeedSource timing)
{
    volatile unsigned char *p = out;
    if (!size || (system && system(out, size)) || hardware(out, size) || (timing && timing(out, size)))
        return 0;
    while (size--) *p++ = 0;
    return -1;
}

#ifdef VNK_W32S
/* Windows NT 3.1 and Win32s have no CryptoAPI and old CPUs no RDRAND, and the Win32s build has no
   wolfSSL. The UDP session id (the only user there) then comes from timer jitter and system state
   mixed with a 64-bit finalizer: unpredictable enough to tell sessions apart, not key material. */
static unsigned __int64 mix64(unsigned __int64 x)
{
    x ^= x >> 30; x *= 0xBF58476D1CE4E5B9ui64;
    x ^= x >> 27; x *= 0x94D049BB133111EBui64;
    return x ^ (x >> 31);
}

static unsigned __int64 w32s_clock(void)
{
    LARGE_INTEGER counter;
    if (QueryPerformanceCounter(&counter) && counter.QuadPart) return (unsigned __int64)counter.QuadPart;
    return GetTickCount();
}

static int w32s_seed(unsigned char *out, unsigned int size)
{
    static unsigned __int64 state;
    MEMORYSTATUS memory;
    SYSTEMTIME time;
    POINT cursor;
    unsigned int i, round;
    memory.dwLength = sizeof(memory);
    GlobalMemoryStatus(&memory);
    GetSystemTime(&time);
    if (!GetCursorPos(&cursor)) cursor.x = cursor.y = 0;
    state ^= mix64(w32s_clock() ^ ((unsigned __int64)GetCurrentProcessId() << 32) ^ GetTickCount());
    state ^= mix64(((unsigned __int64)memory.dwAvailPhys << 20) ^ memory.dwAvailPageFile ^ ((unsigned __int64)(size_t)&round << 16));
    state ^= mix64(((unsigned __int64)time.wMilliseconds << 48) ^ ((unsigned __int64)time.wSecond << 40) ^ ((unsigned __int64)cursor.x << 16) ^ cursor.y);
    for (round = 0; round < 64; ++round) {
        unsigned __int64 before = w32s_clock(), after;
        volatile unsigned int spin = 0;
        for (i = 0; i < 200 + (unsigned int)(state & 255); ++i) spin += i;
        after = w32s_clock();
        state = mix64(state ^ (after - before) ^ (after << 17) ^ spin);
    }
    for (i = 0; i < size; ++i) {
        if (!(i & 7)) state = mix64(state + 0x9E3779B97F4A7C15ui64 + w32s_clock());
        out[i] = (unsigned char)(state >> ((i & 7) * 8));
    }
    return 1;
}
#endif

int WinNetRandomSeed(unsigned char *out, unsigned int size)
{
#ifdef VNK_WOLFSSL
    SeedSource system = InterlockedCompareExchange(&fallback_entropy, 0, 0) ? NULL : system_seed;
    return seed_from(out, size, system, hardware_seed, timing_seed);
#elif defined(VNK_W32S)
    return seed_from(out, size, system_seed, hardware_seed, w32s_seed);
#else
    return seed_from(out, size, system_seed, hardware_seed, NULL);
#endif
}

#ifdef VNK_WOLFSSL
/* Keep the certificate store optional at process load time as well. */
int WinNetLoadRoots(WOLFSSL_CTX *context)
{
    typedef HCERTSTORE (WINAPI *Open)(HCRYPTPROV_LEGACY, LPCSTR);
    typedef PCCERT_CONTEXT (WINAPI *Next)(HCERTSTORE, PCCERT_CONTEXT);
    typedef BOOL (WINAPI *Close)(HCERTSTORE, DWORD);
    typedef BOOL (WINAPI *FreeCertificate)(PCCERT_CONTEXT);
    static const char *const stores[] = {"ROOT", "CA"};
    HMODULE dll = WinNetSystemLibrary("crypt32.dll");
    int loaded = 0;
    if (dll) {
        Open open = (Open)GetProcAddress(dll, "CertOpenSystemStoreA");
        Next next = (Next)GetProcAddress(dll, "CertEnumCertificatesInStore");
        Close close = (Close)GetProcAddress(dll, "CertCloseStore");
        FreeCertificate free_certificate = (FreeCertificate)GetProcAddress(dll, "CertFreeCertificateContext");
        unsigned i;
        for (i = 0; open && next && close && i < sizeof stores / sizeof stores[0]; ++i) {
            HCERTSTORE store = open(0, stores[i]);
            if (store) {
                PCCERT_CONTEXT cert = NULL;
                while ((cert = next(store, cert)) != NULL) {
                    if ((cert->dwCertEncodingType & X509_ASN_ENCODING) &&
                        (!context || wolfSSL_CTX_load_verify_buffer(context, cert->pbCertEncoded,
                            cert->cbCertEncoded, WOLFSSL_FILETYPE_ASN1) == WOLFSSL_SUCCESS)) {
                        loaded = 1;
                        if (!context && free_certificate) {
                            free_certificate(cert);
                            break;
                        }
                    }
                }
                close(store, 0);
            }
            /* Require a usable ROOT store before adding the Windows intermediates. */
            if (!loaded || !context) break;
        }
        FreeLibrary(dll);
    }
    return loaded;
}
#endif
