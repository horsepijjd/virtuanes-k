#include "KUdp.h"

#include <process.h>
#include <string.h>
#include "KEntropy.h"
#ifdef VNK_W32S
#include "w32sthread.h"
#endif

namespace {
const char magic[] = "VNU1";
enum { Open = 1, Opened, Data, Ack, Close, KeepAlive };
enum { Header = 17, Payload = 1150, Window = 48, MaxPeers = 24 };
const DWORD idleTimeout = 30000;

void CloseSocket(SOCKET value) { if (value != INVALID_SOCKET) closesocket(value); }

bool ConfigureLocal(SOCKET value) {
    unsigned long nonblocking = 1;
    int enabled = 1;
    return ioctlsocket(value, FIONBIO, &nonblocking) == 0 &&
           setsockopt(value, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<char*>(&enabled), sizeof(enabled)) == 0;
}

SOCKET OpenLoopback(sockaddr_in& address) {
    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET) return INVALID_SOCKET;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int length = sizeof(address);
    if (bind(listener, reinterpret_cast<const sockaddr*>(&address), length) || listen(listener, MaxPeers) ||
        getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length)) {
        closesocket(listener);
        return INVALID_SOCKET;
    }
    return listener;
}

SOCKET DialLoopback(const sockaddr_in& address) {
    SOCKET local = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (local != INVALID_SOCKET && (connect(local, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) ||
                                    !ConfigureLocal(local))) {
        closesocket(local);
        local = INVALID_SOCKET;
    }
    return local;
}

bool SessionId(BYTE (&id)[8]) {
#ifdef VNK_W32S
    DWORD started = GetTickCount();
    W32S_TRACE(("udp: session id..."));
    bool ok = WinNetWeakSeed(id, sizeof(id)) == 0;   // a session id, not key material
    W32S_TRACE(("udp: session id %d after %lu ms", ok ? 1 : 0, GetTickCount() - started));
    return ok;
#else
    return WinNetRandomSeed(id, sizeof(id)) == 0;
#endif
}

struct Segment {
    Segment() : sent(0), first(0), attempts(0) {}
    std::vector<char> bytes;
    DWORD sent, first;
    unsigned attempts;
};
}

struct KUdpBridge::Peer {
    Peer(const sockaddr_in& endpoint, SOCKET socket, bool opened) : address(endpoint), stream(socket),
        lastSeen(GetTickCount()), lastSent(lastSeen - 1000), sendNext(0), receiveNext(0), offset(0),
        roundTrip(100), open(opened), eof(false), remoteClosed(false) { memset(id, 0, sizeof(id)); }
    ~Peer() { CloseSocket(stream); }
    sockaddr_in address;
    SOCKET stream;
    BYTE id[8];
    DWORD lastSeen, lastSent, sendNext, receiveNext;
    size_t offset;
    DWORD roundTrip;
    bool open, eof, remoteClosed;
    std::map<DWORD, Segment> outgoing;
    std::map<DWORD, std::vector<char> > incoming;
};

KUdpBridge::KUdpBridge() : network(INVALID_SOCKET), worker(NULL), stopping(0), connected(0), hosting(false) {
    InitializeCriticalSection(&proofLock);
}

KUdpBridge::~KUdpBridge() {
    KAtomicSet(&stopping, 1);
    if (worker) {
        WaitForSingleObject(worker, INFINITE);
        CloseHandle(worker);
    }
    for (size_t i = 0; i < peers.size(); ++i) delete peers[i];
    CloseSocket(network);
    DeleteCriticalSection(&proofLock);
}

bool KUdpBridge::Start() {
    unsigned long nonblocking = 1;
    if (network == INVALID_SOCKET || ioctlsocket(network, FIONBIO, &nonblocking)) return false;
    int bufferSize = 256 * 1024;
    setsockopt(network, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&bufferSize), sizeof(bufferSize));
    unsigned id;
    worker = reinterpret_cast<HANDLE>(_beginthreadex(NULL, 0, Thread, this, 0, &id));
    return worker != NULL;
}

SOCKET KUdpBridge::Listen(unsigned short port) {
    hosting = true;
    network = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (network == INVALID_SOCKET) return INVALID_SOCKET;
    int exclusive = 1;
    setsockopt(network, SOL_SOCKET, ~SO_REUSEADDR, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
    sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (bind(network, reinterpret_cast<const sockaddr*>(&address), sizeof(address))) return INVALID_SOCKET;
    SOCKET listener = OpenLoopback(loopback);
    if (listener == INVALID_SOCKET || !ConfigureLocal(listener) || !Start()) {
        CloseSocket(listener);
        return INVALID_SOCKET;
    }
    return listener;
}

SOCKET KUdpBridge::Connect(const sockaddr_in& endpoint, const volatile LONG* cancel) {
    network = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (network == INVALID_SOCKET) return INVALID_SOCKET;
    sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    if (bind(network, reinterpret_cast<const sockaddr*>(&address), sizeof(address))) return INVALID_SOCKET;
    SOCKET listener = OpenLoopback(loopback);
    W32S_TRACE(("udp connect: loopback listener %d port %u (%d)", (int)(listener != INVALID_SOCKET), (unsigned)ntohs(loopback.sin_port), WSAGetLastError()));
    if (listener == INVALID_SOCKET) return INVALID_SOCKET;
    SOCKET relay = DialLoopback(loopback);
    W32S_TRACE(("udp connect: relay %d (%d)", (int)(relay != INVALID_SOCKET), WSAGetLastError()));
    SOCKET local = relay == INVALID_SOCKET ? INVALID_SOCKET : accept(listener, NULL, NULL);
    W32S_TRACE(("udp connect: accepted %d (%d)", (int)(local != INVALID_SOCKET), WSAGetLastError()));
    closesocket(listener);
    if (local == INVALID_SOCKET || !ConfigureLocal(local)) {
        CloseSocket(relay);
        CloseSocket(local);
        return INVALID_SOCKET;
    }
    Peer* peer = new Peer(endpoint, relay, false);
    peers.push_back(peer);
    if (SessionId(peer->id) && Start()) {
        const DWORD started = GetTickCount();
        while (!*cancel && !connected && GetTickCount() - started < 8000) Sleep(5);
        W32S_TRACE(("udp connect: connected %d after %lu ms", connected ? 1 : 0, GetTickCount() - started));
        if (connected && !*cancel) return local;
    }
    CloseSocket(local);
    return INVALID_SOCKET;
}

void KUdpBridge::SetProof(const std::string& request, const std::string& value) {
    EnterCriticalSection(&proofLock);
    probeRequest = request;
    proof = value;
    LeaveCriticalSection(&proofLock);
}

unsigned __stdcall KUdpBridge::Thread(void* context) {
    try { static_cast<KUdpBridge*>(context)->Run(); } catch (...) {}
    return 0;
}

void KUdpBridge::Send(const Peer& peer, BYTE type, DWORD sequence, const char* bytes, int size) {
    char packet[Header + Payload];
    memcpy(packet, magic, 4);
    packet[4] = static_cast<char>(type);
    memcpy(packet + 5, peer.id, sizeof(peer.id));
    sequence = htonl(sequence);
    memcpy(packet + 13, &sequence, 4);
    if (size) memcpy(packet + Header, bytes, size);
    int sentBytes = sendto(network, packet, Header + size, 0, reinterpret_cast<const sockaddr*>(&peer.address), sizeof(peer.address));
#ifdef VNK_W32S
    static DWORD sendTrace;
    if (sentBytes == SOCKET_ERROR || GetTickCount() - sendTrace > 1000) {
        sendTrace = GetTickCount();
        W32S_TRACE(("udp send: type %d, %d bytes to %08lX:%u: %d (%d)", (int)type, Header + size, (unsigned long)ntohl(peer.address.sin_addr.s_addr), (unsigned)ntohs(peer.address.sin_port), sentBytes, WSAGetLastError()));
    }
#endif
}

void KUdpBridge::Receive(const char* packet, int size, const sockaddr_in& address, DWORD now) {
    if (hosting && size == 41 && !memcmp(packet, "VNPROBE\t", 8)) {
        EnterCriticalSection(&proofLock);
        if (!proof.empty() && probeRequest.size() == 41 && !memcmp(packet, probeRequest.data(), 41))
            sendto(network, proof.data(), static_cast<int>(proof.size()), 0,
                                   reinterpret_cast<const sockaddr*>(&address), sizeof(address));
        LeaveCriticalSection(&proofLock);
        return;
    }
    if (size < Header || size > Header + Payload || memcmp(packet, magic, 4)) return;
    const BYTE type = static_cast<BYTE>(packet[4]);
    if (type < Open || type > KeepAlive || (type == Data ? size == Header : size != Header)) return;
    Peer* peer = NULL;
    for (size_t i = 0; i < peers.size(); ++i) {
        Peer& candidate = *peers[i];
        if (candidate.address.sin_addr.s_addr == address.sin_addr.s_addr && candidate.address.sin_port == address.sin_port &&
            !memcmp(candidate.id, packet + 5, sizeof(candidate.id))) { peer = &candidate; break; }
    }
    if (!peer && hosting && type == Open && peers.size() < MaxPeers) {
        SOCKET relay = DialLoopback(loopback);
        if (relay == INVALID_SOCKET) return;
        peer = new Peer(address, relay, true);
        memcpy(peer->id, packet + 5, sizeof(peer->id));
        peers.push_back(peer);
    }
    if (!peer) return;
    peer->lastSeen = now;
    if (type == Open && hosting) Send(*peer, Opened, 0);
    else if (type == Opened && !hosting) {
        peer->open = true;
        KAtomicSet(&connected, 1);
    } else if (type == Close) peer->remoteClosed = true;
    else if (peer->open && (type == Ack || type == Data)) {
        DWORD sequence;
        memcpy(&sequence, packet + 13, 4);
        sequence = ntohl(sequence);
        if (type == Ack) {
            std::map<DWORD, Segment>::iterator sent = peer->outgoing.find(sequence);
            if (sent != peer->outgoing.end()) {
                if (sent->second.attempts == 1) peer->roundTrip = (7 * peer->roundTrip + (now - sent->second.first)) / 8;
                peer->outgoing.erase(sent);
            }
        } else if (static_cast<LONG>(sequence - peer->receiveNext) < Window) {
            if (static_cast<LONG>(sequence - peer->receiveNext) >= 0 && peer->incoming.find(sequence) == peer->incoming.end())
                peer->incoming[sequence].assign(packet + Header, packet + size);
            Send(*peer, Ack, sequence);
        }
    }
}

bool KUdpBridge::Pump(Peer& peer, DWORD now) {
    if (now - peer.lastSeen >= idleTimeout) return false;
    if (!peer.open) {
        if (now - peer.lastSent >= 150) { Send(peer, Open, 0); peer.lastSent = now; }
        return true;
    }
    for (;;) {
        std::map<DWORD, std::vector<char> >::iterator received = peer.incoming.find(peer.receiveNext);
        if (received == peer.incoming.end()) break;
        const std::vector<char>& bytes = received->second;
        const int sent = send(peer.stream, &bytes[peer.offset], static_cast<int>(bytes.size() - peer.offset), 0);
        if (sent <= 0) {
            if (sent == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) break;
            return false;
        }
        peer.offset += sent;
        if (peer.offset != bytes.size()) break;
        peer.incoming.erase(received);
        peer.offset = 0;
        ++peer.receiveNext;
    }
    if (peer.remoteClosed && peer.incoming.empty()) return false;
    while (!peer.eof && (peer.outgoing.empty() || peer.sendNext - peer.outgoing.begin()->first < Window)) {
        char bytes[Payload];
        int count = recv(peer.stream, bytes, sizeof(bytes), 0);
        if (count <= 0) {
            if (count == 0 || WSAGetLastError() != WSAEWOULDBLOCK) peer.eof = true;
            break;
        }
        Segment& segment = peer.outgoing[peer.sendNext++];
        segment.first = now;
        segment.bytes.assign(bytes, bytes + count);
    }
    if (peer.eof && peer.outgoing.empty()) {
        for (int close = 0; close < 3; ++close) Send(peer, Close, 0);
        return false;
    }
    for (std::map<DWORD, Segment>::iterator it = peer.outgoing.begin(); it != peer.outgoing.end(); ++it) {
        Segment& segment = it->second;
        if (now - segment.first >= 8000) return false;
        const DWORD base = peer.roundTrip < 20 ? 40 : peer.roundTrip * 2;
        const DWORD delay = base << (segment.attempts > 3 ? 3 : segment.attempts ? segment.attempts - 1 : 0);
        if (!segment.attempts || now - segment.sent >= (delay < 500 ? delay : 500)) {
            Send(peer, Data, it->first, &segment.bytes[0], static_cast<int>(segment.bytes.size()));
            segment.sent = peer.lastSent = now;
            ++segment.attempts;
        }
    }
    if (now - peer.lastSent >= 1000) { Send(peer, KeepAlive, 0); peer.lastSent = now; }
    return true;
}

void KUdpBridge::Run() {
    while (!stopping && (hosting || !peers.empty())) {
        fd_set reads;
        FD_ZERO(&reads);
        FD_SET(network, &reads);
        for (size_t peerIndex = 0; peerIndex < peers.size(); ++peerIndex) {
            const Peer& peer = *peers[peerIndex];
            if (peer.open && !peer.eof && (peer.outgoing.empty() || peer.sendNext - peer.outgoing.begin()->first < Window))
                FD_SET(peer.stream, &reads);
        }
        timeval interval = {0, 4000};
        int selected = select(0, &reads, NULL, NULL, &interval);
        const DWORD now = GetTickCount();
#ifdef VNK_W32S
        static DWORD loopTrace, loops;
        ++loops;
        if (now - loopTrace > 1000) { loopTrace = now; W32S_TRACE(("udp run: %lu loops, select %d (%d), %u peers, connected %d", loops, selected, WSAGetLastError(), (unsigned)peers.size(), connected ? 1 : 0)); }
#endif
        for (int read = 0; read < 128; ++read) {
            sockaddr_in address;
            int length = sizeof(address);
            char packet[Header + Payload + 1];
            int count = recvfrom(network, packet, sizeof(packet), 0, reinterpret_cast<sockaddr*>(&address), &length);
            if (count == SOCKET_ERROR) break;
            Receive(packet, count, address, now);
        }
        for (size_t i = 0; i < peers.size();) {
            if (Pump(*peers[i], now)) ++i;
            else { delete peers[i]; peers.erase(peers.begin() + i); }
        }
    }
    for (size_t i = 0; i < peers.size(); ++i) Send(*peers[i], Close, 0);
}
