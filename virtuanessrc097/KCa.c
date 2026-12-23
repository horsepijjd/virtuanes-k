#if defined(VNK_WOLFSSL) && defined(VNK_W32S)
/* The Win32s build has no libcurl: no CACERT.PEM download. A CACERT.PEM next to the program is still used
   for certificate checks (public hosts and directories); the Windows certificate store is used when
   crypt32.dll exists (Windows 95 with Internet Explorer, never on Win32s or NT 3.1). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <wolfssl/options.h>
#include "KCa.h"

const char *KRootUpdateStatus(void)
{
    return "The Win32s build cannot download CACERT.PEM. Copy it next to the program.";
}

void KUpdateRoots(int interval, int manual)
{
    (void)interval;
    (void)manual;
}

int KLoadRoots(WOLFSSL_CTX *context, int managed, int interval)
{
    char path[MAX_PATH + 16];
    char *slash;
    DWORD length;
    (void)interval;
    if (!managed && WinNetLoadRoots(context)) return 1;
    length = GetModuleFileNameA(NULL, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return 0;
    slash = strrchr(path, '\\');
    if (!slash) return 0;
    strcpy(slash + 1, "CACERT.PEM");
    return wolfSSL_CTX_load_verify_locations(context, path, NULL) == WOLFSSL_SUCCESS;
}
#elif defined(VNK_WOLFSSL)
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <io.h>
#include <process.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utime.h>
#include <time.h>
#include <curl/curl.h>
#include <wolfssl/options.h>
#include "KCa.h"
#include "rootca.h"

#define access _access
#define F_OK 0
#define utimbuf _utimbuf
#define utime _utime

enum { CA_IDLE, CA_BUSY, CA_FAILED, CA_CURRENT, CA_UPDATED };
static volatile LONG status;
static volatile LONG updating;
static time_t next_background_check;

static void set_status(int value)
{
    InterlockedExchange(&status, value);
}

const char *KRootUpdateStatus(void)
{
    static const char *const messages[] = {
        "", "Checking CA bundle...", "Could not download the CA bundle.",
        "CACERT.PEM is current.", "CACERT.PEM updated."
    };
    return messages[InterlockedCompareExchange(&status, 0, 0)];
}

/* Keep the bundle next to the executable and VirtuaNES.ini. */
static int config_path(char *out, size_t size, const char *name)
{
    char *file;
    DWORD length = GetModuleFileNameA(NULL, out, (DWORD)size);
    if (!length || length >= size) return 0;
    file = strrchr(out, '\\');
    if (!file || (size_t)(file - out) + 1 + strlen(name) >= size) return 0;
    strcpy(file + 1, name);
    return 1;
}

static int trust_path(WOLFSSL_CTX *context, const char *path)
{
    const unsigned char *p = fallback_ca;
    size_t left = sizeof fallback_ca;
    if (access(path, F_OK) == 0)
        return wolfSSL_CTX_load_verify_locations(context, path, NULL) == WOLFSSL_SUCCESS;
    while (left > 2) {
        unsigned int length = (p[0] << 8) | p[1];
        if (!length || length > left - 2 ||
            wolfSSL_CTX_load_verify_buffer(context, p + 2, length, WOLFSSL_FILETYPE_ASN1) != WOLFSSL_SUCCESS)
            return 0;
        p += 2 + length;
        left -= 2 + length;
    }
    return left == 0;
}

static CURLcode tls_roots(CURL *curl, void *context, void *path)
{
    (void)curl;
    return trust_path(context, path) ? CURLE_OK : CURLE_SSL_CACERT_BADFILE;
}

typedef struct {
    FILE *output;
    size_t remaining;
} Download;

static size_t save_chunk(char *data, size_t size, size_t count, void *dest)
{
    Download *download = dest;
    size_t length;
    if (!size || count > download->remaining / size) return 0;
    length = size * count;
    download->remaining -= length;
    return fwrite(data, 1, length, download->output);
}

static int same_bundle(const char *left, const char *right)
{
    unsigned char a[512], b[512];
    size_t len, other;
    int same = 0;
    FILE *first = fopen(left, "rb"), *second = fopen(right, "rb");
    if (first && second) {
        do {
            len = fread(a, 1, sizeof a, first);
            other = fread(b, 1, sizeof b, second);
            same = len == other && memcmp(a, b, len) == 0;
        } while (same && len == sizeof a);
        if (ferror(first) || ferror(second)) same = 0;
    }
    if (first) fclose(first);
    if (second) fclose(second);
    return same;
}

static void update_bundle(int interval, int manual)
{
    char path[1024], pending[1024], checked[1024];
    char pending_name[32];
    struct stat stamp, existing;
    struct utimbuf date;
    int has_existing, ok = 0;
    CURLcode result;
    curl_off_t remote = -1;
    long code = 0, unmodified = 0;
    WOLFSSL_CTX *validator;
    CURL *curl;
    Download download;
    if (!manual && interval == 2) return;
    sprintf(pending_name, "CACERT.NEW.%lu", (unsigned long)GetCurrentProcessId());
    if (!config_path(path, sizeof path, "CACERT.PEM") ||
        !config_path(pending, sizeof pending, pending_name) ||
        !config_path(checked, sizeof checked, "CACERT.TIM")) return;
    has_existing = stat(path, &existing) == 0;
    if (!manual && has_existing && !stat(checked, &stamp) &&
        difftime(time(NULL), stamp.st_mtime) < (interval == 1 ? 7 : 30) * 86400.0)
        return;
    set_status(CA_BUSY);
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        set_status(CA_FAILED);
        return;
    }
    curl = curl_easy_init();
    if (!curl) goto cleanup;
    download.output = fopen(pending, "wb");
    if (!download.output) goto cleanup;
    download.remaining = 512u * 1024u;
    curl_easy_setopt(curl, CURLOPT_URL, "https://curl.se/ca/cacert.pem");
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_3 | CURL_SSLVERSION_MAX_TLSv1_3);
    curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, tls_roots);
    curl_easy_setopt(curl, CURLOPT_SSL_CTX_DATA, path);
    curl_easy_setopt(curl, CURLOPT_CAINFO, NULL);
    curl_easy_setopt(curl, CURLOPT_CAPATH, NULL);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FILETIME, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, save_chunk);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &download);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "VirtuaNES-K/0.97");
    if (has_existing) {
        curl_easy_setopt(curl, CURLOPT_TIMECONDITION, CURL_TIMECOND_IFMODSINCE);
        curl_easy_setopt(curl, CURLOPT_TIMEVALUE_LARGE, (curl_off_t)existing.st_mtime);
    }
    result = curl_easy_perform(curl);
    if (fclose(download.output) != 0 || result != CURLE_OK) goto cleanup;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_getinfo(curl, CURLINFO_CONDITION_UNMET, &unmodified);
    if (code == 304 || unmodified) {
        set_status(CA_CURRENT);
        ok = 1;
        goto cleanup;
    }
    if (code != 200) goto cleanup;
    if (has_existing && same_bundle(path, pending)) {
        set_status(CA_CURRENT);
        ok = 1;
        goto cleanup;
    }
    validator = wolfSSL_CTX_new(wolfTLSv1_3_client_method());
    if (!validator) goto cleanup;
    ok = wolfSSL_CTX_load_verify_locations(validator, pending, NULL) == WOLFSSL_SUCCESS;
    wolfSSL_CTX_free(validator);
    if (!ok) goto cleanup;
    ok = 0;
    curl_easy_getinfo(curl, CURLINFO_FILETIME_T, &remote);
    if (remote > 0) {
        date.actime = date.modtime = (time_t)remote;
        utime(pending, &date);
    }
    if (!MoveFileExA(pending, path, MOVEFILE_REPLACE_EXISTING)) goto cleanup;
    set_status(CA_UPDATED);
    ok = 1;
cleanup:
    if (curl) curl_easy_cleanup(curl);
    curl_global_cleanup();
    remove(pending);
    if (ok) {
        FILE *file = fopen(checked, "wb");
        if (file) fclose(file);
    } else set_status(CA_FAILED);
}

/* Refresh the file without holding up an in-progress netplay handshake. */
static unsigned __stdcall update_worker(void *arg)
{
    update_bundle((int)(size_t)arg, 0);
    InterlockedExchange(&updating, 0);
    return 0;
}

void KUpdateRoots(int interval, int manual)
{
    uintptr_t worker;
    time_t now;
    if ((!manual && interval == 2) || InterlockedExchange(&updating, 1)) return;
    if (manual) {
        update_bundle(interval, 1);
        InterlockedExchange(&updating, 0);
        return;
    }
    /* Matterbridge can ask for roots on every poll. */
    now = time(NULL);
    if (now < next_background_check) {
        InterlockedExchange(&updating, 0);
        return;
    }
    next_background_check = now + 60;
    worker = _beginthreadex(NULL, 0, update_worker, (void *)(size_t)interval, 0, NULL);
    if (worker) CloseHandle((HANDLE)worker);
    else {
        set_status(CA_FAILED);
        InterlockedExchange(&updating, 0);
    }
}

int KLoadRoots(WOLFSSL_CTX *context, int managed, int interval)
{
    char path[1024];
    if (!managed && WinNetLoadRoots(context)) return 1;
    KUpdateRoots(interval, 0);
    return config_path(path, sizeof path, "CACERT.PEM") && trust_path(context, path);
}
#endif
