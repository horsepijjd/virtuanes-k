// n02 peer-to-peer games over the wire protocol of the n02 v0.18 kailleraclient.dll ("n02.p2p").
// Ported from FCEUXK kaillera/n02/core/p2p_core.cpp (GPL-2.0-or-later, (C) 2026 FCEUXK contributors),
// reworked from threads/chrono/lambdas to a single-threaded C++98 polling model.
//
// Wire format
// -----------
// Datagram: [count u8][serial u32 LE][ack u32 LE][count instructions, oldest first].
//   serial: serial of the last (newest) instruction in the datagram; instructions are numbered
//   0, 1, 2... per direction. ack: last serial received in order from the peer (0xFFFFFFFF:
//   none). count 0xFF: acknowledgement / keep-alive only (serial = sender's newest, no body).
//   Every datagram carries the sender's unacknowledged instructions, so a lost datagram is
//   repaired by the next one; idle peers repeat them every 500 ms and send a keep-alive every 5 s.
// Instruction: [length u8][type | flags << 4][length - 1 bytes].
//   0 LOGN  flags 1 request (guest), 2 reply (host) / confirmation (guest):
//           0x0A, application name, game (empty), nick, "n02", "0.18" (NUL-terminated strings)
//   1 EXIT  the peer leaves
//   2 PING  flags 0 ping, 1 echo (5 rounds when a game loads)
//   3 CHAT  NUL-terminated text
//   4 GAME  flags 2 the host's game name (NUL-terminated); 0 the host is choosing a game, which
//           the guest answers with flags 4
//   6 DATA  one value of kailleraModifyPlayValues (each side's n-th DATA is its frame n)
//   7 READY flags 1 ready, 0 not ready
//   8 LOAD  both players are ready: each side sends it and starts the game
//   9 START after the pings: [frame delay u8][smoothing u8][0]; both sides play with the larger delay
//   10 DROP flags 1: the game ends
// Host: player 1, guest: player 2; a returned tick is player 1's value then player 2's.
#include "kpeer.h"

namespace kc {

enum { T_LOGN = 0, T_EXIT = 1, T_PING = 2, T_CHAT = 3, T_GAME = 4, T_DATA = 6, T_READY = 7, T_LOAD = 8,
       T_START = 9, T_DROP = 10 };
static const unsigned long kNone = 0xFFFFFFFFUL;
static const size_t kMaxDatagram = 1200, kMaxPerDatagram = 32;
static const int kResendMs = 500, kKeepAliveMs = 5000, kPeerTimeoutMs = 30000;
static const int kLoadWaitMs = 60000, kPingWaitMs = 15000, kDataTimeoutMs = 30000, kPingRounds = 5;

static void Put32(std::string& s, unsigned long v) { for (int i = 0; i < 4; i++) s += (char)((v >> (8 * i)) & 0xFF); }
static unsigned long Get32(const unsigned char* p) { return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24); }

// NUL-terminated strings, concatenated.
static std::string Strs(const std::string* l, int n)
{
    std::string s;
    for (int i = 0; i < n; i++) { s += l[i]; s += (char)0; }
    return s;
}

static std::vector<std::string> Split(const std::string& s, size_t from)
{
    std::vector<std::string> out;
    while (from < s.size()) {
        size_t end = s.find('\0', from);
        if (end == std::string::npos) end = s.size();
        out.push_back(s.substr(from, end - from));
        from = end + 1;
    }
    return out;
}

KPeer::KPeer()
    : host(false), connected(false), userReady(false), peerReady(false), started(false), status(0), port(0), ping(-1), delay(0),
      peerKnown(false), joined(false), peerLoaded(false), loadSent(false), ackDue(false), active(false),
      nextSerial(0), lastIn(kNone), lastSend(0), lastRecv(0), peerStart(-1), frame(0), dataLen(0)
{
    memset(&peer, 0, sizeof(peer));
}

KPeer::~KPeer() { sock.Close(); }

bool KPeer::Start(bool h, int p, const std::string& a, const std::string& g, const std::string& n, std::string& error)
{
    host = h;
    app = Trunc(a, 127);
    game = Trunc(g, 127);
    nick = Trunc(n, 31);
    if (!sock.Open(p)) { error = "Cannot open UDP port " + Itoa(p) + "."; return false; }
    port = sock.Port();
    status = 1;
    active = true;
    lastSend = lastRecv = Now();
    Log("p2p start host=%d port=%d", h, port);
    return true;
}

bool KPeer::ConnectTo(const std::string& h, int p, std::string& error)
{
    if (!active || host) return false;
    if (!Resolve(h, p, &peer)) { error = "Cannot resolve " + h + "."; return false; }
    peerKnown = true;
    lastRecv = Now();
    QueueLogin(1);
    return true;
}

void KPeer::SendRaw(const std::string& d)
{
    if (!sock.IsOpen() || !peerKnown) return;
    sock.SendTo(peer, d.data(), (int)d.size());
    lastSend = Now();
    ackDue = false;
}

void KPeer::SendAck()
{
    std::string d(1, (char)0xFF);
    Put32(d, nextSerial ? nextSerial - 1 : kNone);
    Put32(d, lastIn);
    SendRaw(d);
}

void KPeer::SendWindow()
{
    if (unacked.empty()) { SendAck(); return; }
    size_t n = 0, size = 9;
    while (n < unacked.size() && n < kMaxPerDatagram && size + 1 + unacked[n].bytes.size() <= kMaxDatagram)
        size += 1 + unacked[n++].bytes.size();
    if (n == 0) return;
    std::string d(1, (char)n);
    Put32(d, unacked[n - 1].serial);
    Put32(d, lastIn);
    for (size_t i = 0; i < n; i++) {
        d += (char)unacked[i].bytes.size();
        d += unacked[i].bytes;
    }
    SendRaw(d);
}

void KPeer::Queue(int type, int flags, const std::string& body)
{
    Pending p;
    p.serial = nextSerial++;
    p.bytes += (char)((type & 15) | (flags << 4));
    p.bytes += body.substr(0, 254);
    unacked.push_back(p);
    SendWindow();
}

void KPeer::QueueLogin(int flags)
{
    std::string l[5];
    l[0] = app; l[1] = ""; l[2] = nick; l[3] = "n02"; l[4] = "0.18";
    Queue(T_LOGN, flags, std::string(1, (char)0x0A) + Strs(l, 5));
}

void KPeer::Parse(const unsigned char* b, int len)
{
    const unsigned count = b[0];
    const unsigned long serial = Get32(b + 1), ack = Get32(b + 5);
    if (ack != kNone) {
        while (!unacked.empty() && (long)(unacked.front().serial - ack) <= 0) unacked.pop_front();
    }
    if (count == 0xFF || count == 0) return;
    unsigned long s = serial - count + 1;
    int o = 9;
    for (unsigned i = 0; i < count; i++, s++) {
        if (o >= len) return;
        const int l = b[o];
        if (l < 1 || o + 1 + l > len) return;
        const unsigned long expect = lastIn + 1;   // kNone + 1 == 0
        if (s == expect) {
            Instr in;
            in.type = b[o + 1] & 15;
            in.flags = b[o + 1] >> 4;
            in.body.assign((const char*)b + o + 2, l - 1);
            inbox.push_back(in);
            lastIn = s;
            ackDue = true;
        }
        o += 1 + l;
    }
}

void KPeer::Receive()
{
    if (!sock.IsOpen()) return;
    for (int k = 0; k < 256; k++) {
        unsigned char buf[2048];
        sockaddr_in from;
        int len = sock.RecvFrom(buf, sizeof(buf), &from);
        if (len <= 0) break;
        if (len < 9) continue;
        if (peerKnown && !SameAddr(from, peer)) continue;
        if (!peerKnown) {
            // A host takes the first login request: serial 0, a LOGN request instruction.
            if (!host || buf[0] < 1 || buf[0] == 0xFF || Get32(buf + 1) != (unsigned long)(buf[0] - 1) ||
                len < 11 || (buf[10] & 15) != T_LOGN || (buf[10] >> 4) != 1)
                continue;
            peer = from;
            peerKnown = true;
        }
        lastRecv = Now();
        Parse(buf, len);
    }
}

void KPeer::ResetPeer()
{
    peerKnown = connected = joined = false;
    memset(&peer, 0, sizeof(peer));
    nextSerial = 0;
    lastIn = kNone;
    unacked.clear();
    inbox.clear();
    status = host ? 1 : 0;
    userReady = peerReady = peerLoaded = loadSent = false;
    peerName.erase();
    ping = -1;
}

void KPeer::StartGameIfReady()
{
    if (status != 1 || !connected || !userReady || !peerReady || game.empty()) return;
    if (!loadSent) {
        Queue(T_LOAD, 0);
        loadSent = true;
    }
    status = 2;
    Push(events, EV_BEGIN, game, std::string(), host ? 1 : 2, 2);
}

void KPeer::EndedByPeer()
{
    status = 1;
    userReady = peerReady = peerLoaded = loadSent = false;
    peerData.clear();
    userData.clear();
    Push(events, EV_DROPPED, peerName, std::string(), host ? 2 : 1);
    Push(events, EV_DROPPED, nick, std::string(), host ? 1 : 2);
    Push(events, EV_ENDED);
    Push(events, EV_PEER);
}

void KPeer::PeerLeft()
{
    bool wasHost = host;
    std::string who = peerName;
    ResetPeer();
    Push(events, EV_PEER);
    Push(events, EV_INFO, "* " + who + " left", "", 1);
    if (!wasHost) {
        status = 0;
        Push(events, EV_LOST, "The host left.");
    }
}

bool KPeer::Handle(const Instr& in)
{
    switch (in.type) {
    case T_LOGN: {
        std::vector<std::string> f = Split(in.body, 1);
        std::string a = f.size() > 0 ? f[0] : std::string(), name = f.size() > 2 ? f[2] : std::string();
        if (host && !connected && in.flags == 1) {
            peerName = Trunc(name, 31);
            peerApp = a;
            if (a != app) Push(events, EV_INFO, "! Emulator/version difference (" + a + "): the game may desync.", "", 1);
            QueueLogin(2);
        } else if (host && !connected && in.flags == 2) {
            connected = joined = true;
            Push(events, EV_INFO, "* " + peerName + " joined", "", 1);
            Push(events, EV_PEER);
            std::string g[1];
            g[0] = game;
            Queue(T_GAME, 2, Strs(g, 1));
            if (userReady) Queue(T_READY, 1);
        } else if (!host && !connected && in.flags == 2) {
            connected = true;
            status = 1;
            peerName = Trunc(name, 31);
            peerApp = a;
            QueueLogin(2);
            Push(events, EV_PEER);
        }
        break;
    }
    case T_GAME:
        if (!host && connected && in.flags == 2) {
            std::vector<std::string> f = Split(in.body, 0);
            game = f.empty() ? std::string() : Trunc(f[0], 127);
            peerReady = false;
            if (!joined) {
                joined = true;
                Push(events, EV_INFO, "* Joined " + peerName, "", 1);
            }
            Push(events, EV_PEER);
            StartGameIfReady();
        } else if (!host && connected && in.flags == 0) {
            Queue(T_GAME, 4);
        }
        break;
    case T_READY:
        peerReady = in.flags == 1;
        Push(events, EV_PEER);
        StartGameIfReady();
        break;
    case T_LOAD:
        peerLoaded = true;
        StartGameIfReady();
        break;
    case T_PING:
        if (in.flags == 0) Queue(T_PING, 1);
        break;
    case T_CHAT: {
        std::vector<std::string> f = Split(in.body, 0);
        Push(events, EV_GCHAT, peerName, f.empty() ? std::string() : Trunc(f[0], 250));
        break;
    }
    case T_START:
        peerStart = in.body.empty() ? 0 : (unsigned char)in.body[0];
        break;
    case T_DROP:
        if (status >= 2) {
            EndedByPeer();
            return false;
        }
        break;
    case T_EXIT: {
        bool inGame = status >= 2;
        if (inGame) EndedByPeer();
        PeerLeft();
        return !inGame;
    }
    default:
        break;
    }
    return true;
}

void KPeer::Housekeeping()
{
    if (!peerKnown) return;
    if (!unacked.empty() && Since(lastSend) >= kResendMs) SendWindow();
    else if (ackDue) SendWindow();
    else if (Since(lastSend) >= kKeepAliveMs) SendAck();
    if (connected && Since(lastRecv) >= kPeerTimeoutMs) {
        Log("peer timed out");
        if (status >= 2) EndedByPeer();
        PeerLeft();
    }
}

void KPeer::Poll()
{
    if (!active) return;
    Receive();
    while (!inbox.empty() && status < 2) {
        Instr in = inbox.front();
        inbox.pop_front();
        if (in.type != T_DATA) Handle(in);
    }
    if (active) Housekeeping();
}

// One round of the link while a game loads or waits for data. False: the game ended or the peer left.
bool KPeer::Pump()
{
    Receive();
    while (!inbox.empty()) {
        Instr in = inbox.front();
        inbox.pop_front();
        if (in.type == T_DATA) peerData.push_back(in.body);
        else if (!Handle(in)) return false;
    }
    Housekeeping();
    return connected;
}

bool KPeer::LoadGame()
{
    peerData.clear();
    userData.clear();
    peerStart = -1;
    frame = 0;
    if (!loadSent) {
        Queue(T_LOAD, 0);
        loadSent = true;
    }
    DWORD t0 = Now();
    while (!peerLoaded) {
        if (!connected || Since(t0) >= kLoadWaitMs || !Pump()) return false;
        Idle(&sock);
    }
    // Pings: each side sends kPingRounds pings, one at a time, and echoes the peer's.
    int total = 0;
    for (int i = 0; i < kPingRounds; i++) {
        DWORD t = Now();
        Queue(T_PING, 0);
        bool echoed = false;
        while (!echoed) {
            if (!connected || Since(t) >= kPingWaitMs) return false;
            Receive();
            while (!inbox.empty()) {
                Instr in = inbox.front();
                inbox.pop_front();
                if (in.type == T_PING && in.flags == 1) echoed = true;
                else if (in.type == T_DATA) peerData.push_back(in.body);
                else if (!Handle(in)) return false;
            }
            Housekeeping();
            if (!echoed) Idle(&sock);
        }
        total += Since(t);
    }
    ping = total / kPingRounds;
    // Frame delay: about two thirds of the round trip in frames, at least 1.
    int own = Max(1, Min(60, ping * 60 * 2 / 3 / 1000));
    std::string body(3, '\0');
    body[0] = (char)own;
    Queue(T_START, 0, body);
    t0 = Now();
    while (peerStart < 0) {
        if (!connected || Since(t0) >= kPingWaitMs || !Pump()) return false;
        Idle(&sock);
    }
    delay = Max(own, Min(60, peerStart));
    Log("p2p ping %d ms, frame delay %d", ping, delay);
    status = 3;
    return true;
}

void KPeer::SetReady(bool r)
{
    if (!active || userReady == r) return;
    userReady = r;
    if (connected) Queue(T_READY, r ? 1 : 0);
    Push(events, EV_PEER);
    StartGameIfReady();
}

void KPeer::SendChat(const std::string& text)
{
    if (!active) return;
    std::string t = Trunc(text, 250);
    if (peerKnown && connected) {
        std::string l[1];
        l[0] = t;
        Queue(T_CHAT, 0, Strs(l, 1));
    }
    Push(events, EV_GCHAT, nick, t);   // the sender sees its own line too (like a Kaillera server)
}

void KPeer::DropGame()
{
    if (!active) return;
    if (peerKnown && status >= 2) Queue(T_DROP, 1);
    bool was = status >= 2;
    status = connected ? 1 : 0;
    userReady = peerReady = peerLoaded = loadSent = false;
    peerData.clear();
    userData.clear();
    if (was) {
        Push(events, EV_DROPPED, peerName, std::string(), host ? 2 : 1);
        Push(events, EV_DROPPED, nick, std::string(), host ? 1 : 2);
    }
    Push(events, EV_ENDED);
    Push(events, EV_PEER);
}

void KPeer::Disconnect()
{
    if (!active) return;
    if (peerKnown) {
        Queue(T_EXIT, 0);
        SendWindow();
    }
    sock.Close();
    active = false;
    connected = false;
    status = 0;
}

int KPeer::Modify(void* values, int size)
{
    if (!active || !connected || status == 0 || size < 1 || size > 32) return -1;
    if (status < 3) {
        dataLen = size;
        if (!LoadGame()) {
            if (connected || status >= 2) DropGame();
            return -1;
        }
    }
    std::string mine((const char*)values, size);
    userData.push_back(mine);
    Queue(T_DATA, 0, mine);
    if (frame++ < delay) return 0;
    DWORD start = Now(), lastResend = start;
    int spins = 0;
    while (peerData.empty()) {
        if (status != 3 || !connected) return -1;
        Receive();
        while (!inbox.empty() && status == 3) {
            Instr in = inbox.front();
            inbox.pop_front();
            if (in.type == T_DATA) peerData.push_back(in.body);
            else if (!Handle(in)) return -1;
        }
        if (!peerData.empty()) break;
        if (Since(lastResend) >= 20) {
            SendWindow();
            lastResend = Now();
        }
        if (Since(start) >= kDataTimeoutMs) {
            Log("p2p data timeout");
            DropGame();
            return -1;
        }
        if (++spins > 30) Idle(&sock);
    }
    if (ackDue) SendWindow();
    std::string pv = peerData.front();
    peerData.pop_front();
    if ((int)pv.size() != size) {
        Log("peer value size %d differs from %d", (int)pv.size(), size);
        DropGame();
        return -1;
    }
    std::string own = userData.front();
    userData.pop_front();
    char* out = (char*)values;
    const std::string& first = host ? own : pv;
    const std::string& second = host ? pv : own;
    memcpy(out, first.data(), size);
    memcpy(out + size, second.data(), size);
    return size * 2;
}

} // namespace kc
