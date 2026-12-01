#include "KNet.h"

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
#include "NetPlay.h"
#include "KailleraApi.h"
#include "zlib.h"

namespace {
const unsigned long setupTimeout = 8000;
const unsigned long fileTimeout = 45000;
const unsigned long frameTimeout = 4000;
const size_t romLimit = 8 * 1024 * 1024;
const size_t stateLimit = 512 * 1024;
const size_t saveLimit = 128 * 1024;
const size_t chatLimit = 160;
enum Packet { Hello = 1, Welcome, RomImage, Save, State, Input, Frame, Probe, Waiting, RomOffer, RomChoice };
enum { AllowRom = 1, AllowState = 2, CanFindRom = 4 };
const char version[] = "VNK3";
const int kailleraBytes = 16;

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

bool Transfer(SOCKET socket, void* data, size_t size, bool write, DWORD started,
              DWORD timeout, const volatile LONG* cancel) {
    char* bytes = static_cast<char*>(data);
    while (size) {
        if ((cancel && *cancel) || GetTickCount() - started >= timeout) return false;
        int amount = static_cast<int>(size > 65536 ? 65536 : size);
        int done = write ? send(socket, bytes, amount, 0) : recv(socket, bytes, amount, 0);
        if (done <= 0) {
            if (done == 0 || WSAGetLastError() != WSAEWOULDBLOCK ||
                !Wait(socket, write, started, timeout, cancel)) return false;
        } else {
            bytes += done;
            size -= done;
        }
    }
    return true;
}

bool SendPacket(SOCKET socket, BYTE type, const KBytes& data, DWORD timeout,
                const volatile LONG* cancel) {
    KBytes header;
    header.push_back(type);
    Put32(header, static_cast<DWORD>(data.size()));
    DWORD started = GetTickCount();
    return Transfer(socket, &header[0], header.size(), true, started, timeout, cancel) &&
           (data.empty() || Transfer(socket, const_cast<BYTE*>(&data[0]), data.size(), true, started, timeout, cancel));
}

bool ReceivePacket(SOCKET socket, BYTE type, KBytes& data, size_t limit, DWORD timeout,
                   const volatile LONG* cancel, BYTE* receivedType = NULL) {
    BYTE header[5];
    DWORD started = GetTickCount();
    if (!Transfer(socket, header, sizeof(header), false, started, timeout, cancel) || (type && header[0] != type))
        return false;
    if (receivedType) *receivedType = header[0];
    DWORD size = Get32(header + 1);
    if (size > limit) return false;
    data.resize(size);
    return !size || Transfer(socket, &data[0], size, false, started, timeout, cancel);
}

bool Configure(SOCKET socket) {
    unsigned long nonblocking = 1;
    int enabled = 1;
    return ioctlsocket(socket, FIONBIO, &nonblocking) == 0 &&
           setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<char*>(&enabled), sizeof(enabled)) == 0;
}

int MeasurePing(SOCKET socket, const volatile LONG* cancel, int samples) {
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
    if (host.empty() || port < 1024 || port > 65535) return false;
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

SOCKET Dial(const std::string& address, unsigned short port, DWORD timeout, const volatile LONG* cancel) {
    sockaddr_in endpoint;
    if (!Endpoint(address, port, endpoint)) return INVALID_SOCKET;
    Socket socket(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (socket.value == INVALID_SOCKET || !Configure(socket.value)) return INVALID_SOCKET;
    DWORD started = GetTickCount();
    if (connect(socket.value, reinterpret_cast<sockaddr*>(&endpoint), sizeof(endpoint)) != 0) {
        if (WSAGetLastError() != WSAEWOULDBLOCK || !Wait(socket.value, true, started, timeout, cancel))
            return INVALID_SOCKET;
        int error = 0, size = sizeof(error);
        if (getsockopt(socket.value, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) || error)
            return INVALID_SOCKET;
    }
    return socket.Take();
}

bool SendLine(SOCKET socket, const std::string& text) {
    return Transfer(socket, const_cast<char*>(text.data()), text.size(), true, GetTickCount(), 1500, NULL);
}

bool ReadLine(SOCKET socket, std::string& line, DWORD started, const volatile LONG* cancel = NULL) {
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

std::string DirectoryRequest(SOCKET socket, const std::string& message) {
    std::string reply;
    if (socket == INVALID_SOCKET || !SendLine(socket, message) || !ReadLine(socket, reply, GetTickCount())) return "";
    return reply;
}

std::string Register(SOCKET socket, SOCKET listener, const KSetup& setup, const volatile LONG* cancel) {
    char fields[40];
    sprintf(fields, "HOST4\t%u\t%d\t", setup.port, setup.maxPlayers);
    std::string nickname = Clean(setup.nick, 32);
    if (nickname.empty()) nickname = "Player";
    std::string message = fields + Hex(ConvertText(Clean(setup.title, 160), CP_ACP, CP_UTF8)) + "\t" +
        Hex(ConvertText(nickname, CP_ACP, CP_UTF8));
    std::string reply;
    if (socket == INVALID_SOCKET || !SendLine(socket, message + "\n") || !ReadLine(socket, reply, GetTickCount(), cancel)) return "";
    if (reply.compare(0, 7, "VERIFY\t")) return reply == "OK" ? "ERR_VERSION" : reply;
    std::string nonce;
    if (reply.size() != 39 || !Unhex(reply, 7, reply.size(), nonce)) return "";
    const std::string proof = "VNPROOF\t" + reply.substr(7) + "\n";
    const char probe[] = "VNPROBE\n";
    bool answered = false;
    DWORD started = GetTickCount();
    while (!*cancel && GetTickCount() - started < 6500) {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(socket, &readable);
        FD_SET(listener, &readable);
        timeval wait = { 0, 100000 };
        const int ready = select(0, &readable, NULL, NULL, &wait);
        if (ready == SOCKET_ERROR) return "";
        if (!ready) continue;
        if (FD_ISSET(socket, &readable)) {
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

KSetup::KSetup() : host(false), romTransfer(false), stateTransfer(false), separateDelay(false),
                   inputDelay(-1), players(2), maxPlayers(KMaxPlayers), port(10000) {
    memset(identity, 0, sizeof(identity));
    memset(settings, 0, sizeof(settings));
    memset(delay, 0, sizeof(delay));
}

KNetwork::KNetwork() : worker(NULL), sequence(0), self(0), cancel(0), result(0), waiting(0), active(0),
                       dropped(0), startRequested(0), separateDelay(0), inputDelay(-1), waitingSlot(-1),
                       windowChatReset(false), kailleraParent(NULL), kailleraNes(NULL) {
    for (int i = 0; i < 3; ++i) peers[i] = INVALID_SOCKET;
    for (int p = 0; p < 4; ++p) ping[p] = -1;
    memset(localInputs, 0, sizeof(localInputs));
    InitializeCriticalSection(&chatLock);
}

KNetwork::~KNetwork() { Close(); DeleteCriticalSection(&chatLock); }

bool KNetwork::Begin(const KSetup& request) {
    Close();
    setup = request;
    if (setup.maxPlayers < 2 || setup.maxPlayers > KMaxPlayers) setup.maxPlayers = KMaxPlayers;
    error = "";
    SetSeparateDelay(request.separateDelay);
    SetInputDelay(request.inputDelay);
    KAtomicSet(&waitingSlot, request.host ? 0 : -1);
    KAtomicSet(&waiting, request.host ? 1 : 0);
    for (int p = 0; p < 4; ++p) KAtomicSet(&ping[p], p == 0 && request.host ? 0 : -1);
    unsigned id;
    worker = reinterpret_cast<HANDLE>(_beginthreadex(NULL, 0, SetupThread, this, 0, &id));
    return worker != NULL;
}

void KNetwork::SetInputDelay(int delay) {
    KAtomicSet(&inputDelay, delay >= 0 && delay <= KMaxDelay ? delay : -1);
}

void KNetwork::StartHost() {
    if (waiting >= 2) KAtomicSet(&startRequested, 1);
}

int KNetwork::Poll() {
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
    return setup.host ? RunHost() : RunClient();
}

bool KNetwork::UpdateWaitingPeer(int slot, bool separate, bool starting, int& delay) {
    KBytes status;
    status.push_back(separate ? 1 : 0);
    status.push_back(starting ? 1 : 0);
    status.push_back(static_cast<BYTE>(slot));
    for (int i = 0; i < 4; ++i) Put32(status, static_cast<DWORD>(ping[i]));
    KBytes choice;
    SOCKET peer = peers[slot - 1];
    if (!SendPacket(peer, Waiting, status, 1800, &cancel) ||
        !ReceivePacket(peer, Waiting, choice, 1, 1800, &cancel) || choice.size() != 1) return false;
    if (choice[0] > KMaxDelay && choice[0] != 255) return false;
    delay = choice[0] == 255 ? -1 : choice[0];
    return true;
}

bool KNetwork::RunHost() {
    Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (listener.value == INVALID_SOCKET || !Configure(listener.value)) return false;
    sockaddr_in local;
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_port = htons(setup.port);
    int exclusive = 1;
    setsockopt(listener.value, SOL_SOCKET, ~SO_REUSEADDR, reinterpret_cast<char*>(&exclusive), sizeof(exclusive));
    if (bind(listener.value, reinterpret_cast<sockaddr*>(&local), sizeof(local)) || listen(listener.value, 3)) {
        error = "Could not listen on the game port.";
        return false;
    }

    Socket directory;
    if (!setup.directory.empty()) {
        directory.Reset(Dial(setup.directory, 7846, 1500, &cancel));
        std::string reply = Register(directory.value, listener.value, setup, &cancel);
        if (reply != "OK") {
            if (reply == "ERR_PORT") error = "The directory could not verify your TCP game port. Check port forwarding or clear List my game.";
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
            char probe;
            int status = recv(peers[i], &probe, 1, MSG_PEEK);
            if (status == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) continue;
            closesocket(peers[i]);
            --player;
            for (int j = i; j < player - 1; ++j) {
                peers[j] = peers[j + 1];
                needsRom[j] = needsRom[j + 1];
                allowsState[j] = allowsState[j + 1];
                names[j + 1] = names[j + 2];
                KAtomicSet(&ping[j + 1], ping[j + 2]);
            }
            peers[player - 1] = INVALID_SOCKET;
            KAtomicSet(&ping[player], -1);
            KAtomicSet(&waiting, player);
            KAtomicSet(&startRequested, 0);
            --i;
        }
        if (directory.value != INVALID_SOCKET &&
            (GetTickCount() - heartbeat >= 5000 || publishedPlayers != player)) {
            char command[24] = "PING\n";
            if (publishedPlayers != player) sprintf(command, "COUNT\t%d\n", player);
            if (DirectoryRequest(directory.value, command) != "OK") {
                error = "The waiting-game directory connection was lost.";
                return false;
            }
            heartbeat = GetTickCount();
            publishedPlayers = player;
        }
        if (player >= 2 && startRequested) break;
        if (player > 1 && GetTickCount() - lastPing >= 3000) {
            for (int p = 1; p < player; ++p) {
                int millis = MeasurePing(peers[p - 1], &cancel, 1);
                if (millis >= 0) KAtomicSet(&ping[p], millis);
                else shutdown(peers[p - 1], SD_BOTH);
            }
            lastPing = GetTickCount();
        }
        if (player > 1 && GetTickCount() - lastStatus >= 300) {
            for (int p = 1; p < player; ++p) {
                int choice;
                if (!UpdateWaitingPeer(p, player > 2 && SeparateDelay(), false, choice))
                    shutdown(peers[p - 1], SD_BOTH);
            }
            lastStatus = GetTickCount();
        }
        if (!Wait(listener.value, false, GetTickCount(), 150, &cancel) || startRequested) continue;
        Socket peer(accept(listener.value, NULL, NULL));
        if (peer.value == INVALID_SOCKET || !Configure(peer.value)) continue;
        KBytes hello;
        if (!ReceivePacket(peer.value, Hello, hello, 70, 1500, &cancel) || hello.size() < 38) continue;
        if (memcmp(&hello[0], version, 4)) {
            SendPacket(peer.value, Welcome, KBytes(1, 3), 1500, &cancel);
            continue;
        }
        if (player >= setup.maxPlayers) {
            SendPacket(peer.value, Welcome, KBytes(1, 4), 1500, &cancel);
            continue;
        }
        if (!setup.state.empty() && !(hello[4] & AllowState)) {
            SendPacket(peer.value, Welcome, KBytes(1, 2), 1500, &cancel);
            continue;
        }
        bool transfer = memcmp(&hello[5], setup.identity, 32) != 0;
        if (transfer && (hello[4] & CanFindRom)) {
            KBytes offer(setup.identity, setup.identity + sizeof(setup.identity)), choice;
            if (!SendPacket(peer.value, RomOffer, offer, setupTimeout, &cancel) ||
                !ReceivePacket(peer.value, RomChoice, choice, 1, setupTimeout, &cancel) ||
                choice.size() != 1 || choice[0] > 1) continue;
            transfer = choice[0] == 0;
        }
        if (transfer && (!setup.romTransfer || !(hello[4] & AllowRom))) {
            SendPacket(peer.value, Welcome, KBytes(1, 1), 1500, &cancel);
            continue;
        }
        int millis = MeasurePing(peer.value, &cancel, 3);
        if (millis < 0 || startRequested) continue;
        needsRom[player - 1] = transfer;
        allowsState[player - 1] = (hello[4] & AllowState) != 0;
        names[player] = Clean(std::string(reinterpret_cast<char*>(&hello[37]), hello.size() - 37), 32);
        peers[player - 1] = peer.Take();
        KAtomicSet(&ping[player], millis);
        KAtomicSet(&waiting, ++player);
        lastStatus = GetTickCount() - 300;
    }
    directory.Reset();
    listener.Reset();
    if (cancel) return false;
    setup.players = player;

    for (int p = 0; p < setup.players - 1; ++p) setup.stateTransfer = setup.stateTransfer && allowsState[p];
    int maxPing = 0;
    for (int slot = 0; slot < setup.players; ++slot) {
        if (ping[slot] > maxPing) maxPing = ping[slot];
    }
    bool separate = player > 2 && SeparateDelay();
    int hostDelay = static_cast<int>(inputDelay);
    for (int pindex = 0; pindex < setup.players; ++pindex) {
        int manual = hostDelay;
        if (pindex > 0) {
            int guestDelay;
            if (!UpdateWaitingPeer(pindex, separate, true, guestDelay)) return false;
            if (separate) manual = guestDelay;
        }
        setup.delay[pindex] = manual >= 0 ? static_cast<BYTE>(manual) :
            AutomaticDelay(separate ? static_cast<int>(ping[pindex]) : maxPing, setup.settings[3] != 0);
    }

    for (int i = 0; i < setup.players - 1; ++i) {
        KBytes welcome;
        welcome.push_back(0);
        welcome.push_back(static_cast<BYTE>(i + 1));
        welcome.push_back(static_cast<BYTE>(setup.players));
        welcome.push_back(setup.stateTransfer ? 1 : 0);
        Append(welcome, setup.identity, sizeof(setup.identity));
        Append(welcome, setup.settings, sizeof(setup.settings));
        Append(welcome, setup.delay, sizeof(setup.delay));
        for (int j = 0; j < setup.players; ++j) {
            welcome.push_back(static_cast<BYTE>(names[j].size()));
            Append(welcome, names[j].data(), names[j].size());
        }
        KBytes noRom;
        if (!SendPacket(peers[i], Welcome, welcome, setupTimeout, &cancel) ||
            !SendPacket(peers[i], RomImage, needsRom[i] ? setup.rom : noRom, fileTimeout, &cancel) ||
            !SendPacket(peers[i], Save, setup.save, setupTimeout, &cancel) ||
            !SendPacket(peers[i], State, setup.state, fileTimeout, &cancel)) return false;
    }
    return true;
}

bool KNetwork::RunClient() {
    std::vector<KRomEntry> library;
    KScanRoms(library, &cancel);
    if (cancel) return false;
    Socket host(Dial(setup.address, setup.port, setupTimeout, &cancel));
    if (host.value == INVALID_SOCKET) { error = "Could not connect to the game host."; return false; }
    KBytes hello;
    Append(hello, version, 4);
    hello.push_back((setup.romTransfer ? AllowRom : 0) | (setup.stateTransfer ? AllowState : 0) | CanFindRom);
    Append(hello, setup.identity, sizeof(setup.identity));
    std::string nick = Clean(setup.nick, 32);
    if (nick.empty()) nick = "Player";
    Append(hello, nick.data(), nick.size());
    KBytes welcome;
    if (!SendPacket(host.value, Hello, hello, setupTimeout, &cancel)) return false;
    BYTE kind;
    KBytes offeredIdentity;
    do {
        if (!ReceivePacket(host.value, 0, welcome, 180, 30 * 60 * 1000, &cancel, &kind)) return false;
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
    } while (kind == Probe || kind == Waiting || kind == RomOffer);
    if (kind != Welcome || welcome.empty()) return false;
    if (welcome[0]) {
        if (welcome[0] == 1) error = "No matching ROM. Open it or allow ROM transfer on both sides.";
        else if (welcome[0] == 2) error = "The host requires state transfer. Enable it to join.";
        else if (welcome[0] == 4) error = "The host's waiting game is full.";
        else error = "Use the same VirtuaNES-K version as the host.";
        return false;
    }
    if (welcome.size() < 45 || welcome[2] < 2 || welcome[2] > 4 || !welcome[1] || welcome[1] >= welcome[2]) return false;
    if (!offeredIdentity.empty() && memcmp(&welcome[4], &offeredIdentity[0], sizeof(setup.identity))) return false;
    self = welcome[1];
    setup.players = welcome[2];
    setup.stateTransfer = setup.stateTransfer && welcome[3] != 0;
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
    setup.rom.clear();
    if (position != welcome.size() ||
        !ReceivePacket(host.value, RomImage, setup.rom, setup.romTransfer && setup.localRom.empty() ? romLimit : 0, fileTimeout, &cancel) ||
        !ReceivePacket(host.value, Save, setup.save, saveLimit, fileTimeout, &cancel) ||
        !ReceivePacket(host.value, State, setup.state, setup.stateTransfer ? stateLimit : 0, fileTimeout, &cancel)) return false;
    peers[0] = host.Take();
    return true;
}

bool KNetwork::Exchange(BYTE input, KFrame& frame, const KBytes& state) {
    if (cancel) return false;
    if (IsKaillera()) return ExchangeKaillera(input, frame, state);
    std::string message;
    EnterCriticalSection(&chatLock);
    if (!outgoing.empty()) { message.swap(outgoing.front()); outgoing.erase(outgoing.begin()); }
    LeaveCriticalSection(&chatLock);
    KBytes packet;
    if (!Host()) {
        Put32(packet, sequence + setup.delay[self]);
        packet.push_back(input);
        Append(packet, message.data(), message.size());
        if (!SendPacket(peers[0], Input, packet, frameTimeout, &cancel) ||
            !ReceivePacket(peers[0], Frame, packet, stateLimit + 900, fileTimeout, &cancel) ||
            packet.size() < 12 || Get32(&packet[0]) != sequence++) return false;
        frame.pads = Get32(&packet[4]);
        DWORD length = Get32(&packet[8]);
        if (length > stateLimit || length > packet.size() - 12 || (length && !setup.stateTransfer)) return false;
        frame.state.assign(packet.begin() + 12, packet.begin() + 12 + length);
        for (size_t pos = 12 + length; pos < packet.size();) {
            size_t chars = packet[pos++];
            if (chars > packet.size() - pos || frame.chat.size() == 4) return false;
            frame.chat.push_back(Clean(std::string(reinterpret_cast<const char*>(&packet[0] + pos), chars), 200));
            pos += chars;
        }
        return true;
    }

    localInputs[(sequence + setup.delay[0]) % (KMaxDelay + 1)] = input;
    frame.pads = sequence >= setup.delay[0] ? localInputs[sequence % (KMaxDelay + 1)] : 0;
    if (!message.empty()) frame.chat.push_back(names[0] + ": " + message);
    for (int i = 1; i < setup.players; ++i) {
        if (sequence < setup.delay[i]) continue;
        if (!ReceivePacket(peers[i - 1], Input, packet, 5 + chatLimit, frameTimeout, &cancel) ||
            packet.size() < 5 || Get32(&packet[0]) != sequence) return false;
        frame.pads |= static_cast<DWORD>(packet[4]) << (i * 8);
        message = Clean(std::string(reinterpret_cast<const char*>(&packet[0] + 5), packet.size() - 5), chatLimit);
        if (!message.empty()) frame.chat.push_back(names[i] + ": " + message);
    }
    frame.state = state;
    packet.clear();
    Put32(packet, sequence++);
    Put32(packet, frame.pads);
    Put32(packet, static_cast<DWORD>(state.size()));
    if (!state.empty()) Append(packet, &state[0], state.size());
    for (size_t chat = 0; chat < frame.chat.size(); ++chat) {
        packet.push_back(static_cast<BYTE>(frame.chat[chat].size()));
        Append(packet, frame.chat[chat].data(), frame.chat[chat].size());
    }
    for (int p = 0; p < setup.players - 1; ++p) {
        if (!SendPacket(peers[p], Frame, packet, state.empty() ? frameTimeout : fileTimeout, &cancel)) return false;
    }
    return true;
}

void KNetwork::Chat(const char* text) {
    if (!Connected()) return;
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

bool KListGames(const char* directory, std::vector<std::string>& addresses,
                std::vector<std::string>& labels) {
    Socket socket(Dial(directory, 7846, 1500, NULL));
    std::string line = DirectoryRequest(socket.value, "LIST3\n");
    const bool roster = line != "ERR";
    if (!roster) {
        socket.Reset(Dial(directory, 7846, 1500, NULL));
        line = DirectoryRequest(socket.value, "LIST2\n");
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
        if (fields.size() != capacity + 3 || fields[0] != "GAME" || fields[1].empty()) return false;
        const std::string& maxPlayers = fields[capacity];
        const std::string currentPlayers = roster ? fields[2] : "?";
        if (maxPlayers.size() != 1 || maxPlayers[0] < '2' || maxPlayers[0] > '4' ||
            (currentPlayers != "?" && (currentPlayers.size() != 1 || currentPlayers[0] < '1' || currentPlayers[0] > maxPlayers[0]))) return false;
        const std::string& encodedTitle = fields[capacity + 1];
        const std::string& encodedHost = fields[capacity + 2];
        std::string title, host;
        if (!Unhex(encodedTitle, 0, encodedTitle.size(), title) || !Unhex(encodedHost, 0, encodedHost.size(), host)) return false;
        addresses.push_back(fields[1]);
        host = Clean(ConvertText(host, CP_UTF8, CP_ACP), 32);
        labels.push_back(currentPlayers + "/" + maxPlayers + " players  " + (host.empty() ? "" : host + " - ") +
                         Clean(ConvertText(title, CP_UTF8, CP_ACP), 160) + "  " + fields[1]);
    } while (ReadLine(socket.value, line, started));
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
    if (previous == 2 && api.end) api.end();
    for (int i = 0; i < 3; ++i) {
        if (peers[i] != INVALID_SOCKET) closesocket(peers[i]);
        peers[i] = INVALID_SOCKET;
    }
    sequence = 0;
    memset(localInputs, 0, sizeof(localInputs));
    EnterCriticalSection(&chatLock);
    outgoing.clear();
    incoming.clear();
    windowChat.clear();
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
    if (!Host() && !setup.state.empty() && !KValidState(nes, setup.state)) return false;
    nes->SetNetSharedSave(!Host());
    nes->SetNetDeterministic(TRUE, setup.players);
    if (!KApplySave(nes, setup.save)) {
        nes->SetNetSharedSave(FALSE);
        nes->SetNetDeterministic(FALSE);
        return false;
    }
    nes->Command(NES::NESCMD_HWRESET);
    nes->SetRenderMethod(static_cast<NES::RENDERMETHOD>(setup.settings[0]));
    nes->SetIrqType(setup.settings[1]);
    nes->SetFrameIRQmode(setup.settings[2]);
    nes->SetVideoMode(setup.settings[3]);
    if (!KApplySave(nes, setup.save) || (!setup.state.empty() && !KApplyState(nes, setup.state))) {
        nes->SetNetDeterministic(FALSE);
        return false;
    }
    setup.rom.clear();
    setup.save.clear();
    setup.state.clear();
    KAtomicSet(&active, kailleraNes ? 2 : 1);
    return true;
}

bool KNetwork::Kaillera(HWND parent, const char* currentRom) {
    Close();
    const std::string path = CPathlib::MakePath(CApp::GetModulePath(), "kailleraclient.dll");
    api.library = LoadLibrary(path.c_str());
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
    KNet.setup.stateTransfer = Config.netplay.bKailleraState;
    KAtomicSet(&KNet.dropped, 0);
    if (players == 1) {
        KCaptureSave(KNet.kailleraNes, KNet.setup.save);
    }
    KBytes startup;
    if (players > 1 && KNet.Host()) {
        Append(startup, KNet.setup.identity, 32);
        Append(startup, KNet.setup.settings, 5);
        startup.push_back(KNet.setup.stateTransfer ? 1 : 0);
        KCaptureSave(KNet.kailleraNes, KNet.setup.save);
        Append(startup, KNet.setup.save.empty() ? NULL : &KNet.setup.save[0], KNet.setup.save.size());
    }
    bool completed = players > 1 && KNet.KailleraTransfer(startup, 1, saveLimit + 38);
    bool compatible = completed && startup.size() >= 38 && !memcmp(&startup[0], KNet.setup.identity, 32);
    bool agreed = false;
    bool allowState = Config.netplay.bKailleraState != FALSE;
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
        MessageBox(KNet.kailleraParent, "Could not synchronize the Kaillera game. Match the ROM and VirtuaNES-K version.",
                   "VirtuaNES-K", MB_OK | MB_ICONERROR);
        return 1;
    }
    while (KNet.Connected()) {
        MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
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
    const size_t chunk = kailleraBytes - 6;
    KBytes packed;
    if (Host()) {
        if (data.empty() || data.size() > limit) return false;
        unsigned long compressed = static_cast<unsigned long>(data.size() + data.size() / 100 + 16);
        packed.resize(compressed + 4);
        if (compress(&packed[4], &compressed, &data[0], static_cast<unsigned long>(data.size())) != Z_OK) return false;
        packed.resize(compressed + 4);
        for (int i = 0; i < 4; ++i) packed[i] = static_cast<BYTE>(data.size() >> (i * 8));
    }
    KBytes received;
    const DWORD started = GetTickCount();
    for (DWORD sent = 0; !dropped && !cancel && GetTickCount() - started < 90000; ++sent) {
        BYTE frame[kailleraBytes * 8];
        memset(frame, 0, sizeof(frame));
        if (Host()) {
            size_t offset = sent * chunk;
            size_t length = offset < packed.size() ? packed.size() - offset : 0;
            if (length > chunk) length = chunk;
            frame[0] = static_cast<BYTE>(0xe0 + kind);
            frame[1] = static_cast<BYTE>(length);
            DWORD index = length ? sent : static_cast<DWORD>((packed.size() + chunk - 1) / chunk);
            for (int i = 0; i < 4; ++i) frame[i + 2] = static_cast<BYTE>(index >> (i * 8));
            if (length) memcpy(frame + 6, &packed[offset], length);
        }
        int bytes = api.play(frame, kailleraBytes);
        if (bytes < 0) return false;
        if (!bytes || frame[0] != 0xe0 + kind) continue;
        if (bytes != setup.players * kailleraBytes || frame[1] > chunk ||
            Get32(frame + 2) != (received.size() + chunk - 1) / chunk) return false;
        if (frame[1]) {
            Append(received, frame + 6, frame[1]);
            if (received.size() > limit + limit / 100 + 20) return false;
        } else {
            if (received.size() <= 4) return false;
            unsigned long size = Get32(&received[0]);
            if (!size || size > limit) return false;
            data.resize(size);
            return uncompress(&data[0], &size, &received[4], static_cast<unsigned long>(received.size() - 4)) == Z_OK &&
                   size == data.size();
        }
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
        announce = false;
        int count = api.play(block, kailleraBytes);
        if (count < 0) return false;
        if (!count || block[0] != 0x91) continue;
        if (count != setup.players * kailleraBytes) return false;
        for (int i = 0; i < setup.players; ++i) {
            if (block[i * kailleraBytes] != 0x91) return false;
            frame.pads |= static_cast<DWORD>(block[i * kailleraBytes + 1]) << (8 * i);
        }
        if (block[2]) {
            if (!setup.stateTransfer || !KailleraTransfer(setup.state, 2, stateLimit)) return false;
            frame.state.swap(setup.state);
        }
        return true;
    }
    return false;
}
