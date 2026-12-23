#ifdef VNK_WOLFSSL
#include <winsock2.h>
// First: the other headers have `using namespace std`, which makes wolfSSL's parameter names `list` and `modulus` ambiguous.
#include <wolfssl/options.h>
#ifndef WOLFSSL_NO_TLS12
#error VirtuaNES-K requires wolfSSL built without TLS 1.2.
#endif
#include <wolfssl/ssl.h>
#include <wolfssl/wolfio.h>
#include <wolfssl/wolfcrypt/ecc.h>
#include <wolfssl/wolfcrypt/hash.h>
#include <wolfssl/wolfcrypt/random.h>
#ifndef _WINSOCKAPI_
#define _WINSOCKAPI_   // wolfSSL's wc_port.h undefines it after windows.h: winsock.h is already included
#endif
#endif
#include "KNet.h"
#include "KUdp.h"
#include "KBridge.h"

#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "App.h"
#include "VirtuaNESres.h"
#include "Wnd.h"
#include "Config.h"
#include "Pathlib.h"
#include "NES/Nes.h"
#include "NES/PAD.h"
#include "NES/ROM.h"
#include "NetPlay.h"
#include "KailleraApi.h"
#ifdef VNK_W32S
#include "EmuThread.h"
#include "w32sthread.h"
#endif
#include "zlib.h"

#ifdef VNK_WOLFSSL
#include "KCa.h"
#ifdef VNK_W32S
#include "KEntropy.h"
// No AES-NI dispatch in the Win32s build: wolfSSL's portable AES (the CPUs are 486/Pentium class).
static int ConfigureWolfAes() { return 0; }
static int WolfAesAvailable() { return 0; }
#else
#include "../third_party/wolf-aes.h"
#endif

struct KSecureStream {
    KSecureStream(SOCKET fd, bool useDatagrams) : socket(fd), context(NULL), session(NULL), datagrams(useDatagrams),
        inputUsed(0), outputUsed(0), plaintextUsed(0) {}
    ~KSecureStream() {
        if (session) wolfSSL_free(session);
        if (context) wolfSSL_CTX_free(context);
    }
    SOCKET socket;
    WOLFSSL_CTX* context;
    WOLFSSL* session;
    bool datagrams;
    std::string details;
    KBytes input, output, plaintext;
    size_t inputUsed, outputUsed, plaintextUsed;
};

int KNetTlsReady() {
    static const int initialized = ConfigureWolfAes() == 0 ? wolfSSL_Init() : WOLFSSL_FAILURE;
    return initialized == WOLFSSL_SUCCESS;
}
#endif

bool KNetAesAccelerated() {
#ifdef VNK_WOLFSSL
    static const bool available = WolfAesAvailable() != 0;
    return available;
#else
    return false;
#endif
}

void KConnection::Close() {
#ifdef VNK_WOLFSSL
    delete control.tls;
#endif
    if (control.socket != INVALID_SOCKET) closesocket(control.socket);
    if (gameplay.socket != INVALID_SOCKET) closesocket(gameplay.socket);
    *this = KConnection();
}

namespace {
const unsigned long setupTimeout = 8000;
const unsigned long fileTimeout = 45000;
const unsigned long frameTimeout = 4000;
const size_t romLimit = 8 * 1024 * 1024;
const size_t stateLimit = 512 * 1024;
const size_t saveLimit = 8 * 65500 + 32; // eight FDS sides plus BIOS digest
const size_t chatLimit = 160;
enum Packet { Hello = 1, Welcome, RomImage, Save, State, Input, Frame, Probe, Waiting, RomOffer, RomChoice,
              Watching, Joined, EncryptionPolicy, Transport };
enum { AllowRom = 1, AllowState = 2, CanFindRom = 4, ExtendedJoin = 8, WantsSpectator = 16,
       CanBackBuffer = 32 };
enum { WelcomeState = 1, WelcomeBackBuffer = 2 };
const size_t spectatorLimit = 8;
const char version[] = "VNK3";
// One width for the entire multiplayer session, including cached padding.
const int kailleraBytes = 5;

struct KailleraApi {
    HMODULE library;
    int (WINAPI *init)();
    int (WINAPI *shutdown)();
    int (WINAPI *setInfos)(kailleraInfos*);
    int (WINAPI *selectServer)(HWND);
    int (WINAPI *play)(void*, int);
    int (WINAPI *chat)(char*);
    int (WINAPI *end)();
};
KailleraApi api;

FARPROC Export(const char* name, int args) {
    FARPROC proc = GetProcAddress(api.library, name);
    if (proc) return proc;
    char decorated[64];
    sprintf(decorated, "_%s@%d", name, args);
    return GetProcAddress(api.library, decorated);
}

class Socket {
public:
    explicit Socket(SOCKET value = INVALID_SOCKET) : value(value) {}
    ~Socket() { Reset(); }
    void Reset(SOCKET replacement = INVALID_SOCKET) {
        if (value != INVALID_SOCKET) closesocket(value);
        value = replacement;
    }
    SOCKET Take() { SOCKET taken = value; value = INVALID_SOCKET; return taken; }
    SOCKET value;
private:
    Socket(const Socket&);
    Socket& operator=(const Socket&);
};

class Connection {
public:
    explicit Connection(const KConnection& connection = KConnection()) : value(connection) {}
    ~Connection() { value.Close(); }
    KConnection Take() { KConnection taken = value; value = KConnection(); return taken; }
    KConnection value;
private:
    Connection(const Connection&);
    Connection& operator=(const Connection&);
};

void Append(KBytes& bytes, const void* data, size_t size) {
    if (!size) return;
    const BYTE* first = static_cast<const BYTE*>(data);
    bytes.insert(bytes.end(), first, first + size);
}

void Put32(KBytes& bytes, unsigned long value) {
    for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<BYTE>(value >> (i * 8)));
}

unsigned long Get32(const BYTE* data) {
    return data[0] | (static_cast<DWORD>(data[1]) << 8) |
           (static_cast<DWORD>(data[2]) << 16) | (static_cast<DWORD>(data[3]) << 24);
}

bool Wait(SOCKET socket, bool write, DWORD started, DWORD timeout, const volatile LONG* cancel) {
    while (!(cancel && *cancel)) {
        DWORD elapsed = GetTickCount() - started;
        if (elapsed >= timeout) return false;
        DWORD wait = timeout - elapsed;
        if (wait > 100) wait = 100;
        timeval time = { 0, static_cast<long>(wait * 1000) };
        fd_set sockets;
        FD_ZERO(&sockets);
        FD_SET(socket, &sockets);
        int ready = select(0, write ? NULL : &sockets, write ? &sockets : NULL, NULL, &time);
        if (ready) return ready > 0;
    }
    return false;
}

// Positive results are byte counts, zero means retry, and negative means disconnected.
int ChannelIO(const KChannel& channel, void* bytes, int amount, bool write, bool& waitWrite, bool peek = false) {
    waitWrite = write;
#ifdef VNK_WOLFSSL
    if (channel.tls) {
        KSecureStream& stream = *channel.tls;
        WOLFSSL* session = stream.session;
        int done = 0;
        if (stream.datagrams && !write) {
            if (stream.plaintext.empty()) {
                stream.plaintext.resize(16384);
                done = wolfSSL_read(session, &stream.plaintext[0], static_cast<int>(stream.plaintext.size()));
                stream.plaintext.resize(done > 0 ? done : 0);
            }
            if (!stream.plaintext.empty()) {
                const size_t left = stream.plaintext.size() - stream.plaintextUsed;
                const size_t count = left < static_cast<size_t>(amount) ? left : amount;
                memcpy(bytes, &stream.plaintext[stream.plaintextUsed], count);
                if (!peek) {
                    stream.plaintextUsed += count;
                    if (stream.plaintextUsed == stream.plaintext.size()) {
                        stream.plaintext.clear();
                        stream.plaintextUsed = 0;
                    }
                }
                return static_cast<int>(count);
            }
        } else {
            if (stream.datagrams && amount > 1000) amount = 1000;
            done = write ? wolfSSL_write(session, bytes, amount) :
                   peek ? wolfSSL_peek(session, bytes, amount) : wolfSSL_read(session, bytes, amount);
        }
        if (done > 0) return done;
        const int error = wolfSSL_get_error(session, done);
        waitWrite = error == WOLFSSL_ERROR_WANT_WRITE;
        return waitWrite || error == WOLFSSL_ERROR_WANT_READ ? 0 : -1;
    }
#endif
    int done = write ? send(channel.socket, static_cast<char*>(bytes), amount, 0) :
               recv(channel.socket, static_cast<char*>(bytes), amount, peek ? MSG_PEEK : 0);
    if (done > 0) return done;
    return done == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK ? 0 : -1;
}

bool Transfer(const KChannel& channel, void* data, size_t size, bool write, DWORD started,
              DWORD timeout, const volatile LONG* cancel) {
    char* bytes = static_cast<char*>(data);
    while (size) {
        if ((cancel && *cancel) || GetTickCount() - started >= timeout) return false;
        int amount = static_cast<int>(size > 65536 ? 65536 : size);
        bool waitWrite;
        int done = ChannelIO(channel, bytes, amount, write, waitWrite);
        if (done <= 0) {
            if (done < 0 || !Wait(channel.socket, waitWrite, started, timeout, cancel)) return false;
        } else {
            bytes += done;
            size -= done;
        }
    }
    return true;
}

size_t GamePrefix(const KConnection& peer, BYTE type) {
    if (peer.gameplay.socket == INVALID_SOCKET) return 0;
    return type == Input ? 5 : type == Frame ? 8 : 0;
}

size_t EmptySuffix(BYTE type) { return type == Frame ? 4 : 0; }

void EncodePacket(const KConnection& peer, BYTE type, const KBytes& data, KWirePacket& wire) {
    const size_t prefix = GamePrefix(peer, type);
    KBytes& first = prefix ? wire.gameplay : wire.control;
    first.push_back(type);
    Put32(first, static_cast<DWORD>(data.size()));
    Append(first, data.empty() ? NULL : &data[0], prefix ? prefix : data.size());
    if (prefix && data.size() > prefix + EmptySuffix(type)) {
        Append(wire.control, &first[0], 9); // Authenticate the type, length, and frame number.
        Append(wire.control, &data[prefix], data.size() - prefix);
    }
}

bool SendPacket(const KConnection& peer, BYTE type, const KBytes& data, DWORD timeout,
                const volatile LONG* cancel) {
    KWirePacket wire;
    EncodePacket(peer, type, data, wire);
    DWORD started = GetTickCount();
    return (wire.gameplay.empty() || Transfer(peer.gameplay, &wire.gameplay[0], wire.gameplay.size(), true, started, timeout, cancel)) &&
           (wire.control.empty() || Transfer(peer.control, &wire.control[0], wire.control.size(), true, started, timeout, cancel));
}

bool ReceivePacket(const KConnection& peer, BYTE type, KBytes& data, size_t limit, DWORD timeout,
                   const volatile LONG* cancel, BYTE* receivedType = NULL) {
    if (GamePrefix(peer, type)) {
        KPacketReader reader;
        const DWORD started = GetTickCount();
        while (!(cancel && *cancel) && GetTickCount() - started < timeout) {
            int status = reader.Poll(peer, type, limit);
            if (status > 0) {
                if (receivedType) *receivedType = type;
                data.swap(reader.body);
                return true;
            }
            if (status < 0 || !Wait(reader.bodySize < GamePrefix(peer, type) ? peer.gameplay.socket : peer.control.socket,
                                   reader.waitWrite, started, timeout, cancel)) return false;
        }
        return false;
    }
    BYTE header[5];
    DWORD started = GetTickCount();
    if (!Transfer(peer.control, header, sizeof(header), false, started, timeout, cancel) || (type && header[0] != type))
        return false;
    if (receivedType) *receivedType = header[0];
    DWORD size = Get32(header + 1);
    if (size > limit) return false;
    data.resize(size);
    return !size || Transfer(peer.control, &data[0], size, false, started, timeout, cancel);
}

bool Configure(SOCKET socket) {
    unsigned long nonblocking = 1;
    int enabled = 1;
    return ioctlsocket(socket, FIONBIO, &nonblocking) == 0 &&
           setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<char*>(&enabled), sizeof(enabled)) == 0;
}

int MeasurePing(const KConnection& socket, const volatile LONG* cancel, int samples) {
    int median[3] = { 0, 0, 0 };
    LARGE_INTEGER frequency;
    bool precise = QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0;
    for (int i = 0; i < samples; ++i) {
        LARGE_INTEGER before, after;
        DWORD millis = GetTickCount();
        if (precise) QueryPerformanceCounter(&before);
        KBytes sent(1, static_cast<BYTE>(i)), received;
        if (!SendPacket(socket, Probe, sent, 1800, cancel) ||
            !ReceivePacket(socket, Probe, received, 1, 1800, cancel) || sent != received) return -1;
        if (precise) {
            QueryPerformanceCounter(&after);
            median[i] = static_cast<int>((1000 * (after.QuadPart - before.QuadPart) + frequency.QuadPart / 2) / frequency.QuadPart);
        } else median[i] = static_cast<int>(GetTickCount() - millis);
    }
    if (samples == 1) return median[0];
    if (median[0] > median[1]) std::swap(median[0], median[1]);
    if (median[1] > median[2]) std::swap(median[1], median[2]);
    return median[0] > median[1] ? median[0] : median[1];
}

BYTE AutomaticDelay(int millis, bool pal) {
    if (millis <= 1) return 0;
    int frames = (millis * (pal ? 50 : 60) + 999) / 1000 + 1;
    return static_cast<BYTE>(frames > KMaxDelay ? KMaxDelay : frames);
}

bool Endpoint(const std::string& address, unsigned short defaultPort, sockaddr_in& endpoint) {
    std::string host = address;
    unsigned long port = defaultPort;
    size_t delimiter = address.rfind(':');
    if (delimiter != std::string::npos) {
        host = address.substr(0, delimiter);
        const char* first = address.c_str() + delimiter + 1;
        char* end;
        port = strtoul(first, &end, 10);
        if (first == end || *end) return false;
    }
    if (host.empty() || !port || port > 65535) return false;
    memset(&endpoint, 0, sizeof(endpoint));
    endpoint.sin_family = AF_INET;
    endpoint.sin_port = htons(static_cast<unsigned short>(port));
    endpoint.sin_addr.s_addr = inet_addr(host.c_str());
    if (endpoint.sin_addr.s_addr == INADDR_NONE) {
        hostent* entry = gethostbyname(host.c_str());
        if (!entry || entry->h_length != 4) return false;
        memcpy(&endpoint.sin_addr, entry->h_addr_list[0], 4);
    }
    return true;
}

SOCKET Dial(const sockaddr_in& endpoint, DWORD timeout, const volatile LONG* cancel) {
    Socket socket(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (socket.value == INVALID_SOCKET) { W32S_TRACE(("dial: socket failed %d", WSAGetLastError())); return INVALID_SOCKET; }
    if (!Configure(socket.value)) { W32S_TRACE(("dial: configure failed %d", WSAGetLastError())); return INVALID_SOCKET; }
    DWORD started = GetTickCount();
    if (connect(socket.value, reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) != 0) {
        int connectError = WSAGetLastError();
        W32S_TRACE(("dial: connect %08lX:%u returned %d", (unsigned long)ntohl(endpoint.sin_addr.s_addr), (unsigned)ntohs(endpoint.sin_port), connectError));
        if (connectError != WSAEWOULDBLOCK || !Wait(socket.value, true, started, timeout, cancel)) {
            W32S_TRACE(("dial: wait failed after %lu ms (%d)", GetTickCount() - started, WSAGetLastError()));
            return INVALID_SOCKET;
        }
        int error = 0, size = sizeof(error);
        if (getsockopt(socket.value, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) || error) {
            W32S_TRACE(("dial: SO_ERROR %d (getsockopt error %d)", error, WSAGetLastError()));
            return INVALID_SOCKET;
        }
    }
    W32S_TRACE(("dial: connected after %lu ms", GetTickCount() - started));
    return socket.Take();
}

SOCKET Dial(const std::string& address, unsigned short port, DWORD timeout, const volatile LONG* cancel) {
    sockaddr_in endpoint;
    return Endpoint(address, port, endpoint) ? Dial(endpoint, timeout, cancel) : INVALID_SOCKET;
}

std::string Hex(const std::string& text);

#ifdef VNK_WOLFSSL
const char generatedCertificateName[] = "VirtuaNES-K Generated Netplay Certificate";

bool RandomBytes(BYTE* bytes, unsigned size) {
    WC_RNG rng;
    if (!KNetTlsReady() || wc_InitRng(&rng) != 0) return false;
    const bool ok = wc_RNG_GenerateBlock(&rng, bytes, size) == 0;
    wc_FreeRng(&rng);
    return ok;
}

int WolfIO(char* bytes, int size, void* context, bool write) {
    const SOCKET socket = *static_cast<SOCKET*>(context);
    bool waitWrite;
    const int done = ChannelIO(KChannel(socket), bytes, size, write, waitWrite);
    if (done > 0) return done;
    if (!done) return write ? WOLFSSL_CBIO_ERR_WANT_WRITE : WOLFSSL_CBIO_ERR_WANT_READ;
    return WOLFSSL_CBIO_ERR_CONN_CLOSE;
}

int WolfRead(WOLFSSL*, char* bytes, int size, void* context) {
    KSecureStream& stream = *static_cast<KSecureStream*>(context);
    if (!stream.datagrams) return WolfIO(bytes, size, &stream.socket, false);
    if (stream.input.empty()) stream.input.resize(2);
    for (;;) {
        while (stream.inputUsed < stream.input.size()) {
            int received = WolfIO(reinterpret_cast<char*>(&stream.input[stream.inputUsed]),
                                  static_cast<int>(stream.input.size() - stream.inputUsed), &stream.socket, false);
            if (received <= 0) return received;
            stream.inputUsed += received;
        }
        if (stream.input.size() != 2) break;
        const unsigned length = (stream.input[0] << 8) | stream.input[1];
        if (!length || length > static_cast<unsigned>(size)) return WOLFSSL_CBIO_ERR_GENERAL;
        stream.input.resize(2 + length);
    }
    const int length = static_cast<int>(stream.input.size() - 2);
    if (length > size) return WOLFSSL_CBIO_ERR_GENERAL;
    memcpy(bytes, &stream.input[2], length);
    stream.input.clear();
    stream.inputUsed = 0;
    return length;
}

int WolfWrite(WOLFSSL*, char* bytes, int size, void* context) {
    KSecureStream& stream = *static_cast<KSecureStream*>(context);
    if (!stream.datagrams) return WolfIO(bytes, size, &stream.socket, true);
    if (size <= 0 || size > 65535) return WOLFSSL_CBIO_ERR_GENERAL;
    if (stream.output.empty()) {
        stream.output.resize(2 + size);
        stream.output[0] = static_cast<BYTE>(size >> 8);
        stream.output[1] = static_cast<BYTE>(size);
        memcpy(&stream.output[2], bytes, size);
    }
    if (stream.output.size() != static_cast<size_t>(size + 2)) return WOLFSSL_CBIO_ERR_GENERAL;
    while (stream.outputUsed < stream.output.size()) {
        int sent = WolfIO(reinterpret_cast<char*>(&stream.output[stream.outputUsed]),
                          static_cast<int>(stream.output.size() - stream.outputUsed), &stream.socket, true);
        if (sent <= 0) return sent;
        stream.outputUsed += sent;
    }
    stream.output.clear();
    stream.outputUsed = 0;
    return size;
}

std::string CertificateFingerprint(const BYTE* der, int length) {
    BYTE digest[32];
    if (!der || length <= 0 || wc_Sha256Hash(der, length, digest) != 0) return "";
    return Hex(std::string(reinterpret_cast<const char*>(digest), sizeof(digest)));
}

bool NewHostCertificate(KBytes& certificate, KBytes& privateKey, std::string& fingerprint) {
    WC_RNG rng;
    if (!KNetTlsReady() || wc_InitRng(&rng) != 0) return false;
    ecc_key key;
    int certLength = 0, keyLength = 0;
    BYTE certDer[2048], keyDer[256];
    if (wc_ecc_init(&key) == 0) {
        Cert cert;
        if (wc_ecc_make_key_ex(&rng, 32, &key, ECC_SECP256R1) == 0 && wc_InitCert(&cert) == 0) {
            cert.sigType = CTC_SHA256wECDSA;
            cert.daysValid = 1;
            strcpy(cert.subject.commonName, generatedCertificateName);
            const int body = wc_MakeCert_ex(&cert, certDer, sizeof(certDer), ECC_TYPE, &key, &rng);
            if (body > 0) certLength = wc_SignCert_ex(body, cert.sigType, certDer, sizeof(certDer), ECC_TYPE, &key, &rng);
            if (certLength > 0) keyLength = wc_EccKeyToDer(&key, keyDer, sizeof(keyDer));
        }
        wc_ecc_free(&key);
    }
    wc_FreeRng(&rng);
    if (keyLength > 0) {
        privateKey.assign(keyDer, keyDer + keyLength);
        certificate.assign(certDer, certDer + certLength);
        fingerprint = CertificateFingerprint(certDer, certLength);
    }
    SecureZeroMemory(keyDer, sizeof(keyDer));
    return !fingerprint.empty();
}

std::string Fingerprint(WOLFSSL_X509* certificate) {
    int length = 0;
    const BYTE* der = wolfSSL_X509_get_der(certificate, &length);
    return CertificateFingerprint(der, length);
}

bool IsGeneratedCertificate(WOLFSSL_X509* certificate) {
    const char* name = wolfSSL_X509_get_subjectCN(certificate);
    WOLFSSL_X509_NAME* subject = wolfSSL_X509_get_subject_name(certificate);
    WOLFSSL_X509_NAME* issuer = wolfSSL_X509_get_issuer_name(certificate);
    return name && subject && issuer && !strcmp(name, generatedCertificateName) && !wolfSSL_X509_NAME_cmp(subject, issuer);
}

std::string PeerFingerprint(const KChannel& channel, bool* generated = NULL) {
    WOLFSSL_X509* certificate = wolfSSL_get_peer_certificate(channel.tls->session);
    if (!certificate) return "";
    if (generated) *generated = IsGeneratedCertificate(certificate);
    const std::string fingerprint = Fingerprint(certificate);
    wolfSSL_X509_free(certificate);
    return fingerprint;
}

bool LoadHostKey(WOLFSSL_CTX* context, const KBytes& certificate, const KBytes& key, bool pem) {
    const int format = pem ? WOLFSSL_FILETYPE_PEM : WOLFSSL_FILETYPE_ASN1;
    const int certLoaded = pem ? wolfSSL_CTX_use_certificate_chain_buffer_format(context, &certificate[0],
                                         static_cast<long>(certificate.size()), format) :
                                 wolfSSL_CTX_use_certificate_buffer(context, &certificate[0],
                                         static_cast<long>(certificate.size()), format);
    return certLoaded == WOLFSSL_SUCCESS &&
        wolfSSL_CTX_use_PrivateKey_buffer(context, &key[0], static_cast<long>(key.size()), format) == WOLFSSL_SUCCESS &&
        wolfSSL_CTX_check_private_key(context) == WOLFSSL_SUCCESS;
}

bool LoadCustomCertificate(const KSetup& setup, KBytes& certificate, KBytes& key, std::string& fingerprint) {
    const size_t pemLimit = 128 * 1024;
    if (!KNetTlsReady() || !KReadFile(setup.certificateFile.c_str(), certificate, pemLimit) || certificate.empty() ||
        !KReadFile(setup.privateKeyFile.c_str(), key, pemLimit) || key.empty()) return false;
    WOLFSSL_CTX* context = wolfSSL_CTX_new(wolfTLSv1_3_server_method());
    if (!context) return false;
    const bool usable = LoadHostKey(context, certificate, key, true);
    wolfSSL_CTX_free(context);
    if (!usable) return false;
    WOLFSSL_X509* leaf = wolfSSL_X509_load_certificate_buffer(&certificate[0], static_cast<int>(certificate.size()), WOLFSSL_FILETYPE_PEM);
    if (!leaf) return false;
    if (!IsGeneratedCertificate(leaf)) fingerprint = Fingerprint(leaf);
    wolfSSL_X509_free(leaf);
    return !fingerprint.empty();
}

int AlgorithmOrder(const KAlgorithmPolicy& policy, int count, int* order, int& preferred) {
    int used = 0, index;
    for (index = 0; index < count; ++index)
        if ((policy.preferred & ~policy.disallowed) & (1UL << index)) order[used++] = index;
    preferred = used;
    for (index = 0; index < count; ++index)
        if (!((policy.preferred | policy.disallowed) & (1UL << index))) order[used++] = index;
    return used;
}

bool StartTls(KChannel& channel, const KBytes* certificate, const KBytes* privateKey, bool pem,
              bool verifySystem, const std::string& dns,
              const volatile LONG* cancel, const KSetup* options = NULL) {
    if (!KNetTlsReady()) return false;
    const bool server = certificate != NULL;
    const bool datagrams = options && options->udp;
    channel.tls = new KSecureStream(channel.socket, datagrams);
    KSecureStream& tls = *channel.tls;
    WOLFSSL_METHOD* method = datagrams ? (server ? wolfDTLSv1_3_server_method() : wolfDTLSv1_3_client_method()) :
                                        (server ? wolfTLSv1_3_server_method() : wolfTLSv1_3_client_method());
    tls.context = wolfSSL_CTX_new(method);
    if (!tls.context) return false;
    static const char* cipherNames[KCipherCount] = {
        "TLS13-AES128-GCM-SHA256", "TLS13-AES256-GCM-SHA384", "TLS13-CHACHA20-POLY1305-SHA256"
    };
    int cipherOrder[KCipherCount], preferredCiphers;
    const int cipherCount = AlgorithmOrder(options ? options->ciphers : KAlgorithmPolicy(),
                                           KCipherCount, cipherOrder, preferredCiphers);
    std::string ciphers;
    for (int index = 0; index < cipherCount; ++index) {
        if (index) ciphers += ':';
        ciphers += cipherNames[cipherOrder[index]];
    }
    if (!cipherCount || wolfSSL_CTX_set_cipher_list(tls.context, ciphers.c_str()) != WOLFSSL_SUCCESS) return false;
    if (server && !preferredCiphers && wolfSSL_CTX_UseClientSuites(tls.context) != 0) return false;

    static const int groupIds[KGroupCount] = {
        WOLFSSL_SECP256R1MLKEM768, WOLFSSL_X25519MLKEM768, WOLFSSL_SECP384R1MLKEM1024,
        WOLFSSL_ECC_X25519, WOLFSSL_ECC_SECP256R1, WOLFSSL_ECC_SECP384R1
    };
    int groups[KGroupCount], groupCount = 0, preferredGroups = 0;
    if (options) {
        int groupOrder[KGroupCount];
        groupCount = AlgorithmOrder(options->groups, KGroupCount, groupOrder, preferredGroups);
        for (int index = 0; index < groupCount; ++index) groups[index] = groupIds[groupOrder[index]];
        if (!groupCount || wolfSSL_CTX_set_groups(tls.context, groups, groupCount) != WOLFSSL_SUCCESS) return false;
    }
    wolfSSL_SetIORecv(tls.context, WolfRead);
    wolfSSL_SetIOSend(tls.context, WolfWrite);
    // Netplay clients compare the server certificate fingerprint before sending lobby data.
    wolfSSL_CTX_set_verify(tls.context, verifySystem ? WOLFSSL_VERIFY_PEER : WOLFSSL_VERIFY_NONE, NULL);
    if (server) {
        if (!LoadHostKey(tls.context, *certificate, *privateKey, pem) ||
            wolfSSL_CTX_no_ticket_TLSv13(tls.context) != 0) return false;
    } else if (verifySystem &&
        !KLoadRoots(tls.context, Config.netplay.bKManagedRoots, Config.netplay.nKRootUpdate)) return false;
    tls.session = wolfSSL_new(tls.context);
    if (!tls.session) return false;
    if (!server && options) {
        // Offer preferred shares first. The server may request any other allowed group.
#ifdef VNK_W32S
        // No key shares in the ClientHello: generating them (hybrid ML-KEM) takes seconds on the machines this
        // build runs on, and the host only waits 1.5 s after accepting for the first byte. The host then picks
        // the group from the allowed list (HelloRetryRequest), and the key is generated within the setup time.
        if (wolfSSL_NoKeyShares(tls.session) != WOLFSSL_SUCCESS) return false;
#else
        const int shares = preferredGroups ? preferredGroups : groupCount;
        for (int index = 0; index < shares; ++index)
            if (wolfSSL_UseKeyShare(tls.session, static_cast<word16>(groups[index])) != WOLFSSL_SUCCESS) return false;
#endif
    }
    wolfSSL_SetIOReadCtx(tls.session, &tls);
    wolfSSL_SetIOWriteCtx(tls.session, &tls);
    if (datagrams) {
        sockaddr_in route;
        int routeLength = sizeof(route);
        if (getpeername(channel.socket, reinterpret_cast<sockaddr*>(&route), &routeLength) ||
            wolfSSL_dtls_set_peer(tls.session, &route, routeLength) != WOLFSSL_SUCCESS) return false;
        wolfSSL_dtls_set_using_nonblock(tls.session, 1);
        wolfSSL_dtls13_set_send_more_acks(tls.session, 1);
        if (wolfSSL_dtls_set_mtu(tls.session, 1150) < 0) return false;
    }
    if (verifySystem && !dns.empty()) {
        if (inet_addr(dns.c_str()) == INADDR_NONE) {
            if (wolfSSL_check_domain_name(tls.session, dns.c_str()) != WOLFSSL_SUCCESS ||
                wolfSSL_UseSNI(tls.session, WOLFSSL_SNI_HOST_NAME, dns.c_str(), static_cast<unsigned short>(dns.size())) != WOLFSSL_SUCCESS)
                return false;
        } else if (wolfSSL_check_ip_address(tls.session, dns.c_str()) != WOLFSSL_SUCCESS) return false;
    }
    DWORD started = GetTickCount();
    W32S_TRACE(("crypto: %s %s handshake starts", datagrams ? "DTLS" : "TLS", server ? "server" : "client"));
    while (!(cancel && *cancel) && GetTickCount() - started < setupTimeout) {
#ifdef VNK_W32S
        const DWORD call = GetTickCount();
#endif
        const int status = server ? wolfSSL_accept(tls.session) : wolfSSL_connect(tls.session);
#ifdef VNK_W32S
        if (GetTickCount() - call >= 50)
            W32S_TRACE(("crypto: handshake step %d after %lu ms took %lu ms", status, call - started, GetTickCount() - call));
#endif
        if (status == WOLFSSL_SUCCESS) {
            const char* version = wolfSSL_get_version(tls.session);
            const char* cipher = wolfSSL_get_cipher_name(tls.session);
            const int groupId = wolfSSL_get_negotiated_group(tls.session);
            const char* group = groupId > 0 ? wolfSSL_group_to_name(tls.session, groupId) : NULL;
            tls.details = version ? version : "Encrypted";
            if (cipher && *cipher) tls.details += std::string("  ") + cipher;
            if (group && *group) tls.details += std::string("  ") + group;
            W32S_TRACE(("crypto: %s after %lu ms", tls.details.c_str(), GetTickCount() - started));
            return true;
        }
        int error = wolfSSL_get_error(tls.session, status);
        if ((error != WOLFSSL_ERROR_WANT_READ && error != WOLFSSL_ERROR_WANT_WRITE) ||
            !Wait(channel.socket, error == WOLFSSL_ERROR_WANT_WRITE, started, setupTimeout, cancel)) {
            W32S_TRACE(("crypto: handshake failed after %lu ms, error %d", GetTickCount() - started, error));
            return false;
        }
    }
    W32S_TRACE(("crypto: handshake timed out after %lu ms", GetTickCount() - started));
    return false;
}
#else
bool RandomBytes(BYTE*, unsigned) { return false; }
bool StartTls(KChannel&, const KBytes*, const KBytes*, bool, bool, const std::string&, const volatile LONG*,
              const KSetup* = NULL) { return false; }
#endif

const char gameplayMarker[] = "VNKGAME2";
const BYTE tlsHandshake = 0x16;

bool CombineForce(int& force, int other) {
    if (other < 0) return true;
    if (force >= 0 && force != other) return false;
    force = other;
    return true;
}

int PeekProtocol(SOCKET socket, DWORD timeout, const volatile LONG* cancel) {
    BYTE first;
    bool waitWrite;
    if (!Wait(socket, false, GetTickCount(), timeout, cancel) ||
        ChannelIO(socket, &first, 1, false, waitWrite, true) != 1) return -1;
    return first;
}

void UsePlainTransport(KConnection& peer, SOCKET socket) {
    peer.Close();
    peer.control.socket = socket;
}

bool StartPeerTls(KChannel& channel, const KSetup& setup, bool verifySystem, const std::string& dns,
                  const volatile LONG* cancel) {
    BYTE marker = tlsHandshake;
    return (!setup.udp || Transfer(channel, &marker, 1, true, GetTickCount(), setupTimeout, cancel)) &&
        StartTls(channel, NULL, NULL, false, verifySystem, dns, cancel, &setup);
}

bool ConnectDirectory(Connection& directory, const std::string& address, bool secure, const volatile LONG* cancel) {
    directory.value.control.socket = Dial(address, secure ? 7847 : 7846, 1500, cancel);
    return directory.value.Open() && (!secure || StartTls(directory.value.control, NULL, NULL, false, true,
        address.substr(0, address.find(':')), cancel));
}
}

SOCKET KNetwork::DialGame(const sockaddr_in& endpoint) {
    if (!setup.udp) return Dial(endpoint, setupTimeout, &cancel);
    KUdpBridge* bridge = new KUdpBridge;
    const SOCKET socket = bridge->Connect(endpoint, &cancel);
    if (socket == INVALID_SOCKET) delete bridge;
    else udpGuests.push_back(bridge);
    return socket;
}

bool KNetwork::ConnectGameTransport(KConnection& peer, const KBytes& packet) {
    if (packet.empty() || packet[0] > KEncryptAll) return false;
    const BYTE mode = packet[0];
    if (mode == KEncryptAll) return packet.size() == 1;
    if (packet.size() != 33) return false;
    BYTE binding[sizeof(gameplayMarker) - 1 + 32];
    memcpy(binding, gameplayMarker, sizeof(gameplayMarker) - 1);
    memcpy(binding + sizeof(gameplayMarker) - 1, &packet[1], 32);
    Socket plain(DialGame(hostEndpoint));
    const DWORD started = GetTickCount();
    BYTE accepted;
    if (plain.value == INVALID_SOCKET || !Transfer(plain.value, binding, sizeof(binding), true, started, setupTimeout, &cancel) ||
        !Transfer(peer.control, &accepted, 1, false, started, setupTimeout, &cancel) || accepted != mode) return false;
    if (mode == KEncryptNone) UsePlainTransport(peer, plain.Take());
    else peer.gameplay.socket = plain.Take();
    return true;
}

namespace {
bool SendLine(const KChannel& socket, const std::string& text) {
    return Transfer(socket, const_cast<char*>(text.data()), text.size(), true, GetTickCount(), 1500, NULL);
}

bool ReadLine(const KChannel& socket, std::string& line, DWORD started, const volatile LONG* cancel = NULL) {
    line = "";
    char byte;
    while (line.size() < 1536 && Transfer(socket, &byte, 1, false, started, 1800, cancel)) {
        if (byte == '\n') return true;
        line += byte;
    }
    return false;
}

std::string ConvertText(const std::string& text, UINT from, UINT to) {
    if (text.empty()) return text;
    int length = static_cast<int>(text.size());
    DWORD flags = from == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0;
    int count = MultiByteToWideChar(from, flags, text.data(), length, NULL, 0);
    if (!count) return text;
    std::vector<WCHAR> wide(count);
    if (!MultiByteToWideChar(from, flags, text.data(), length, &wide[0], count)) return text;
    int size = WideCharToMultiByte(to, 0, &wide[0], count, NULL, 0, NULL, NULL);
    if (!size) return text;
    std::vector<char> converted(size);
    if (!WideCharToMultiByte(to, 0, &wide[0], count, &converted[0], size, NULL, NULL)) return text;
    return std::string(&converted[0], size);
}

std::string Clean(const std::string& text, size_t limit);

std::string Hex(const std::string& text) {
    std::string encoded;
    const char* hex = "0123456789abcdef";
    for (size_t i = 0; i < text.size(); ++i) {
        BYTE c = static_cast<BYTE>(text[i]);
        encoded += hex[c >> 4];
        encoded += hex[c & 15];
    }
    return encoded;
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool Unhex(const std::string& line, size_t start, size_t end, std::string& text) {
    if ((end - start) % 2) return false;
    for (size_t i = start; i < end; i += 2) {
        int high = HexDigit(line[i]), low = HexDigit(line[i + 1]);
        if (high < 0 || low < 0) return false;
        text += static_cast<char>(high * 16 + low);
    }
    return true;
}

std::string DirectoryRequest(const KChannel& socket, const std::string& message) {
    std::string reply;
    if (socket.socket == INVALID_SOCKET || !SendLine(socket, message) || !ReadLine(socket, reply, GetTickCount())) return "";
    return reply;
}

std::string Register(const KChannel& socket, SOCKET listener, const KSetup& setup,
                     const std::string& fingerprint, KUdpBridge* udp, const volatile LONG* cancel) {
    char fields[40];
    sprintf(fields, "%s\t%u\t%d\t", udp ? (socket.tls ? "HOST7" : "HOSTUDP") :
                                         socket.tls ? "HOST6" : "HOST4", setup.port, setup.maxPlayers);
    std::string nickname = Clean(setup.nick, 32);
    if (nickname.empty()) nickname = "Player";
    std::string message = fields + Hex(ConvertText(Clean(setup.title, 160), CP_ACP, CP_UTF8)) + "\t" +
        Hex(ConvertText(nickname, CP_ACP, CP_UTF8));
    if (socket.tls) {
        message += '\t';
        message += static_cast<char>('0' + setup.encryption);
        message += setup.forceEncryption ? "\t1\t" : "\t0\t";
        message += fingerprint;
    }
    std::string reply;
    if (!SendLine(socket, message + "\n") || !ReadLine(socket, reply, GetTickCount(), cancel)) return "";
    if (reply.compare(0, 7, "VERIFY\t")) return reply == "OK" ? "ERR_VERSION" : reply;
    std::string nonce;
    if (reply.size() != (udp ? 72 : 39) || !Unhex(reply, 7, 39, nonce)) return "";
    const std::string proof = "VNPROOF\t" + reply.substr(7, 32) + "\n";
    if (udp) {
        std::string cookie;
        if (reply[39] != '\t' || !Unhex(reply, 40, 72, cookie)) return "";
        udp->SetProof("VNPROBE\t" + reply.substr(40) + "\n", proof);
        const bool received = ReadLine(socket, reply, GetTickCount(), cancel);
        udp->SetProof("", "");
        return received ? reply : "ERR_PORT";
    }
    const char probe[] = "VNPROBE\n";
    bool answered = false;
    DWORD started = GetTickCount();
    while (!*cancel && GetTickCount() - started < 6500) {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(socket.socket, &readable);
        FD_SET(listener, &readable);
        timeval wait = { 0, 100000 };
        const int ready = select(0, &readable, NULL, NULL, &wait);
        if (ready == SOCKET_ERROR) return "";
        if (!ready) continue;
        if (FD_ISSET(socket.socket, &readable)) {
            if (!ReadLine(socket, reply, GetTickCount(), cancel)) return "";
            return reply == "OK" && !answered ? "ERR_PORT" : reply;
        }
        Socket callback(accept(listener, NULL, NULL));
        char request[sizeof(probe) - 1];
        if (callback.value != INVALID_SOCKET && Configure(callback.value) &&
            Transfer(callback.value, request, sizeof(request), false, GetTickCount(), 1000, cancel) &&
            !memcmp(request, probe, sizeof(request)) && SendLine(callback.value, proof)) answered = true;
    }
    return "ERR_PORT";
}

std::string Clean(const std::string& text, size_t limit) {
    std::string clean;
    for (size_t i = 0; i < text.size() && i < limit; ++i) {
        unsigned char c = text[i];
        if (c >= 32 && c != 127) clean += static_cast<char>(c);
    }
    return clean;
}
}

KNetwork KNet;
volatile LONG KTyping = 0;

int KPacketReader::Poll(const KConnection& peer, BYTE type, size_t limit) {
    const size_t prefix = GamePrefix(peer, type);
    const KChannel& first = prefix ? peer.gameplay : peer.control;
    while (headerSize < sizeof(header)) {
        int count = ChannelIO(first, header + headerSize, sizeof(header) - headerSize, false, waitWrite);
        if (count <= 0) return count;
        headerSize += count;
    }
    const size_t length = Get32(header + 1);
    if (header[0] != type || length > limit || (prefix && length < prefix + EmptySuffix(type))) return -1;
    body.resize(length);
    while (bodySize < prefix) {
        int count = ChannelIO(first, &body[bodySize], static_cast<int>(prefix - bodySize), false, waitWrite);
        if (count <= 0) return count;
        bodySize += count;
    }
    if (prefix) {
        if (length == prefix + EmptySuffix(type)) {
            if (length > prefix) memset(&body[prefix], 0, length - prefix);
            return 1;
        }
        while (bindingSize < sizeof(binding)) {
            int count = ChannelIO(peer.control, binding + bindingSize, sizeof(binding) - bindingSize, false, waitWrite);
            if (count <= 0) return count;
            bindingSize += count;
        }
        if (memcmp(binding, header, sizeof(header)) || memcmp(binding + sizeof(header), &body[0], 4)) return -1;
    }
    while (bodySize < length) {
        int count = ChannelIO(peer.control, &body[bodySize], static_cast<int>(length - bodySize), false, waitWrite);
        if (count <= 0) return count;
        bodySize += count;
    }
    return 1;
}

void KPacketReader::Reset() {
    headerSize = bodySize = bindingSize = 0;
    body.clear();
}

const char* KNetUpdateRoots() {
#ifdef VNK_WOLFSSL
    if (!KNetTlsReady()) return "Could not initialize TLS.";
    KUpdateRoots(Config.netplay.nKRootUpdate, 1);
    return KRootUpdateStatus();
#else
    return "";
#endif
}

KSetup::KSetup() : host(false), romTransfer(false), stateTransfer(false), separateDelay(false),
                   allowSpectators(false), allowLateJoin(false), spectate(false), backBuffer(false),
                   inputDelay(-1), players(2), maxPlayers(KMaxPlayers), port(10000), encryption(KEncryptNone),
                   forceEncryption(false), listedLegacy(false), udp(false), directoryTls(false) {
    memset(identity, 0, sizeof(identity));
    memset(settings, 0, sizeof(settings));
    memset(delay, 0, sizeof(delay));
}

KNetwork::KNetwork() : customCertificateFailed(false), trustDecision(0), encryptionReady(0),
                       worker(NULL), admissionWorker(NULL), listener(INVALID_SOCKET), udpHost(NULL),
                       sequence(0), submitted(0), inputStart(0), lastFrameTime(0), frameStarted(false),
                       self(0), cancel(0), result(0), waiting(0), waitingSpectators(0), active(0),
                       dropped(0), startRequested(0), separateDelay(0), inputDelay(-1), waitingSlot(-1),
                       windowChatReset(false), kailleraParent(NULL), kailleraNes(NULL) {
    for (int p = 0; p < 4; ++p) ping[p] = -1;
    memset(localInputs, 0, sizeof(localInputs));
    memset(inputReady, 0, sizeof(inputReady));
    spectators.reserve(spectatorLimit);
    InitializeCriticalSection(&chatLock);
}

KNetwork::~KNetwork() { Close(); DeleteCriticalSection(&chatLock); }

bool KNetwork::Begin(const KSetup& request) {
    Close();
    setup = request;
    if (setup.maxPlayers < 2 || setup.maxPlayers > KMaxPlayers) setup.maxPlayers = KMaxPlayers;
    error = "";
    customCertificateFailed = false;
#ifdef VNK_WOLFSSL
    if (!setup.ciphers.HasAllowed(KCipherCount) || !setup.groups.HasAllowed(KGroupCount)) {
        error = "Allow at least one cipher and one key exchange group in Encryption settings.";
        return false;
    }
    if (setup.host) {
        if (!setup.certificateFile.empty()) {
            if (!LoadCustomCertificate(setup, hostCertificate, hostPrivateKey, hostFingerprint)) {
                customCertificateFailed = true;
                error = "Could not load the custom TLS certificate and its matching private key.";
                return false;
            }
        } else if (!NewHostCertificate(hostCertificate, hostPrivateKey, hostFingerprint)) {
            error = "Could not create the host's TLS certificate.";
            return false;
        }
    }
#endif
    SetSeparateDelay(request.separateDelay);
    SetInputDelay(request.inputDelay);
    KAtomicSet(&waitingSlot, request.host ? 0 : -1);
    KAtomicSet(&waiting, request.host ? 1 : 0);
    for (int p = 0; p < 4; ++p) KAtomicSet(&ping[p], p == 0 && request.host ? 0 : -1);
    unsigned id;
    worker = reinterpret_cast<HANDLE>(_beginthreadex(NULL, 0, SetupThread, this, 0, &id));
    if (!worker) error = "Could not start the network worker.";
    return worker != NULL;
}

void KNetwork::SetInputDelay(int delay) {
    KAtomicSet(&inputDelay, delay >= 0 && delay <= KMaxDelay ? delay : -1);
}

void KNetwork::StartHost(KSetup* prepared) {
    if (!CanStart() || Starting()) return;
    // The worker reads these once it leaves the waiting loop.
    if (prepared) {
        memcpy(setup.settings, prepared->settings, sizeof(setup.settings));
        setup.save.swap(prepared->save);
    }
    KAtomicSet(&startRequested, 1);
}

int KNetwork::Poll() {
#ifdef VNK_W32S
    W32sThreadsRun(40);   // the setup worker is a coroutine (win32s/thread.cpp)
#endif
    if (worker && WaitForSingleObject(worker, 0) == WAIT_OBJECT_0) {
        CloseHandle(worker);
        worker = NULL;
    }
    return worker ? 0 : static_cast<int>(result);
}

unsigned __stdcall KNetwork::SetupThread(void* context) {
    KNetwork& net = *static_cast<KNetwork*>(context);
    bool ok = false;
    try { ok = net.Run(); } catch (...) { net.error = "Could not allocate netplay data."; }
    KAtomicSet(&net.result, ok ? 1 : -1);
    return 0;
}

bool KNetwork::Run() {
    error = "The peer disconnected, timed out, or uses an incompatible protocol.";
#if defined(VNK_W32S) && defined(VNK_WOLFSSL)
    // Windows NT 3.1 and Win32s have no random number source for keys. wolfSSL's timing entropy takes
    // seconds there, so it is collected once now, before connecting, not during a handshake with a
    // peer that waits for it. A joining guest always needs it: the host decides whether to encrypt.
    if ((!setup.host || setup.encryption != KEncryptNone || setup.forceEncryption || setup.directoryTls) &&
        !WinNetEntropyPrepare()) {
        error = "Could not collect random numbers for encryption (timing entropy failed).";
        return false;
    }
#endif
    return setup.host ? RunHost() : RunClient();
}

bool KNetwork::ResolveLobbyMode(const KConnection& candidate, KEncryption& mode) const {
    int forced = setup.forceEncryption ? static_cast<int>(setup.encryption) : -1;
    if (!CombineForce(forced, candidate.forcedMode)) return false;
    bool legacy = candidate.Open() && !candidate.control.tls;
    for (int i = 0; i < KMaxPlayers - 1; ++i) {
        if (!peers[i].Open()) continue;
        if (!CombineForce(forced, peers[i].forcedMode)) return false;
        legacy = legacy || !peers[i].control.tls;
    }
    for (size_t viewer = 0; viewer < spectators.size(); ++viewer) {
        const KConnection& peer = spectators[viewer].connection;
        if (!CombineForce(forced, peer.forcedMode)) return false;
        legacy = legacy || !peer.control.tls;
    }
    mode = forced < 0 ? setup.encryption : static_cast<KEncryption>(forced);
    return !legacy || mode == KEncryptNone;
}

bool KNetwork::AcceptPeer(SOCKET listener, KConnection& peer, bool running) {
    if (!pendingSockets.empty()) {
        peer.control.socket = pendingSockets.front();
        pendingSockets.erase(pendingSockets.begin());
    } else {
        if (!Wait(listener, false, GetTickCount(), 150, &cancel)) return false;
        peer.control.socket = accept(listener, NULL, NULL);
    }
    if (!peer.Open() || !Configure(peer.control.socket)) return false;
    if (hostCertificate.empty()) return setup.encryption == KEncryptNone;
    const int protocol = PeekProtocol(peer.control.socket, 1500, &cancel);
    KEncryption mode = setup.encryption;
    if (protocol == Hello) {
        // A legacy peer can only stay if the host can return to plaintext when a forced guest leaves.
        return setup.encryption == KEncryptNone && (running || ResolveLobbyMode(peer, mode));
    }
    if (protocol != tlsHandshake) return false;
    BYTE marker;
    if (setup.udp && !Transfer(peer.control, &marker, 1, false, GetTickCount(), setupTimeout, &cancel)) return false;
    if (!StartTls(peer.control, &hostCertificate, &hostPrivateKey, !setup.certificateFile.empty(),
                  false, "", &cancel, &setup)) return false;
    KBytes policy;
    if (!ReceivePacket(peer, EncryptionPolicy, policy, 1, setupTimeout, &cancel) || policy.size() != 1 ||
        (policy[0] != 255 && policy[0] > KEncryptAll)) return false;
    peer.forcedMode = policy[0] == 255 ? -1 : policy[0];
    const bool accepted = running ? peer.forcedMode < 0 || peer.forcedMode == mode : ResolveLobbyMode(peer, mode);
    return SendPacket(peer, EncryptionPolicy, KBytes(1, accepted ? static_cast<BYTE>(mode) : 255), setupTimeout, &cancel) && accepted;
}

bool KNetwork::SetPeerTransport(SOCKET listener, KConnection& peer, KEncryption mode) {
    if (!peer.control.tls) return mode == KEncryptNone;
    KBytes packet(1, static_cast<BYTE>(mode));
    if (mode == KEncryptAll) return SendPacket(peer, Transport, packet, setupTimeout, &cancel);
    BYTE token[32];
    if (!RandomBytes(token, sizeof(token))) return false;
    Append(packet, token, sizeof(token));
    if (!SendPacket(peer, Transport, packet, setupTimeout, &cancel)) return false;
    const DWORD started = GetTickCount();
    while (Wait(listener, false, started, setupTimeout, &cancel)) {
        Socket candidate(accept(listener, NULL, NULL));
        if (candidate.value == INVALID_SOCKET || !Configure(candidate.value)) continue;
        const int first = PeekProtocol(candidate.value, 2000, &cancel);
        if ((first == tlsHandshake || first == Hello) && pendingSockets.size() < 16) {
            // Admit the next guest after pairing this guest's second connection.
            pendingSockets.push_back(candidate.value);
            candidate.Take();
            continue;
        }
        BYTE binding[sizeof(gameplayMarker) - 1 + sizeof(token)];
        if (first != gameplayMarker[0] ||
            !Transfer(candidate.value, binding, sizeof(binding), false, started, setupTimeout, &cancel) ||
            memcmp(binding, gameplayMarker, sizeof(gameplayMarker) - 1) ||
            memcmp(binding + sizeof(gameplayMarker) - 1, token, sizeof(token))) continue;
        BYTE accepted = static_cast<BYTE>(mode);
        if (!Transfer(peer.control, &accepted, 1, true, started, setupTimeout, &cancel)) return false;
        if (mode == KEncryptNone) UsePlainTransport(peer, candidate.Take());
        else peer.gameplay.socket = candidate.Take();
        return true;
    }
    return false;
}

bool KNetwork::ConnectLobby(KConnection& peer) {
    if (setup.listedLegacy && (!setup.forceEncryption || setup.encryption == KEncryptNone)) return true;
#ifdef VNK_WOLFSSL
    if (!StartPeerTls(peer.control, setup, false, "", &cancel)) {
        if (!setup.expectedFingerprint.empty() || !setup.forceEncryption || setup.encryption != KEncryptNone) {
            error = "Could not establish an encrypted lobby with the host.";
            return false;
        }
        peer.Close();
        peer.control.socket = DialGame(hostEndpoint);
        return peer.Open();
    }
    bool generated = false;
    const std::string fingerprint = PeerFingerprint(peer.control, &generated);
    if (fingerprint.empty()) return false;
    if (!setup.expectedFingerprint.empty() && fingerprint != setup.expectedFingerprint) {
        error = "The host's TLS certificate differs from its ZBattle II listing.";
        return false;
    }
    if (!generated) {
        // A directory pin identifies the endpoint even when its listing uses a numeric IP address.
        const std::string name = setup.expectedFingerprint.empty() ? setup.address.substr(0, setup.address.find(':')) : "";
        peer.Close();
        peer.control.socket = DialGame(hostEndpoint);
        if (!peer.Open()) return false;
        if (!StartPeerTls(peer.control, setup, true, name, &cancel)) {
            peer.Close(); // The host can admit other guests while this user decides.
            pendingFingerprint = fingerprint;
            KAtomicSet(&trustDecision, 1);
            while (!cancel && trustDecision == 1) Sleep(25);
            if (cancel || trustDecision != 2) {
                error = "The host's custom TLS certificate was declined.";
                return false;
            }
            peer.control.socket = DialGame(hostEndpoint);
            if (!peer.Open() || !StartPeerTls(peer.control, setup, false, "", &cancel)) return false;
        }
        if (PeerFingerprint(peer.control) != fingerprint) {
            error = "The host's TLS certificate changed during connection.";
            return false;
        }
    }
    const BYTE requested = setup.forceEncryption ? static_cast<BYTE>(setup.encryption) : 255;
    KBytes reply;
    if (!SendPacket(peer, EncryptionPolicy, KBytes(1, requested), setupTimeout, &cancel) ||
        !ReceivePacket(peer, EncryptionPolicy, reply, 1, setupTimeout, &cancel) || reply.size() != 1) return false;
    if (reply[0] > KEncryptAll || (setup.forceEncryption && reply[0] != requested)) {
        error = "The forced encryption level conflicts with the host, another guest, or the running game.";
        return false;
    }
    setup.expectedFingerprint = fingerprint;
    return true;
#else
    return setup.encryption == KEncryptNone;
#endif
}

bool WaitingPeer(const KConnection& peer) {
    char probe;
    bool waitWrite;
    return ChannelIO(peer.control, &probe, 1, false, waitWrite, true) == 0;
}

void AddConnectionDescription(std::string& info, const char* name, const KConnection& peer, bool udp) {
    if (!peer.Open()) return;
    if (!info.empty()) info += "\r\n";
    info += name;
    info += udp ? "  UDP  " : "  TCP  ";
#ifdef VNK_WOLFSSL
    if (peer.control.tls) {
        info += peer.control.tls->details;
        if (peer.gameplay.socket != INVALID_SOCKET) info += "  + plaintext gameplay";
        return;
    }
#endif
    info += "Plaintext";
}

void KNetwork::UpdateConnectionInfo(const KConnection* host) {
    std::string info;
    if (setup.host) {
        char label[24];
        for (int slot = 1; slot < KMaxPlayers; ++slot) {
            sprintf(label, "Player %d", slot + 1);
            AddConnectionDescription(info, label, peers[slot - 1], setup.udp);
        }
        for (size_t index = 0; index < spectators.size(); ++index) {
            sprintf(label, "Spectator %d", static_cast<int>(index + 1));
            AddConnectionDescription(info, label, spectators[index].connection, setup.udp);
        }
    } else AddConnectionDescription(info, "Host", host ? *host : peers[0], setup.udp);
    EnterCriticalSection(&chatLock);
    connectionInfo.swap(info);
    LeaveCriticalSection(&chatLock);
}

std::string KNetwork::ConnectionInfo() {
    EnterCriticalSection(&chatLock);
    std::string info = connectionInfo;
    LeaveCriticalSection(&chatLock);
    return info;
}

bool KNetwork::UpdateWaitingPeer(int slot, bool separate, bool starting, int& delay) {
    KBytes status;
    status.push_back(separate ? 1 : 0);
    status.push_back(starting ? 1 : 0);
    status.push_back(static_cast<BYTE>(slot));
    for (int i = 0; i < 4; ++i) Put32(status, static_cast<DWORD>(ping[i]));
    KBytes choice;
    const KConnection& peer = peers[slot - 1];
    if (!SendPacket(peer, Waiting, status, 1800, &cancel) ||
        !ReceivePacket(peer, Waiting, choice, 1, 1800, &cancel) || choice.size() != 1) return false;
    if (choice[0] > KMaxDelay && choice[0] != 255) return false;
    delay = choice[0] == 255 ? -1 : choice[0];
    return true;
}

bool KNetwork::ReadAdmission(const KConnection& socket, bool running, bool full, KAdmission& admission) {
    KBytes hello;
    if (!ReceivePacket(socket, Hello, hello, 70, 1500, &cancel) ||
        hello.size() < 38) return false;
    BYTE rejection = 0;
    const bool extended = (hello[4] & ExtendedJoin) != 0;
    admission.allowsState = (hello[4] & AllowState) != 0;
    admission.spectator = (hello[4] & WantsSpectator) != 0 || (full && extended && setup.allowSpectators);
    if (memcmp(&hello[0], version, 4) || (running && !extended)) rejection = 3;
    else if (setup.backBuffer && !(hello[4] & CanBackBuffer)) rejection = 7;
    else if (admission.spectator && (!extended || !setup.allowSpectators)) rejection = 5;
    else if (full && !admission.spectator) rejection = 4;
    else if ((running || !setup.state.empty() || (admission.spectator && setup.stateTransfer)) &&
             !admission.allowsState) rejection = 2;
    if (rejection) {
        SendPacket(socket, Welcome, KBytes(1, rejection), 1500, &cancel);
        return false;
    }
    admission.needsRom = memcmp(&hello[5], setup.identity, 32) != 0;
    if (admission.needsRom && (hello[4] & CanFindRom)) {
        KBytes offer(setup.identity, setup.identity + sizeof(setup.identity)), choice;
        if (!SendPacket(socket, RomOffer, offer, setupTimeout, &cancel) ||
            !ReceivePacket(socket, RomChoice, choice, 1, setupTimeout, &cancel) ||
            choice.size() != 1 || choice[0] > 1) return false;
        admission.needsRom = choice[0] == 0;
    }
    if (admission.needsRom && (!setup.romTransfer || !(hello[4] & AllowRom))) {
        SendPacket(socket, Welcome, KBytes(1, 1), 1500, &cancel);
        return false;
    }
    admission.name = Clean(std::string(reinterpret_cast<char*>(&hello[37]), hello.size() - 37), 32);
    return true;
}

bool KNetwork::SendWelcome(const KAdmission& admission, int slot, bool running,
                           const KBytes& save, const KBytes& state) {
    KBytes welcome;
    welcome.push_back(0);
    welcome.push_back(static_cast<BYTE>(slot));
    welcome.push_back(static_cast<BYTE>(setup.players));
    welcome.push_back((setup.stateTransfer ? WelcomeState : 0) | (setup.backBuffer ? WelcomeBackBuffer : 0));
    Append(welcome, setup.identity, sizeof(setup.identity));
    Append(welcome, setup.settings, sizeof(setup.settings));
    Append(welcome, setup.delay, sizeof(setup.delay));
    for (int j = 0; j < setup.players; ++j) {
        welcome.push_back(static_cast<BYTE>(names[j].size()));
        Append(welcome, names[j].data(), names[j].size());
    }
    const bool extended = running || admission.spectator;
    if (extended) Put32(welcome, sequence);
    const KBytes noRom;
    const KConnection& socket = admission.connection;
    return SendPacket(socket, extended ? Joined : Welcome, welcome, setupTimeout, &cancel) &&
           SendPacket(socket, RomImage, admission.needsRom ? setup.rom : noRom, fileTimeout, &cancel) &&
           SendPacket(socket, Save, save, fileTimeout, &cancel) &&
           SendPacket(socket, State, state, fileTimeout, &cancel);
}

bool KNetwork::RunHost() {
    Socket listener;
    if (setup.udp) {
        udpHost = new KUdpBridge;
        listener.Reset(udpHost->Listen(setup.port));
        if (listener.value == INVALID_SOCKET) { error = "Could not listen on the UDP game port."; return false; }
    } else {
        listener.Reset(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        if (listener.value == INVALID_SOCKET || !Configure(listener.value)) return false;
        sockaddr_in local;
        memset(&local, 0, sizeof(local));
        local.sin_family = AF_INET;
        local.sin_port = htons(setup.port);
        int exclusive = 1;
        setsockopt(listener.value, SOL_SOCKET, ~SO_REUSEADDR, reinterpret_cast<char*>(&exclusive), sizeof(exclusive));
        if (bind(listener.value, reinterpret_cast<sockaddr*>(&local), sizeof(local)) || listen(listener.value, 3)) {
            error = "Could not listen on the TCP game port.";
            return false;
        }
    }

    Connection directory;
    if (!setup.directory.empty()) {
        if (setup.encryption != KEncryptNone && !setup.directoryTls) {
            error = "Check TLS directory to list a game that uses encryption.";
            return false;
        }
        if (!ConnectDirectory(directory, setup.directory, setup.directoryTls, &cancel)) {
            error = "Could not connect to the directory. For TLS, check the port and server certificate.";
            return false;
        }
        std::string reply = Register(directory.value.control, listener.value, setup, hostFingerprint, udpHost, &cancel);
        if (reply != "OK") {
            if (reply == "ERR_PORT") error = setup.udp ?
                "The directory could not verify your UDP game port. Check UDP port forwarding." :
                "The directory could not verify your TCP game port. Check TCP port forwarding.";
            else error = "Could not list the game. Check the directory address and version or clear List my game.";
            return false;
        }
    }
    DWORD heartbeat = GetTickCount();
    DWORD lastPing = heartbeat;
    DWORD lastStatus = heartbeat - 300;
    self = 0;
    names[0] = Clean(setup.nick, 32);
    bool needsRom[3] = { false, false, false };
    bool allowsState[3] = { false, false, false };
    int player = 1;
    int publishedPlayers = player;
    while (!cancel) {
        for (int i = 0; i < player - 1; ++i) {
            if (WaitingPeer(peers[i])) continue;
            peers[i].Close();
            --player;
            for (int j = i; j < player - 1; ++j) {
                peers[j] = peers[j + 1];
                needsRom[j] = needsRom[j + 1];
                allowsState[j] = allowsState[j + 1];
                names[j + 1] = names[j + 2];
                KAtomicSet(&ping[j + 1], ping[j + 2]);
            }
            peers[player - 1] = KConnection();
            KAtomicSet(&ping[player], -1);
            KAtomicSet(&waiting, player);
            KAtomicSet(&startRequested, 0);
            UpdateConnectionInfo();
            --i;
        }
        for (size_t viewer = 0; viewer < spectators.size();) {
            if (WaitingPeer(spectators[viewer].connection)) ++viewer;
            else {
                spectators[viewer].connection.Close();
                spectators.erase(spectators.begin() + viewer);
                KAtomicSet(&waitingSpectators, static_cast<LONG>(spectators.size()));
                UpdateConnectionInfo();
                if (!CanStart()) KAtomicSet(&startRequested, 0);
            }
        }
        if (directory.value.Open() &&
            (GetTickCount() - heartbeat >= 5000 || publishedPlayers != player)) {
            char command[24] = "PING\n";
            if (publishedPlayers != player) sprintf(command, "COUNT\t%d\n", player);
            if (DirectoryRequest(directory.value.control, command) != "OK") {
                error = "The waiting-game directory connection was lost.";
                return false;
            }
            heartbeat = GetTickCount();
            publishedPlayers = player;
        }
        if (CanStart() && startRequested) break;
        if (player > 1 && GetTickCount() - lastPing >= 3000) {
            for (int p = 1; p < player; ++p) {
                int millis = MeasurePing(peers[p - 1], &cancel, 1);
                if (millis >= 0) KAtomicSet(&ping[p], millis);
                else shutdown(peers[p - 1].control.socket, SD_BOTH);
            }
            lastPing = GetTickCount();
        }
        if (player > 1 && GetTickCount() - lastStatus >= 300) {
            for (int p = 1; p < player; ++p) {
                int choice;
                if (!UpdateWaitingPeer(p, player > 2 && SeparateDelay(), false, choice))
                    shutdown(peers[p - 1].control.socket, SD_BOTH);
            }
            lastStatus = GetTickCount();
        }
        if (startRequested) continue;
        Connection peer;
        KAdmission admission;
        if (!AcceptPeer(listener.value, peer.value, false) ||
            !ReadAdmission(peer.value, false, player >= setup.maxPlayers, admission)) continue;
        if (admission.spectator) {
            if (spectators.size() >= spectatorLimit) SendPacket(peer.value, Welcome, KBytes(1, 4), 1500, &cancel);
            else if (SendPacket(peer.value, Watching, KBytes(), 1500, &cancel)) {
                admission.connection = peer.value;
                spectators.push_back(admission);
                peer.Take();
                KAtomicSet(&waitingSpectators, static_cast<LONG>(spectators.size()));
                UpdateConnectionInfo();
            }
            continue;
        }
        int millis = MeasurePing(peer.value, &cancel, 3);
        if (millis < 0 || startRequested) continue;
        needsRom[player - 1] = admission.needsRom;
        allowsState[player - 1] = admission.allowsState;
        names[player] = admission.name;
        peers[player - 1] = peer.Take();
        KAtomicSet(&ping[player], millis);
        KAtomicSet(&waiting, ++player);
        UpdateConnectionInfo();
        lastStatus = GetTickCount() - 300;
    }
    directory.value.Close();
    if (cancel) return false;
    KEncryption mode;
    if (!ResolveLobbyMode(KConnection(), mode)) return false;
    setup.encryption = mode;
    KAtomicSet(&encryptionReady, 1);
    setup.players = setup.allowLateJoin ? setup.maxPlayers : player;

    for (int p = 0; p < player - 1; ++p) setup.stateTransfer = setup.stateTransfer && allowsState[p];
    int maxPing = 0;
    for (int slot = 0; slot < setup.players; ++slot) {
        if (ping[slot] > maxPing) maxPing = ping[slot];
    }
    bool separate = player > 2 && SeparateDelay();
    int hostDelay = static_cast<int>(inputDelay);
    for (int pindex = 0; pindex < setup.players; ++pindex) {
        int manual = hostDelay;
        if (pindex > 0 && pindex < player) {
            int guestDelay;
            if (!UpdateWaitingPeer(pindex, separate, true, guestDelay)) return false;
            if (separate) manual = guestDelay;
        }
        setup.delay[pindex] = manual >= 0 ? static_cast<BYTE>(manual) : setup.backBuffer ? 0 :
            AutomaticDelay(separate ? static_cast<int>(ping[pindex]) : maxPing, setup.settings[3] != 0);
        firstInput[pindex] = setup.delay[pindex];
    }

    for (int i = 0; i < player - 1; ++i) {
        if (!SetPeerTransport(listener.value, peers[i], mode)) return false;
        KAdmission admission;
        admission.connection = peers[i];
        admission.needsRom = needsRom[i];
        if (!SendWelcome(admission, i + 1, false, setup.save, setup.state)) return false;
    }
    for (size_t viewer = 0; viewer < spectators.size();) {
        if (SetPeerTransport(listener.value, spectators[viewer].connection, mode) &&
            SendWelcome(spectators[viewer], KMaxPlayers, false, setup.save, setup.state)) ++viewer;
        else {
            spectators[viewer].connection.Close();
            spectators.erase(spectators.begin() + viewer);
        }
    }
    UpdateConnectionInfo();
    if (setup.allowLateJoin) this->listener = listener.Take();
    else {
        for (size_t pending = 0; pending < pendingSockets.size(); ++pending) closesocket(pendingSockets[pending]);
        pendingSockets.clear();
    }
    return true;
}

bool KNetwork::RunClient() {
    std::vector<KRomEntry> library;
    KScanRoms(library, &cancel);
    if (cancel) return false;
    W32S_TRACE(("client: address '%s' port %u udp %d", setup.address.c_str(), (unsigned)setup.port, setup.udp ? 1 : 0));
    if (!Endpoint(setup.address, setup.port, hostEndpoint)) { error = "Could not resolve the game host."; return false; }
    Connection host(DialGame(hostEndpoint));
    if (!host.value.Open()) { error = "Could not connect to the game host."; return false; }
    if (!ConnectLobby(host.value)) return false;
    UpdateConnectionInfo(&host.value);
    bool transportReady = !host.value.control.tls;
    if (transportReady) {
        setup.encryption = KEncryptNone;
        KAtomicSet(&encryptionReady, 1);
    }
    KBytes hello;
    Append(hello, version, 4);
    hello.push_back((setup.romTransfer ? AllowRom : 0) | (setup.stateTransfer ? AllowState : 0) |
                    (setup.spectate ? WantsSpectator : 0) | CanFindRom | ExtendedJoin | CanBackBuffer);
    Append(hello, setup.identity, sizeof(setup.identity));
    std::string nick = Clean(setup.nick, 32);
    if (nick.empty()) nick = "Player";
    Append(hello, nick.data(), nick.size());
    KBytes welcome;
    if (!SendPacket(host.value, Hello, hello, setupTimeout, &cancel)) return false;
    BYTE kind;
    KBytes offeredIdentity;
    do {
        if (!ReceivePacket(host.value, 0, welcome, 45 + 4 * 33 + 4, 30 * 60 * 1000, &cancel, &kind)) return false;
        if (kind == Probe && (welcome.size() != 1 || !SendPacket(host.value, Probe, welcome, setupTimeout, &cancel))) return false;
        if (kind == RomOffer) {
            if (!offeredIdentity.empty() || welcome.size() != sizeof(setup.identity)) return false;
            offeredIdentity = welcome;
            for (size_t i = 0; i < library.size() && !cancel; ++i) {
                if (!memcmp(library[i].identity, &welcome[0], sizeof(setup.identity)) &&
                    KMatchRomPath(library[i].path.c_str(), &welcome[0])) {
                    setup.localRom = library[i].path;
                    break;
                }
            }
            if (!SendPacket(host.value, RomChoice, KBytes(1, setup.localRom.empty() ? 0 : 1), setupTimeout, &cancel)) return false;
        }
        if (kind == Waiting) {
            if (welcome.size() != 19 || welcome[0] > 1 || welcome[1] > 1 || welcome[2] < 1 || welcome[2] > 3) return false;
            for (int i = 0; i < 4; ++i) KAtomicSet(&ping[i], static_cast<LONG>(Get32(&welcome[3 + i * 4])));
            SetSeparateDelay(welcome[0] != 0);
            KAtomicSet(&waitingSlot, welcome[2]);
            KAtomicSet(&startRequested, welcome[1]);
            KBytes choice(1, static_cast<BYTE>(inputDelay));
            if (!SendPacket(host.value, Waiting, choice, setupTimeout, &cancel)) return false;
        }
        if (kind == Watching) {
            if (!welcome.empty()) return false;
            KAtomicSet(&waitingSlot, KMaxPlayers);
        }
        if (kind == Transport) {
            if (transportReady || welcome.empty() || (setup.forceEncryption && welcome[0] != setup.encryption) ||
                !ConnectGameTransport(host.value, welcome)) {
                error = "Could not establish the agreed game encryption level.";
                return false;
            }
            setup.encryption = static_cast<KEncryption>(welcome[0]);
            transportReady = true;
            KAtomicSet(&encryptionReady, 1);
            UpdateConnectionInfo(&host.value);
        }
    } while (kind == Probe || kind == Waiting || kind == RomOffer || kind == Watching || kind == Transport);
    if ((kind != Welcome && kind != Joined) || welcome.empty()) return false;
    if (welcome[0]) {
        if (welcome[0] == 1) error = "No matching ROM. Open it or allow ROM transfer on both sides.";
        else if (welcome[0] == 2) error = "The host requires state transfer. Enable it to join.";
        else if (welcome[0] == 4) error = "The host's waiting game is full.";
        else if (welcome[0] == 5) error = "The host has disabled spectators.";
        else if (welcome[0] == 6) error = "The running game has no room for another connection.";
        else if (welcome[0] == 7) error = "Update VirtuaNES-K to join a Back Buffer game.";
        else error = "Use the same VirtuaNES-K version as the host.";
        return false;
    }
    if (!transportReady || welcome.size() < 45 || welcome[2] < 1 || welcome[2] > KMaxPlayers || !welcome[1] ||
        (welcome[1] >= welcome[2] && (kind != Joined || welcome[1] != KMaxPlayers)) ||
        (setup.spectate && welcome[1] != KMaxPlayers)) return false;
    if (!offeredIdentity.empty() && memcmp(&welcome[4], &offeredIdentity[0], sizeof(setup.identity))) return false;
    self = welcome[1];
    setup.players = welcome[2];
    const bool acceptsSnapshot = setup.stateTransfer;
    setup.stateTransfer = acceptsSnapshot && (welcome[3] & WelcomeState) != 0;
    setup.backBuffer = (welcome[3] & WelcomeBackBuffer) != 0;
    memcpy(setup.identity, &welcome[4], sizeof(setup.identity));
    memcpy(setup.settings, &welcome[36], sizeof(setup.settings));
    memcpy(setup.delay, &welcome[41], sizeof(setup.delay));
    for (int player = 0; player < setup.players; ++player) if (setup.delay[player] > KMaxDelay) return false;
    size_t position = 45;
    for (int i = 0; i < setup.players; ++i) {
        if (position >= welcome.size()) return false;
        size_t length = welcome[position++];
        if (length > 32 || length > welcome.size() - position) return false;
        names[i] = Clean(std::string(reinterpret_cast<const char*>(&welcome[0] + position), length), 32);
        position += length;
    }
    if (kind == Joined) {
        if (welcome.size() - position != 4) return false;
        sequence = Get32(&welcome[position]);
        position += 4;
    }
    setup.rom.clear();
    if (position != welcome.size() ||
        !ReceivePacket(host.value, RomImage, setup.rom, setup.romTransfer && setup.localRom.empty() ? romLimit : 0, fileTimeout, &cancel) ||
        !ReceivePacket(host.value, Save, setup.save, saveLimit, fileTimeout, &cancel) ||
        !ReceivePacket(host.value, State, setup.state, (kind == Joined ? acceptsSnapshot : setup.stateTransfer) ? stateLimit : 0,
                       fileTimeout, &cancel)) return false;
    peers[0] = host.Take();
    return true;
}

unsigned __stdcall KNetwork::AdmissionThread(void* context) {
    KNetwork& net = *static_cast<KNetwork*>(context);
    while (!net.cancel) {
        Connection socket;
        KAdmission admission;
        if (!net.AcceptPeer(net.listener, socket.value, true) ||
            !net.ReadAdmission(socket.value, true, false, admission) ||
            !net.SetPeerTransport(net.listener, socket.value, net.setup.encryption)) continue;
        bool queued = false;
        EnterCriticalSection(&net.chatLock);
        if (!net.pendingAdmission.connection.Open()) {
            net.pendingAdmission = admission;
            net.pendingAdmission.connection = socket.Take();
            queued = true;
        }
        LeaveCriticalSection(&net.chatLock);
        if (!queued) SendPacket(socket.value, Welcome, KBytes(1, 6), 1500, &net.cancel);
    }
    return 0;
}

void KNetwork::AdmitRunningPeer(NES* nes, const KBytes& state) {
    KAdmission admission;
    EnterCriticalSection(&chatLock);
    if (pendingAdmission.connection.Open()) {
        admission = pendingAdmission;
        pendingAdmission.connection = KConnection();
    }
    LeaveCriticalSection(&chatLock);
    if (!admission.connection.Open()) return;
    Connection socket(admission.connection);
    int slot = 1;
    while (slot < setup.players && peers[slot - 1].Open()) ++slot;
    if (slot == setup.players && setup.allowSpectators) admission.spectator = true;
    if (admission.spectator) slot = KMaxPlayers;
    if ((admission.spectator && spectators.size() == spectatorLimit) ||
        (!admission.spectator && slot == setup.players)) {
        SendPacket(socket.value, Welcome, KBytes(1, 6), 1500, &cancel);
        return;
    }
    KBytes snapshot, save;
    if (state.empty() && !KCaptureState(nes, snapshot)) return;
    KCaptureSave(nes, save, setup.rom);
    if (!admission.spectator) names[slot] = admission.name;
    if (!SendWelcome(admission, slot, true, save, state.empty() ? snapshot : state)) {
        if (!admission.spectator) names[slot].erase();
        return;
    }
    if (admission.spectator) {
        spectators.push_back(admission);
        socket.Take();
    } else {
        firstInput[slot] = sequence + setup.delay[slot];
        peers[slot - 1] = socket.Take();
    }
    UpdateConnectionInfo();
}

std::string KNetwork::TakeOutgoing() {
    std::string message;
    EnterCriticalSection(&chatLock);
    if (!outgoing.empty()) { message.swap(outgoing.front()); outgoing.erase(outgoing.begin()); }
    LeaveCriticalSection(&chatLock);
    return message;
}

bool KNetwork::SendInput(unsigned long tick, BYTE input, const std::string& message) {
    KBytes packet;
    Put32(packet, tick);
    packet.push_back(input);
    Append(packet, message.data(), message.size());
    return SendPacket(peers[0], Input, packet, frameTimeout, &cancel);
}

bool KNetwork::ReadFrame(const KBytes& packet, KFrame& frame) {
    if (packet.size() < 12 || Get32(&packet[0]) != sequence) return false;
    frame.pads = Get32(&packet[4]);
    DWORD length = Get32(&packet[8]);
    if (length > stateLimit || length > packet.size() - 12 || (length && !setup.stateTransfer)) return false;
    frame.state.assign(packet.begin() + 12, packet.begin() + 12 + length);
    size_t pos = 12 + length;
    if (setup.settings[4]) {
        if (pos >= packet.size() || packet[pos] > 9) return false;
        frame.disk = packet[pos++];
    }
    while (pos < packet.size()) {
        size_t chars = packet[pos++];
        if (chars > packet.size() - pos || frame.chat.size() == KMaxPlayers) return false;
        frame.chat.push_back(Clean(std::string(reinterpret_cast<const char*>(&packet[0] + pos), chars), 200));
        pos += chars;
    }
    ++sequence;
    return true;
}

void KNetwork::AddChat(KFrame& frame, int player, const std::string& message) {
    if (message.empty()) return;
    frame.chat.push_back(names[player] + ": " + message);
    KBridgeSend(KBridgeHost, names[player].c_str(), message, player != 0);
}

bool KNetwork::DropPlayer(int slot) {
    if (!setup.allowLateJoin || cancel) return false;
    peers[slot - 1].Close();
    inputReaders[slot - 1].Reset();
    names[slot].erase();
    UpdateConnectionInfo();
    return true;
}

int FlushViewerChannel(const KChannel& channel, KBytes& bytes, size_t& offset) {
    if (offset == bytes.size()) return 1;
    const size_t remaining = bytes.size() - offset;
    const int amount = static_cast<int>(remaining > 16384 ? 16384 : remaining);
    bool waitWrite;
    const int sent = ChannelIO(channel, &bytes[offset], amount, true, waitWrite);
    if (sent <= 0) return sent;
    offset += sent;
    return offset == bytes.size() ? 1 : 0;
}

bool QueueViewerFrame(KAdmission& viewer, const KBytes& packet) {
    if (viewer.output.size() >= 120 || viewer.queuedBytes >= stateLimit * 2) return false;
    viewer.output.push_back(KWirePacket());
    KWirePacket& wire = viewer.output.back();
    EncodePacket(viewer.connection, Frame, packet, wire);
    viewer.queuedBytes += wire.gameplay.size() + wire.control.size();
    for (int i = 0; i < 8 && !viewer.output.empty(); ++i) {
        KWirePacket& first = viewer.output.front();
        int status = FlushViewerChannel(viewer.connection.gameplay, first.gameplay, viewer.offset);
        if (status > 0) status = FlushViewerChannel(viewer.connection.control, first.control, viewer.controlOffset);
        if (status <= 0) return status == 0;
        viewer.queuedBytes -= first.gameplay.size() + first.control.size();
        viewer.output.pop_front();
        viewer.offset = viewer.controlOffset = 0;
    }
    return true;
}

bool KNetwork::SendFrame(KFrame& frame, const KBytes& state) {
    std::string message;
    if (frame.chat.size() < KMaxPlayers && KBridgeReceive(KBridgeHost, message))
        frame.chat.push_back(message);
    frame.state = state;
    KBytes packet;
    Put32(packet, sequence++);
    Put32(packet, frame.pads);
    Put32(packet, static_cast<DWORD>(state.size()));
    if (!state.empty()) Append(packet, &state[0], state.size());
    if (setup.settings[4]) {
        if (!diskCommands.empty()) {
            frame.disk = diskCommands.front();
            diskCommands.pop_front();
        }
        packet.push_back(frame.disk);
    }
    for (size_t chat = 0; chat < frame.chat.size(); ++chat) {
        packet.push_back(static_cast<BYTE>(frame.chat[chat].size()));
        Append(packet, frame.chat[chat].data(), frame.chat[chat].size());
    }
    for (int p = 0; p < setup.players - 1; ++p) {
        if (!peers[p].Open()) continue;
        if (!SendPacket(peers[p], Frame, packet, state.empty() ? frameTimeout : fileTimeout, &cancel) &&
            !DropPlayer(p + 1)) return false;
    }
    for (size_t index = 0; index < spectators.size();) {
        // A slow viewer is dropped instead of holding up controller frames.
        if (QueueViewerFrame(spectators[index], packet)) ++index;
        else {
            spectators[index].connection.Close();
            spectators.erase(spectators.begin() + index);
            UpdateConnectionInfo();
        }
    }
    return true;
}

void KNetwork::QueueDisk(BYTE command) {
    if (Host() && setup.settings[4] && command <= 8 && diskCommands.size() < 16)
        diskCommands.push_back(static_cast<BYTE>(command + 1));
}

bool KNetwork::Exchange(BYTE input, KFrame& frame, const KBytes& state, NES* nes) {
    if (cancel) return false;
    if (IsKaillera()) return ExchangeKaillera(input, frame, state);
    const std::string message = TakeOutgoing();
    KBytes packet;
    if (!Host()) {
        return (Spectating() || SendInput(sequence + setup.delay[self], input, message)) &&
               ReceivePacket(peers[0], Frame, packet, stateLimit + 900, fileTimeout, &cancel) &&
               ReadFrame(packet, frame);
    }

    if (admissionWorker) AdmitRunningPeer(nes, state);
    localInputs[(sequence + setup.delay[0]) % sizeof(localInputs)] = input;
    frame.pads = sequence >= setup.delay[0] ? localInputs[sequence % sizeof(localInputs)] : 0;
    AddChat(frame, 0, message);
    for (int slot = 1; slot < setup.players; ++slot) {
        if (!peers[slot - 1].Open() || sequence < firstInput[slot]) continue;
        if (!ReceivePacket(peers[slot - 1], Input, packet, 5 + chatLimit, frameTimeout, &cancel) ||
            packet.size() < 5 || Get32(&packet[0]) != sequence) {
            if (!DropPlayer(slot)) return false;
            continue;
        }
        frame.pads |= static_cast<DWORD>(packet[4]) << (slot * 8);
        AddChat(frame, slot, Clean(std::string(reinterpret_cast<const char*>(&packet[0] + 5), packet.size() - 5), chatLimit));
    }
    return SendFrame(frame, state);
}

bool KNetwork::SubmitInput(BYTE input) {
    if (cancel) return false;
    if (PendingFrames() >= KBackBufferFrames) return true;
    if (!PendingFrames()) lastFrameTime = GetTickCount();

    const unsigned long tick = submitted + setup.delay[self];
    const std::string message = TakeOutgoing();
    if (!Host() && !SendInput(tick, input, message)) return false;
    if (Host()) localChat[submitted % KBackBufferFrames] = message;
    localInputs[tick % sizeof(localInputs)] = input;
    ++submitted;
    return true;
}

DWORD KNetwork::PredictPads(DWORD lastPads, unsigned long offset) const {
    const unsigned long tick = sequence + offset;
    const BYTE input = static_cast<LONG>(tick - inputStart) >= 0 ? localInputs[tick % sizeof(localInputs)] : 0;
    const int shift = self * 8;
    return (lastPads & ~(0xffUL << shift)) | (static_cast<DWORD>(input) << shift);
}

int KNetwork::PollFrame(KFrame& frame, const KBytes& state, NES* nes) {
    if (cancel) return -1;
    if (!PendingFrames()) return 0;
    const DWORD elapsed = GetTickCount() - lastFrameTime;
    if (!Host()) {
        const int ready = frameReader.Poll(peers[0], Frame, stateLimit + 900);
        const DWORD timeout = frameReader.body.size() > 900 ? fileTimeout : frameTimeout;
        if (ready <= 0) return ready < 0 || elapsed >= timeout ? -1 : 0;
        if (!ReadFrame(frameReader.body, frame)) return -1;
        frameReader.Reset();
        lastFrameTime = GetTickCount();
        return 1;
    }

    if (!frameStarted) {
        if (admissionWorker) AdmitRunningPeer(nes, state);
        frameStarted = true;
    }
    bool waitingForInput = false;
    for (int slot = 1; slot < setup.players; ++slot) {
        KPacketReader& reader = inputReaders[slot - 1];
        if (inputReady[slot - 1] || !peers[slot - 1].Open() ||
            static_cast<LONG>(sequence - firstInput[slot]) < 0) continue;
        const int ready = reader.Poll(peers[slot - 1], Input, 5 + chatLimit);
        if (ready > 0 && reader.body.size() >= 5 && Get32(&reader.body[0]) == sequence)
            inputReady[slot - 1] = true;
        else if (ready == 0 && elapsed < frameTimeout)
            waitingForInput = true;
        else if (!DropPlayer(slot)) return -1;
    }
    if (waitingForInput) return 0;

    frame.pads = PredictPads(0, 0);
    AddChat(frame, 0, localChat[sequence % KBackBufferFrames]);
    for (int player = 1; player < setup.players; ++player) {
        if (!inputReady[player - 1]) continue;
        KPacketReader& reader = inputReaders[player - 1];
        const KBytes& packet = reader.body;
        frame.pads |= static_cast<DWORD>(packet[4]) << (player * 8);
        AddChat(frame, player, Clean(std::string(reinterpret_cast<const char*>(&packet[0] + 5), packet.size() - 5), chatLimit));
        reader.Reset();
        inputReady[player - 1] = false;
    }
    frameStarted = false;
    if (!SendFrame(frame, state)) return -1;
    lastFrameTime = GetTickCount();
    return 1;
}
void KNetwork::Chat(const char* text) {
    if (!Connected() || (!IsKaillera() && Spectating())) return;
    std::string clean = Clean(text, chatLimit);
    EnterCriticalSection(&chatLock);
    if (!clean.empty() && outgoing.size() < 16) outgoing.push_back(clean);
    LeaveCriticalSection(&chatLock);
}

void KNetwork::QueueWindowChat(const std::string& text) {
    EnterCriticalSection(&chatLock);
    if (windowChat.size() == 128) windowChat.erase(windowChat.begin());
    windowChat.push_back(text);
    LeaveCriticalSection(&chatLock);
    PostMessage(CApp::GetHWnd(), WM_KNET_CHAT_UPDATE, 0, 0);
}

void KNetwork::ResetWindowChat() {
    EnterCriticalSection(&chatLock);
    windowChat.clear();
    windowChatReset = true;
    LeaveCriticalSection(&chatLock);
    PostMessage(CApp::GetHWnd(), WM_KNET_CHAT_UPDATE, 0, 0);
}

bool KNetwork::TakeWindowChat(std::vector<std::string>& messages) {
    EnterCriticalSection(&chatLock);
    messages.swap(windowChat);
    bool reset = windowChatReset;
    windowChatReset = false;
    LeaveCriticalSection(&chatLock);
    return reset;
}

bool KListGames(const char* directory, bool secure, std::vector<std::string>& addresses,
                std::vector<std::string>& labels, std::vector<std::string>& fingerprints,
                std::vector<BYTE>& transports) {
    Connection socket;
    if (!ConnectDirectory(socket, directory, secure, NULL)) return false;
    std::string line = DirectoryRequest(socket.value.control, secure ? "LIST7\n" : "LISTUDP\n");
    const bool hasTransport = line != "ERR";
    if (line == "ERR") {
        socket.value.Close();
        if (!ConnectDirectory(socket, directory, secure, NULL)) return false;
        line = DirectoryRequest(socket.value.control, secure ? "LIST6\n" : "LIST3\n");
    }
    const bool roster = secure || line != "ERR";
    const bool hasFingerprints = secure && line != "ERR";
    if (line == "ERR") {
        socket.value.Close();
        if (!ConnectDirectory(socket, directory, secure, NULL)) return false;
        line = DirectoryRequest(socket.value.control, secure ? "LIST4\n" : "LIST2\n");
    }
    DWORD started = GetTickCount();
    do {
        if (line == "END") return true;
        if (labels.size() == 100) return false;
        std::vector<std::string> fields;
        size_t start = 0, end;
        do {
            end = line.find('\t', start);
            fields.push_back(line.substr(start, end == std::string::npos ? end : end - start));
            start = end + 1;
        } while (end != std::string::npos);
        const size_t capacity = roster ? 3 : 2;
        if (fields.size() != capacity + (hasFingerprints ? 6 : secure ? 4 : 3) + (hasTransport ? 1 : 0) ||
            fields[0] != "GAME" || fields[1].empty()) return false;
        const bool udp = hasTransport && fields.back() == "udp";
        if (hasTransport && !udp && fields.back() != "tcp") return false;
        KEncryption mode = KEncryptNone;
        bool forced = false;
        std::string fingerprint;
        if (secure) {
            const std::string& encodedMode = fields[capacity + 3];
            if (encodedMode.size() != 1 || encodedMode[0] < '0' || encodedMode[0] > '0' + KEncryptAll) return false;
            mode = static_cast<KEncryption>(encodedMode[0] - '0');
            if (hasFingerprints) {
                const std::string& flag = fields[capacity + 4];
                if (flag != "0" && flag != "1") return false;
                forced = flag == "1";
                const std::string& hash = fields[capacity + 5];
                if (hash != "-") {
                    std::string digest;
                    if (hash.size() != 64 || !Unhex(hash, 0, 64, digest)) return false;
                    fingerprint = Hex(digest);
                }
            }
            if (fingerprint.empty() && KUsesTls(mode)) continue; // Older secure listings used a different handshake.
        }
        const std::string& maxPlayers = fields[capacity];
        const std::string currentPlayers = roster ? fields[2] : "?";
        if (maxPlayers.size() != 1 || maxPlayers[0] < '2' || maxPlayers[0] > '4' ||
            (currentPlayers != "?" && (currentPlayers.size() != 1 || currentPlayers[0] < '1' || currentPlayers[0] > maxPlayers[0]))) return false;
        const std::string& encodedTitle = fields[capacity + 1];
        const std::string& encodedHost = fields[capacity + 2];
        std::string title, host;
        if (!Unhex(encodedTitle, 0, encodedTitle.size(), title) || !Unhex(encodedHost, 0, encodedHost.size(), host)) return false;
        addresses.push_back(fields[1]);
        fingerprints.push_back(fingerprint);
        transports.push_back(udp ? 1 : 0);
        host = Clean(ConvertText(host, CP_UTF8, CP_ACP), 32);
        const char* level = mode == KEncryptAll ? "All" : mode == KEncryptData ? "Data" : "None";
        std::string label = currentPlayers + "/" + maxPlayers + " players  " + (host.empty() ? "" : host + " - ") +
                            Clean(ConvertText(title, CP_UTF8, CP_ACP), 160) + "  " + fields[1];
        if (!fingerprint.empty()) label += std::string(forced ? " [Requires " : " [Prefers ") + level + "]";
        if (udp) label += " [UDP]";
        labels.push_back(label);
    } while (ReadLine(socket.value.control, line, started));
    return false;
}

void KNetwork::Close() {
    LONG previous = KAtomicSet(&active, 0);
    KAtomicSet(&cancel, 1);
    KAtomicSet(&KTyping, 0);
    if (worker) {
        WaitForSingleObject(worker, INFINITE);
        CloseHandle(worker);
        worker = NULL;
    }
    if (admissionWorker) {
        WaitForSingleObject(admissionWorker, INFINITE);
        CloseHandle(admissionWorker);
        admissionWorker = NULL;
    }
    if (listener != INVALID_SOCKET) closesocket(listener);
    listener = INVALID_SOCKET;
    for (size_t i = 0; i < pendingSockets.size(); ++i) closesocket(pendingSockets[i]);
    pendingSockets.clear();
    pendingAdmission.connection.Close();
    for (size_t j = 0; j < spectators.size(); ++j) spectators[j].connection.Close();
    spectators.clear();
    KAtomicSet(&waitingSpectators, 0);
    if (previous == 2 && api.end) api.end();
    for (int peerIndex = 0; peerIndex < 3; ++peerIndex) peers[peerIndex].Close();
    delete udpHost;
    udpHost = NULL;
    for (size_t bridge = 0; bridge < udpGuests.size(); ++bridge) delete udpGuests[bridge];
    udpGuests.clear();
    if (!hostPrivateKey.empty()) {
        volatile BYTE* key = &hostPrivateKey[0];
        for (size_t k = 0; k < hostPrivateKey.size(); ++k) key[k] = 0;
        hostPrivateKey.clear();
    }
    hostCertificate.clear();
    hostFingerprint.erase();
    pendingFingerprint.erase();
    KAtomicSet(&trustDecision, 0);
    KAtomicSet(&encryptionReady, 0);
    sequence = 0;
    submitted = inputStart = 0;
    frameStarted = false;
    frameReader.Reset();
    for (int p = 0; p < 3; ++p) inputReaders[p].Reset();
    for (int frame = 0; frame < KBackBufferFrames; ++frame) localChat[frame].erase();
    memset(inputReady, 0, sizeof(inputReady));
    memset(localInputs, 0, sizeof(localInputs));
    EnterCriticalSection(&chatLock);
    outgoing.clear();
    incoming.clear();
    windowChat.clear();
    connectionInfo.erase();
    windowChatReset = false;
    LeaveCriticalSection(&chatLock);
    KAtomicSet(&cancel, 0);
    KAtomicSet(&dropped, 0);
    KAtomicSet(&result, 0);
    KAtomicSet(&startRequested, 0);
}

bool KNetwork::Activate(NES* nes) {
    if (!nes || nes->HasEnabledCheats() || setup.settings[0] > 4 || setup.settings[1] > 4 || setup.settings[2] > 1 ||
        setup.settings[3] > 1 || setup.settings[4] > 1) return false;
    if ((nes->rom->GetMapperNo() == 20) != (setup.settings[4] != 0)) return false;
    if (setup.settings[4] && (setup.backBuffer || setup.stateTransfer || !setup.state.empty())) return false;
    if (!Host() && !setup.state.empty() && !KValidState(nes, setup.state)) return false;
    nes->SetNetSharedSave(!Host());
    nes->SetNetDeterministic(TRUE, setup.players);
    if (!KApplySave(nes, setup)) {
        nes->SetNetSharedSave(FALSE);
        nes->SetNetDeterministic(FALSE);
        return false;
    }
    nes->Command(NES::NESCMD_HWRESET);
    nes->SetRenderMethod(static_cast<NES::RENDERMETHOD>(setup.settings[0]));
    nes->SetIrqType(setup.settings[1]);
    nes->SetFrameIRQmode(setup.settings[2]);
    nes->SetVideoMode(setup.settings[3]);
    if ((!setup.settings[4] && !KApplySave(nes, setup)) || (!setup.state.empty() && !KApplyState(nes, setup.state))) {
        nes->SetNetDeterministic(FALSE);
        return false;
    }
    if (!Host() || !setup.allowLateJoin) setup.rom.clear();
    setup.save.clear();
    setup.state.clear();
    diskCommands.clear();
    submitted = sequence;
    if (!Spectating()) inputStart = sequence + setup.delay[self];
    if (listener != INVALID_SOCKET) {
        unsigned id;
        admissionWorker = reinterpret_cast<HANDLE>(_beginthreadex(NULL, 0, AdmissionThread, this, 0, &id));
        if (!admissionWorker) return false;
    }
    KAtomicSet(&active, kailleraNes ? 2 : 1);
    return true;
}

bool KNetwork::Kaillera(HWND parent, const char* currentRom) {
    Close();
    const std::string path = CPathlib::MakePath(CApp::GetModulePath(), "kailleraclient.dll");
    api.library = LoadLibrary(path.c_str());
#ifdef VNK_W32S
    // 8.3 file systems (Windows 3.1, Windows NT 3.1 FAT): KAILLERA.DLL.
    if (!api.library) api.library = LoadLibrary(CPathlib::MakePath(CApp::GetModulePath(), VNK_KAILLERA_SHORT).c_str());
#endif
    if (!api.library) return false;
    api.init = reinterpret_cast<int (WINAPI*)()>(Export("kailleraInit", 0));
    api.shutdown = reinterpret_cast<int (WINAPI*)()>(Export("kailleraShutdown", 0));
    api.setInfos = reinterpret_cast<int (WINAPI*)(kailleraInfos*)>(Export("kailleraSetInfos", 4));
    api.selectServer = reinterpret_cast<int (WINAPI*)(HWND)>(Export("kailleraSelectServerDialog", 4));
    api.play = reinterpret_cast<int (WINAPI*)(void*, int)>(Export("kailleraModifyPlayValues", 8));
    api.chat = reinterpret_cast<int (WINAPI*)(char*)>(Export("kailleraChatSend", 4));
    api.end = reinterpret_cast<int (WINAPI*)()>(Export("kailleraEndGame", 0));
    if (!api.init || !api.shutdown || !api.setInfos || !api.selectServer || !api.play || !api.chat || !api.end) {
        FreeLibrary(api.library);
        memset(&api, 0, sizeof(api));
        return false;
    }
    kailleraParent = parent;
    std::vector<KRomEntry> library;
    KScanRoms(library);
    std::string currentTitle;
    for (size_t i = 0; i < library.size(); ++i) {
        kailleraGames.insert(std::make_pair(library[i].title, library[i].path));
        if (currentRom && !lstrcmpi(library[i].path.c_str(), currentRom)) currentTitle = library[i].title;
    }
    if (currentRom && *currentRom) {
        if (currentTitle.empty()) currentTitle = KKailleraTitle(currentRom);
        if (!currentTitle.empty()) kailleraGames[currentTitle] = currentRom;
    }
    char appName[] = VIRTUANES_CAPTION;
    std::vector<char> games;
    for (std::map<std::string, std::string>::const_iterator it = kailleraGames.begin(); it != kailleraGames.end(); ++it) {
        const std::string& title = it->first;
        games.insert(games.end(), title.c_str(), title.c_str() + title.size() + 1);
    }
    if (games.empty()) games.push_back(0);
    games.push_back(0);
    kailleraInfos info = { appName, &games[0], KailleraStart, KailleraChat, KailleraDrop, NULL };
    api.init();
    api.setInfos(&info);
    api.selectServer(parent);
    Close();
    api.shutdown();
    FreeLibrary(api.library);
    memset(&api, 0, sizeof(api));
    kailleraParent = NULL;
    kailleraNes = NULL;
    kailleraGames.clear();
    return true;
}

int WINAPI KNetwork::KailleraStart(char* game, int player, int players) {
    if (player < 1 || player > players || players < 1 || players > 4 || !game) return 1;
    std::map<std::string, std::string>::const_iterator entry = KNet.kailleraGames.find(game);
    if (entry == KNet.kailleraGames.end()) {
        api.end();
        MessageBox(KNet.kailleraParent, "Open a matching ROM and reopen Kaillera.",
                   "VirtuaNES-K", MB_OK | MB_ICONERROR);
        return 1;
    }
    KNet.setup = KSetup();
    KNet.kailleraNes = reinterpret_cast<NES*>(SendMessage(KNet.kailleraParent, WM_KNET_KAILLERA_LOAD,
                                                         0, reinterpret_cast<LPARAM>(entry->second.c_str())));
    if (!KNet.kailleraNes || !KReadRom(KNet.kailleraNes, KNet.setup)) {
        SendMessage(KNet.kailleraParent, WM_KNET_KAILLERA_RESUME, 0, 0);
        api.end();
        MessageBox(KNet.kailleraParent, "Open a matching ROM and disable any active cheats before starting.",
                   "VirtuaNES-K", MB_OK | MB_ICONERROR);
        return 1;
    }
    KNet.self = player - 1;
    KNet.setup.players = players;
    KNet.setup.stateTransfer = !KNet.setup.settings[4] && Config.netplay.bKailleraState;
    KAtomicSet(&KNet.dropped, 0);
    if (players == 1) {
        KCaptureSave(KNet.kailleraNes, KNet.setup.save, KNet.setup.rom);
    }
    KBytes startup;
    if (players > 1 && KNet.Host()) {
        Append(startup, KNet.setup.identity, 32);
        Append(startup, KNet.setup.settings, 5);
        startup.push_back(KNet.setup.stateTransfer ? 1 : 0);
        KCaptureSave(KNet.kailleraNes, KNet.setup.save, KNet.setup.rom);
        Append(startup, KNet.setup.save.empty() ? NULL : &KNet.setup.save[0], KNet.setup.save.size());
    }
    bool completed = players > 1 && KNet.KailleraTransfer(startup, 1, saveLimit + 38);
    bool compatible = completed && startup.size() >= 38 && !memcmp(&startup[0], KNet.setup.identity, 32);
    if (compatible && KNet.setup.settings[4]) {
        compatible = startup.size() > 38 && KDiskSaveMatches(KNet.kailleraNes, &startup[38], startup.size() - 38);
    }
    bool agreed = false;
    bool allowState = KNet.setup.stateTransfer;
    DWORD started = GetTickCount();
    while (completed && !KNet.dropped && GetTickCount() - started < setupTimeout) {
        BYTE frame[kailleraBytes * 8];
        memset(frame, 0, sizeof(frame));
        frame[0] = 0x92;
        frame[1] = compatible;
        frame[2] = allowState;
        int bytes = api.play(frame, kailleraBytes);
        if (bytes < 0) break;
        if (!bytes || frame[0] != 0x92) continue;
        if (bytes != players * kailleraBytes) break;
        // A peer with a longer delay may still be sending drain padding.
        int ready = 0;
        while (ready < players && frame[ready * kailleraBytes] == 0x92) ++ready;
        if (ready != players) continue;
        agreed = true;
        for (int i = 0; i < players; ++i) {
            const BYTE* peer = frame + i * kailleraBytes;
            agreed = agreed && peer[0] == 0x92 && peer[1] == 1;
            allowState = allowState && peer[2] == 1;
        }
        break;
    }
    if (compatible && agreed) {
        memcpy(KNet.setup.settings, &startup[32], 5);
        KNet.setup.stateTransfer = allowState && startup[37] != 0;
        KNet.setup.save.assign(startup.begin() + 38, startup.end());
    }
    if ((players > 1 && !(compatible && agreed)) ||
        !SendMessage(KNet.kailleraParent, WM_KNET_KAILLERA_START, 0, 0)) {
        SendMessage(KNet.kailleraParent, WM_KNET_KAILLERA_RESUME, 0, 0);
        api.end();
        MessageBox(KNet.kailleraParent, "Could not synchronize the Kaillera game. Match the ROM, FDS BIOS and VirtuaNES-K version.",
                   "VirtuaNES-K", MB_OK | MB_ICONERROR);
        return 1;
    }
    while (KNet.Connected()) {
#ifdef VNK_W32S
        // No emulator thread: frames run from this loop while the game lasts.
        const DWORD wait = Emu.Idle();
        CEmuThread::Wait(wait > 100 ? 100 : wait);
#else
        MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
#endif
        MSG message;
        while (PeekMessage(&message, NULL, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                PostQuitMessage(static_cast<int>(message.wParam));
                KNet.Close();
                return 0;
            }
            if (message.hwnd == KNet.kailleraParent) {
                CWnd* window = reinterpret_cast<CWnd*>(GetWindowLongPtr(message.hwnd, GWLP_USERDATA));
                if (window && window->PreTranslateMessage(&message)) continue;
            }
            TranslateMessage(&message);
            DispatchMessage(&message);
        }
    }
    return 0;
}

bool KNetwork::KailleraTransfer(KBytes& data, unsigned kind, size_t limit) {
    const size_t packedLimit = limit + limit / 100 + 20;
    KBytes packed;
    if (Host()) {
        if (data.empty() || data.size() > limit) return false;
        Put32(packed, static_cast<DWORD>(data.size()));
        unsigned long compressed = static_cast<unsigned long>(packedLimit - 4);
        packed.resize(packedLimit);
        if (compress(&packed[4], &compressed, &data[0], static_cast<unsigned long>(data.size())) != Z_OK) return false;
        packed.resize(compressed + 4);
    }

    // n02 v0.18 can replay the first value for its first 60 calls. Use
    // identical zeros on every peer so no part of the startup record is lost.
    BYTE frame[kailleraBytes * 8];
    if (kind == 1) {
        for (int warm = 0; warm < 60; ++warm) {
            memset(frame, 0, sizeof(frame));
            if (cancel || dropped || api.play(frame, kailleraBytes) < 0) return false;
        }
    }

    // Send the packed length once, then five raw bytes per call, without
    // frame pacing. A buffering return still queues our outgoing value.
    // Drain with zeros until the last host value comes back in lockstep.
    const BYTE begin = static_cast<BYTE>(0xe0 + kind);
    bool announced = false;
    size_t sent = 0, expected = 0;
    KBytes received;
    DWORD progress = GetTickCount();
    while (!dropped && !cancel && GetTickCount() - progress < 90000) {
        memset(frame, 0, sizeof(frame));
        if (Host() && !announced) {
            frame[0] = begin;
            for (int i = 0; i < 4; ++i) frame[i + 1] = static_cast<BYTE>(packed.size() >> (8 * i));
            announced = true;
        } else if (sent < packed.size()) {
            size_t length = packed.size() - sent;
            if (length > kailleraBytes) length = kailleraBytes;
            memcpy(frame, &packed[sent], length);
            sent += length;
        }
        int bytes = api.play(frame, kailleraBytes);
        if (bytes < 0) return false;
        if (!bytes) continue;
        if (bytes != setup.players * kailleraBytes) return false;
        if (!expected) {
            if (frame[0] != begin) continue;
            expected = Get32(frame + 1);
            if (expected <= 4 || expected > packedLimit) return false;
            received.reserve(expected);
        } else {
            // Even identical cached values represent separate chunks.
            size_t length = expected - received.size();
            if (length > kailleraBytes) length = kailleraBytes;
            Append(received, frame, length);
            if (received.size() == expected) {
                unsigned long size = Get32(&received[0]);
                if (!size || size > limit) return false;
                data.resize(size);
                return uncompress(&data[0], &size, &received[4], static_cast<unsigned long>(expected - 4)) == Z_OK &&
                       size == data.size();
            }
        }
        progress = GetTickCount();
    }
    return false;
}

void KNetwork::Received(const std::string& text) {
    EnterCriticalSection(&chatLock);
    if (incoming.size() < 32) incoming.push_back(Clean(text, 200));
    LeaveCriticalSection(&chatLock);
}

void KNetwork::TakeChat(std::vector<std::string>& messages) {
    EnterCriticalSection(&chatLock);
    messages.swap(incoming);
    LeaveCriticalSection(&chatLock);
}

void WINAPI KNetwork::KailleraChat(char* nick, char* text) {
    if (KNet.IsKaillera() && nick && text) KNet.Received(Clean(nick, 32) + ": " + Clean(text, chatLimit));
}

void WINAPI KNetwork::KailleraDrop(char*, int player) {
    if (player > 0 && player <= KNet.setup.players) KAtomicSet(&KNet.dropped, 1);
}

bool KNetwork::ExchangeKaillera(BYTE input, KFrame& frame, const KBytes& state) {
    if (dropped) return false;
    std::string message;
    EnterCriticalSection(&chatLock);
    if (!outgoing.empty()) { message.swap(outgoing.front()); outgoing.erase(outgoing.begin()); }
    LeaveCriticalSection(&chatLock);
    TakeChat(frame.chat);
    if (!message.empty()) api.chat(const_cast<char*>(message.c_str()));

    if (setup.players == 1) {
        BYTE solo[kailleraBytes * 8] = { input };
        if (cancel || api.play(solo, 1) < 0 || dropped) return false;
        if (!diskCommands.empty()) {
            frame.disk = diskCommands.front();
            diskCommands.pop_front();
        }
        frame.pads = input;
        if (setup.stateTransfer) frame.state = state;
        return true;
    }

    bool announce = Host() && !state.empty() && setup.state.empty();
    if (announce) setup.state = state;
    BYTE block[kailleraBytes * 8];
    const DWORD started = GetTickCount();
    while (!cancel && !dropped && GetTickCount() - started < frameTimeout) {
        memset(block, 0, sizeof(block));
        block[0] = 0x91;
        block[1] = input;
        block[2] = announce;
        if (!diskCommands.empty()) {
            block[3] = diskCommands.front();
            diskCommands.pop_front();
        }
        announce = false;
        int count = api.play(block, kailleraBytes);
        if (count < 0) return false;
        if (!count || block[0] != 0x91) continue;
        if (count != setup.players * kailleraBytes) return false;
        for (int i = 0; i < setup.players; ++i) {
            // During a transition the host can resume before a guest.
            if (block[i * kailleraBytes] == 0 || block[i * kailleraBytes] == 0x92) continue;
            if (block[i * kailleraBytes] != 0x91) return false;
            frame.pads |= static_cast<DWORD>(block[i * kailleraBytes + 1]) << (8 * i);
        }
        frame.disk = block[3];
        if (block[2]) {
            if (!setup.stateTransfer || !KailleraTransfer(setup.state, 2, stateLimit)) return false;
            frame.state.swap(setup.state);
        }
        return true;
    }
    return false;
}
