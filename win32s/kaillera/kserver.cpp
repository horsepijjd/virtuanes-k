// Kaillera server protocol client, ported from the n02 core (kcore/kaillera_core.cpp, k_message.h,
// k_instruction.h; MIT) as used by FCEUXK (GPL-2.0-or-later), reworked to a single-threaded polling
// model: nothing here blocks except Modify(), which waits in small slices through Idle().
#include "kserver.h"

namespace kc {

static const int kHelloResendMs = 1500, kHelloTimeoutMs = 15000, kLoginTimeoutMs = 20000;
static const int kLostMs = 90000, kKeepAliveMs = 60000;
static const int kDataTimeoutMs = 60000, kNetsyncTimeoutMs = 120000;
static const int kMaxQueue = 256;

std::string Msg::Encode() const
{
    std::string s;
    s += (char)type;
    s += user;
    s += (char)0;
    s += d;
    return s;
}

bool Msg::Decode(const char* p, int n)
{
    if (n < 2 || (unsigned char)p[0] > I_MOTDLINE) return false;
    const char* end = (const char*)memchr(p + 1, 0, n - 1);
    if (!end) return false;
    type = (unsigned char)p[0];
    user.assign(p + 1, Min((int)(end - p - 1), 31));
    d.assign(end + 1, n - (int)(end + 1 - p));
    pos = 0;
    return true;
}

KServer::KServer()
    : phase(0), userStat(0), playerStat(-1), delayFrames(0), playerNo(0), numPlayers(0), conn(1), owner(false),
      roomId(0), usersDirty(false), roomsDirty(false), playersDirty(false), myPing(0),
      nextSent(0), nextRecv(0), tStart(0), tLastRecv(0), tLastSend(0), tKeepAlive(0), userId(0xFFFF),
      idRequested(false), gameRequested(false), leaveRequested(false), dataLen(0), reqLen(0), frameNo(0)
{
    memset(&serverAddr, 0, sizeof(serverAddr));
    memset(&gameAddr, 0, sizeof(gameAddr));
}

KServer::~KServer() { sock.Close(); }

bool KServer::Connect(const std::string& h, int port, const std::string& a, const std::string& n, int c, std::string& error)
{
    if (c < 1 || c > 6) { error = "Bad connection type."; return false; }
    host = h;
    app = Trunc(a, 127);
    nick = Trunc(n, 31);
    conn = c;
    if (!Resolve(h, port, &serverAddr)) { error = "Cannot resolve " + h + "."; return false; }
    if (!sock.Open(0)) { error = "Cannot open a UDP socket."; return false; }
    phase = 1;
    userStat = 0;
    playerStat = -1;
    outgoing.clear();
    incoming.clear();
    nextSent = nextRecv = 0;
    users.clear(); rooms.clear(); players.clear();
    usersDirty = roomsDirty = playersDirty = true;
    tStart = tLastSend = tLastRecv = tKeepAlive = Now();
    static const char hello[] = "HELLO0.83";
    sock.SendTo(serverAddr, hello, sizeof(hello));
    Push(events, EV_STATUS, "Contacting " + h + "...");
    Log("connect %s:%d", h.c_str(), port);
    return true;
}

void KServer::Closed(const std::string& why)
{
    bool was = phase != 0;
    sock.Close();
    phase = 0;
    userStat = 0;
    playerStat = -1;
    owner = false;
    players.clear();
    playersDirty = true;
    if (was) Push(events, EV_LOST, why);
}

void KServer::Disconnect(const char* quit)
{
    if (phase == 2 && userStat > 1) {
        Msg m(I_USERLEAV);
        m.PutShort(0xFFFF);
        m.PutStr(quit ? quit : "");
        Send(m);
        SendWindow(3);
    }
    sock.Close();
    phase = 0;
    userStat = 0;
    playerStat = -1;
    owner = false;
}

void KServer::Send(const Msg& m)
{
    Out o;
    o.serial = nextSent++;
    o.body = m.Encode();
    if (o.body.size() > 4000) o.body.resize(4000);
    if (outgoing.size() == 15) outgoing.pop_front();
    outgoing.push_back(o);
    SendWindow(3);
}

void KServer::SendWindow(int limit)
{
    if (!sock.IsOpen() || phase != 2) return;
    std::string d(1, (char)0);
    int count = 0;
    for (std::deque<Out>::reverse_iterator it = outgoing.rbegin(); it != outgoing.rend() && limit-- > 0; ++it) {
        if (d.size() + 4 + it->body.size() > 4096) break;
        d += (char)(it->serial & 0xFF);
        d += (char)(it->serial >> 8);
        d += (char)(it->body.size() & 0xFF);
        d += (char)(it->body.size() >> 8);
        d += it->body;
        count++;
    }
    d[0] = (char)count;
    sock.SendTo(gameAddr, d.data(), (int)d.size());
    tLastSend = Now();
}

void KServer::Datagram(const char* p, int n)
{
    int count = (unsigned char)p[0];
    int off = 1;
    for (int i = 0; i < count && n - off >= 4; i++) {
        u16 serial = (u16)((unsigned char)p[off] | ((unsigned char)p[off + 1] << 8));
        int size = (unsigned char)p[off + 2] | ((unsigned char)p[off + 3] << 8);
        off += 4;
        if (size > n - off) break;
        if ((u16)(serial - nextRecv) < 256 && incoming.find(serial) == incoming.end())
            incoming[serial] = std::string(p + off, size);
        off += size;
    }
    for (;;) {
        std::map<u16, std::string>::iterator it = incoming.find(nextRecv);
        if (it == incoming.end()) break;
        std::string body = it->second;
        incoming.erase(it);
        nextRecv++;
        Msg m;
        if (m.Decode(body.data(), (int)body.size())) Process(m);
        if (phase != 2) break;
    }
}

void KServer::ReceiveAll()
{
    static char buf[8192];
    for (int k = 0; k < 200 && phase != 0; k++) {
        sockaddr_in from;
        int n = sock.RecvFrom(buf, sizeof(buf), &from);
        if (n <= 0) break;
        tLastRecv = Now();
        if (from.sin_addr.s_addr != serverAddr.sin_addr.s_addr) continue;
        if (phase == 1) {
            if (n > 9 && strncmp(buf, "HELLOD00D", 9) == 0) {
                char tmp[16];
                memset(tmp, 0, sizeof(tmp));
                memcpy(tmp, buf + 9, Min(n - 9, 8));
                int gp = atoi(tmp);
                if (gp <= 0 || gp > 65535) { Closed("The server sent a bad port."); return; }
                gameAddr = serverAddr;
                gameAddr.sin_port = htons((u_short)gp);
                phase = 2;
                userStat = 1;
                tStart = tLastSend = Now();
                Msg m(I_USERLOGN);
                m.user = nick;
                m.PutStr(app);
                m.PutByte(conn);
                Send(m);
                Push(events, EV_STATUS, "Logging in...");
            } else if (strncmp(buf, "TOO", 3) == 0) {
                Push(events, EV_ERROR, "The server is full.");
                Closed("The server is full.");
                return;
            }
            continue;
        }
        if (from.sin_port != gameAddr.sin_port) continue;
        if (n >= 1) Datagram(buf, n);
    }
}

void KServer::Timers()
{
    if (phase == 1) {
        if (Since(tStart) > kHelloTimeoutMs) { Closed("The server did not answer."); return; }
        if (Since(tLastSend) >= kHelloResendMs) {
            static const char hello[] = "HELLO0.83";
            sock.SendTo(serverAddr, hello, sizeof(hello));
            tLastSend = Now();
        }
    } else if (phase == 2) {
        if (userStat == 1) {
            if (Since(tStart) > kLoginTimeoutMs) { Closed("The login timed out."); return; }
            if (Since(tLastSend) >= kHelloResendMs) SendWindow(3);
        } else {
            if (Since(tKeepAlive) >= kKeepAliveMs) {
                tKeepAlive = Now();
                Send(Msg(I_TMOUTRST));
            }
            if (playerStat < 1 && Since(tLastRecv) > kLostMs) Closed("The server stopped answering.");
        }
    }
}

void KServer::Poll()
{
    if (phase == 0) return;
    ReceiveAll();
    if (phase != 0) Timers();
}

// ---- model helpers -------------------------------------------------------------------------
void KServer::UpsertUser(const KUser& u)
{
    for (size_t i = 0; i < users.size(); i++)
        if (users[i].id == u.id) { users[i] = u; usersDirty = true; return; }
    users.push_back(u);
    usersDirty = true;
}

void KServer::RemoveUser(int id)
{
    for (size_t i = 0; i < users.size(); i++)
        if (users[i].id == id) { users.erase(users.begin() + i); usersDirty = true; return; }
}

void KServer::UpsertRoom(const KRoom& r)
{
    for (size_t i = 0; i < rooms.size(); i++)
        if (rooms[i].id == r.id) { rooms[i] = r; roomsDirty = true; return; }
    rooms.push_back(r);
    roomsDirty = true;
}

void KServer::UpsertPlayer(const KPlayer& p)
{
    for (size_t i = 0; i < players.size(); i++)
        if (players[i].id == p.id) { players[i] = p; playersDirty = true; return; }
    players.push_back(p);
    playersDirty = true;
}

static std::string Clean(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size() && o.size() < 400; i++) o += (s[i] == '\r' || s[i] == '\n') ? ' ' : s[i];
    return o;
}

// ---- instruction processing ------------------------------------------------------------------
void KServer::Process(Msg& m)
{
    switch (m.type) {
    case I_USERJOIN: {
        KUser u;
        u.id = m.GetShort();
        u.ping = m.GetInt();
        u.conn = m.GetByte();
        u.name = m.user;
        u.status = 1;
        UpsertUser(u);
        Push(events, EV_INFO, "* " + u.name + " joined");
        break;
    }
    case I_USERLEAV: {
        int id = m.GetShort();
        std::string msg = m.GetStr(128);
        RemoveUser(id);
        Push(events, EV_INFO, "* " + m.user + " left" + (msg.empty() ? "" : " (" + Clean(msg) + ")"));
        break;
    }
    case I_GAMEMAKE: {
        KRoom r;
        r.name = m.GetStr(128);
        r.emu = m.GetStr(128);
        r.id = (unsigned)m.GetInt();
        r.owner = m.user;
        r.status = 0;
        r.count = "1/?";
        UpsertRoom(r);
        if (gameRequested && r.name == pendingGame && r.emu == app && r.owner == nick) {
            gameRequested = false;
            roomId = r.id;
            roomName = r.name;
            idRequested = true;
            userStat = 3;
            playerStat = 0;
            owner = true;
            players.clear();
            playersDirty = true;
            Push(events, EV_JOINED, r.name);
        }
        break;
    }
    case I_GAMESTAT: {
        unsigned id = (unsigned)m.GetInt();
        int status = m.GetByte();
        int count = m.GetByte();
        int max = m.GetByte();
        for (size_t i = 0; i < rooms.size(); i++)
            if (rooms[i].id == id) {
                rooms[i].status = status;
                rooms[i].count = Itoa(count) + "/" + Itoa(max);
                roomsDirty = true;
            }
        break;
    }
    case I_GAMESHUT: {
        unsigned id = (unsigned)m.GetInt();
        for (size_t i = 0; i < rooms.size(); i++)
            if (rooms[i].id == id) { rooms.erase(rooms.begin() + i); roomsDirty = true; break; }
        if (userStat == 3 && id == roomId) {
            userStat = 2;
            playerStat = -1;
            owner = false;
            players.clear();
            playersDirty = true;
            Push(events, EV_ENDED);
            Push(events, EV_LEFT, "The room was closed.");
        }
        break;
    }
    case I_GAMEBEGN: {
        if (userStat != 3 || m.Left() < 4) break;
        playerStat = 1;
        int throughput = (int)m.GetShort();
        delayFrames = (throughput + 1) * conn - 1;
        playerNo = m.GetByte();
        numPlayers = m.GetByte();
        Push(events, EV_BEGIN, roomName, std::string(), playerNo, numPlayers);
        Log("GAMEBEGN delay %d player %d/%d", delayFrames, playerNo, numPlayers);
        break;
    }
    case I_GAMRSLST: {
        bool wasIn = userStat == 3;
        userStat = 3;
        if (playerStat < 1) playerStat = 0;
        players.clear();
        long n = m.GetInt();
        if (n < 0 || n > 64) n = 0;
        for (long i = 0; i < n; i++) {
            KPlayer p;
            p.name = m.GetStr(32);
            p.ping = m.GetInt();
            p.id = m.GetShort();
            p.conn = m.GetByte();
            UpsertPlayer(p);
        }
        playersDirty = true;
        if (!owner && !wasIn) {
            leaveRequested = false;
            Push(events, EV_JOINED, roomName);
        }
        break;
    }
    case I_GAMRJOIN: {
        m.GetInt();
        KPlayer p;
        p.name = m.GetStr(32);
        p.ping = m.GetInt();
        p.id = m.GetShort();
        p.conn = m.GetByte();
        UpsertPlayer(p);
        if (idRequested && p.name == nick && p.conn == conn) {
            userId = p.id;
            idRequested = false;
            userStat = 3;
            if (playerStat < 1) playerStat = 0;
        }
        Push(events, EV_INFO, "* " + p.name + " joined the room", "", 1);
        break;
    }
    case I_GAMRLEAV: {
        int id = m.GetShort();
        for (size_t i = 0; i < players.size(); i++)
            if (players[i].id == id) { players.erase(players.begin() + i); playersDirty = true; break; }
        if (id == (int)userId && !leaveRequested && userStat == 3) {
            userStat = 2;
            playerStat = -1;
            owner = false;
            players.clear();
            playersDirty = true;
            Push(events, EV_ENDED);
            Push(events, EV_LEFT, "You were removed from the room.");
        } else {
            Push(events, EV_INFO, "* " + m.user + " left the room", "", 1);
        }
        break;
    }
    case I_GAMRDROP: {
        int who = m.GetByte();
        if (playerNo == who && playerStat > 0) {
            playerStat = 0;
            Push(events, EV_ENDED);
        }
        Push(events, EV_DROPPED, m.user, std::string(), who);
        break;
    }
    case I_PARTCHAT:
        Push(events, EV_CHAT, m.user, Clean(m.d.substr(0, m.d.find('\0'))));
        break;
    case I_GAMECHAT:
        Push(events, EV_GCHAT, m.user, m.d.substr(0, m.d.find('\0')));
        break;
    case I_MOTDLINE:
        Push(events, EV_MOTD, m.user, Clean(m.d.substr(0, m.d.find('\0'))));
        break;
    case I_LONGSUCC: {
        bool first = userStat == 1;
        if (userStat == 1) userStat = 2;
        long uz = m.GetInt(), gz = m.GetInt();
        if (uz < 0 || gz < 0 || uz > (long)m.Left() || gz > (long)m.Left()) break;
        for (long i = 0; i < uz; i++) {
            KUser u;
            u.name = m.GetStr(32);
            u.ping = m.GetInt();
            u.status = m.GetByte();
            u.id = m.GetShort();
            u.conn = m.GetByte();
            UpsertUser(u);
        }
        for (long j = 0; j < gz; j++) {
            KRoom r;
            r.name = m.GetStr(128);
            r.id = (unsigned)m.GetInt();
            r.emu = m.GetStr(128);
            r.owner = m.GetStr(32);
            r.count = m.GetStr(20);
            r.status = m.GetByte();
            UpsertRoom(r);
        }
        tKeepAlive = Now();
        if (first) Push(events, EV_LOGGEDIN);
        break;
    }
    case I_SERVPING: {
        Msg pong(I_USERPONG);
        for (int i = 0; i < 4; i++) pong.PutInt(i);
        Send(pong);
        break;
    }
    case I_LOGNSTAT: {
        m.GetShort();
        Push(events, EV_STATUS, Clean(m.GetStr(128)));
        break;
    }
    case I_GAMRSRDY:
        if (playerStat == 1) playerStat = 2;
        break;
    case I_GAMEDATA: {
        unsigned len = m.GetShort();
        if (playerStat < 2 || !len || len > m.Left() || len % conn || (int)(len / conn) > 8 * dataLen ||
            (int)gv.size() + conn > kMaxQueue)
            break;
        std::string blk;
        m.GetBytes(blk, len);
        if ((int)cache.size() >= kMaxQueue) cache.pop_front();
        cache.push_back(blk);
        int ilen = (int)blk.size() / conn;
        for (int x = 0; x + ilen <= (int)blk.size(); x += ilen) gv.push_back(blk.substr(x, ilen));
        break;
    }
    case I_GAMCDATA: {
        unsigned idx = m.GetByte();
        if (playerStat < 2 || idx >= cache.size() || (int)gv.size() + conn > kMaxQueue) break;
        const std::string& blk = cache[idx];
        int ilen = (int)blk.size() / conn;
        if (ilen <= 0) break;
        for (int x = 0; x + ilen <= (int)blk.size(); x += ilen) gv.push_back(blk.substr(x, ilen));
        break;
    }
    default:
        break;
    }
}

// ---- user actions -----------------------------------------------------------------------------
void KServer::Chat(const std::string& text)
{
    if (userStat < 2) return;
    Msg m(I_PARTCHAT);
    m.PutStr(Trunc(text, 200));
    Send(m);
}

void KServer::GameChat(const std::string& text)
{
    if (userStat < 2) return;
    Msg m(I_GAMECHAT);
    m.PutStr(Trunc(text, 200));
    Send(m);
}

void KServer::Kick(int id)
{
    if (userStat < 2) return;
    Msg m(I_GAMRKICK);
    m.PutShort(id);
    Send(m);
}

void KServer::JoinGame(unsigned id, const std::string& name)
{
    if (userStat != 2) return;
    gameRequested = false;
    leaveRequested = false;
    owner = false;
    roomId = id;
    roomName = name;
    idRequested = true;
    Msg m(I_GAMRJOIN);
    m.PutInt(id);
    m.PutByte(0);
    m.PutInt(0);
    m.PutShort(0xFFFF);
    m.PutByte(conn);
    Send(m);
}

void KServer::CreateGame(const std::string& name)
{
    if (userStat != 2) return;
    pendingGame = Trunc(name, 127);
    roomName = pendingGame;
    gameRequested = true;
    owner = true;
    leaveRequested = false;
    Msg m(I_GAMEMAKE);
    m.PutStr(pendingGame);
    m.PutByte(0);
    m.PutInt(0xFFFFFFFFUL);
    Send(m);
}

void KServer::LeaveGame()
{
    if (userStat < 3) return;
    leaveRequested = true;
    Msg m(I_GAMRLEAV);
    m.PutShort(0xFFFF);
    Send(m);
    userStat = 2;
    playerStat = -1;
    owner = false;
    players.clear();
    playersDirty = true;
    Push(events, EV_ENDED);
    Push(events, EV_LEFT, "");
}

void KServer::StartGame()
{
    if (userStat != 3 || !owner) return;
    leaveRequested = false;
    Msg m(I_GAMEBEGN);
    m.PutInt(0xFFFFFFFFUL);
    Send(m);
}

void KServer::Drop()
{
    if (userStat < 3) return;
    leaveRequested = false;
    Msg m(I_GAMRDROP);
    m.PutByte(0);
    Send(m);
    SendWindow(5);
    if (playerStat > 0) {
        playerStat = 0;
        Push(events, EV_ENDED);
    }
}

// ---- the game loop -----------------------------------------------------------------------------
void KServer::StartSequence(int size)
{
    dataLen = size;
    reqLen = size * conn;
    userBuf.erase();
    frameNo = 0;
    gv.clear();
    cache.clear();
    Send(Msg(I_GAMRSRDY));
    DWORD t0 = Now(), tr = t0;
    while (playerStat == 1 && phase == 2) {
        ReceiveAll();
        if (playerStat != 1 || phase != 2) break;
        if (Since(t0) > kNetsyncTimeoutMs) { playerStat = 0; break; }
        if (Since(tr) >= 2000) { SendWindow(5); tr = Now(); }
        Timers();
        Idle(&sock);
    }
}

int KServer::Modify(void* values, int size)
{
    if (phase != 2 || !(userStat > 2 && playerStat > 0) || size < 1) return -1;
    if (playerStat == 1) {
        StartSequence(size);
        if (!(phase == 2 && userStat > 2 && playerStat > 1)) return -1;
    }
    userBuf.append((const char*)values, size);
    if ((int)userBuf.size() >= reqLen) {
        Msg m(I_GAMEDATA);
        m.PutShort(reqLen);
        m.PutBytes(userBuf.data(), reqLen);
        Send(m);
        userBuf.erase(0, reqLen);
    }
    DWORD tWait = Now(), tResend = tWait;
    int spins = 0;
    for (;;) {
        ReceiveAll();
        if (phase != 2) return -1;
        if (frameNo < delayFrames) {
            frameNo++;
            return 0;
        }
        if (!gv.empty()) break;
        if (playerStat < 2) return -1;
        if (Since(tResend) >= 25) {
            SendWindow(5);
            tResend = Now();
        }
        if (Since(tWait) >= kDataTimeoutMs) {
            Log("data timeout");
            Drop();
            return -1;
        }
        if (++spins > 30) Idle(&sock);
    }
    if (playerStat < 2) return -1;
    std::string chunk = gv.front();
    gv.pop_front();
    memcpy(values, chunk.data(), chunk.size());
    frameNo++;
    return (int)chunk.size();
}

} // namespace kc
