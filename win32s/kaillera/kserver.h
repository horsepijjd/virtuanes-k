// Kaillera server protocol client (UDP), polled. See kcommon.h for the license notice.
#ifndef KSERVER_H
#define KSERVER_H
#include "kcommon.h"

namespace kc {

struct KUser   { std::string name; int ping; int status; int id; int conn; KUser() : ping(0), status(0), id(0), conn(0) {} };
struct KPlayer { std::string name; int ping; int id; int conn; KPlayer() : ping(0), id(0), conn(0) {} };
struct KRoom   { std::string name, emu, owner, count; unsigned id; int status; KRoom() : id(0), status(0) {} };

// One Kaillera message of the instruction layer (type, user name, body).
struct Msg {
    int type;
    std::string user, d;
    size_t pos;
    Msg() : type(0), pos(0) {}
    explicit Msg(int t) : type(t), pos(0) {}
    void PutByte(int v) { d += (char)v; }
    void PutShort(int v) { PutByte(v); PutByte(v >> 8); }
    void PutInt(unsigned long v) { for (int i = 0; i < 4; i++) PutByte((int)(v >> (8 * i))); }
    void PutStr(const std::string& s) { d += s; d += (char)0; }
    void PutBytes(const void* p, int n) { d.append((const char*)p, n); }
    size_t Left() const { return d.size() - pos; }
    unsigned GetByte() { return pos < d.size() ? (unsigned char)d[pos++] : 0; }
    unsigned GetShort() { unsigned lo = GetByte(); return lo | (GetByte() << 8); }
    long GetInt() { unsigned long v = 0; for (int i = 0; i < 4; i++) v |= (unsigned long)GetByte() << (8 * i); return (long)v; }
    std::string GetStr(size_t max)
    {
        std::string s;
        while (pos < d.size()) {
            char c = d[pos++];
            if (c == 0) break;
            if (s.size() + 1 < max) s += c;
        }
        return s;
    }
    void GetBytes(std::string& out, size_t n) { n = n < Left() ? n : Left(); out.assign(d, pos, n); pos += n; }
    std::string Encode() const;
    bool Decode(const char* p, int n);
};

enum {
    I_NONE, I_USERLEAV, I_USERJOIN, I_USERLOGN, I_LONGSUCC, I_SERVPING, I_USERPONG, I_PARTCHAT,
    I_GAMECHAT, I_TMOUTRST, I_GAMEMAKE, I_GAMRLEAV, I_GAMRJOIN, I_GAMRSLST, I_GAMESTAT, I_GAMRKICK,
    I_GAMESHUT, I_GAMEBEGN, I_GAMEDATA, I_GAMCDATA, I_GAMRDROP, I_GAMRSRDY, I_LOGNSTAT, I_MOTDLINE
};

class KServer {
public:
    KServer();
    ~KServer();

    // Starts the handshake (HELLO0.83); progress is reported through events and Poll().
    bool Connect(const std::string& host, int port, const std::string& app, const std::string& nick, int conn,
                 std::string& error);
    void Disconnect(const char* quitMessage);
    void Poll();                                  // nonblocking: reads, processes, timers

    void Chat(const std::string& text);
    void GameChat(const std::string& text);
    void CreateGame(const std::string& name);
    void JoinGame(unsigned id, const std::string& name);
    void LeaveGame();
    void StartGame();
    void Kick(int userId);
    void Drop();                                  // GAMRDROP: leave the running game
    int Modify(void* values, int size);           // kailleraModifyPlayValues semantics

    // state (read by the UI)
    int phase;                                    // 0 closed, 1 HELLO sent, 2 logging in / logged in
    int userStat;                                 // 0 dc, 1 connected, 2 logged in, 3 in a room
    int playerStat;                               // -1/0 idle, 1 netsync, 2 playing
    int delayFrames, playerNo, numPlayers, conn;
    bool owner;
    unsigned roomId;
    std::string roomName, nick, app, serverName, host;
    std::vector<KUser> users;
    std::vector<KRoom> rooms;
    std::vector<KPlayer> players;
    bool usersDirty, roomsDirty, playersDirty;
    EventQueue events;
    int myPing;

    UdpSock sock;

private:
    sockaddr_in serverAddr, gameAddr;
    // reliable message layer
    struct Out { u16 serial; std::string body; };
    std::deque<Out> outgoing;
    std::map<u16, std::string> incoming;
    u16 nextSent, nextRecv;
    DWORD tStart, tLastRecv, tLastSend, tKeepAlive;
    unsigned userId;
    bool idRequested, gameRequested, leaveRequested;
    std::string pendingGame;
    // game data
    int dataLen, reqLen, frameNo;
    std::string userBuf;
    std::deque<std::string> gv, cache;

    void Send(const Msg& m);
    void SendWindow(int limit);
    void ReceiveAll();
    void Datagram(const char* p, int n);
    void Process(Msg& m);
    void Timers();
    void StartSequence(int size);
    void Closed(const std::string& why);
    void UpsertUser(const KUser& u);
    void RemoveUser(int id);
    void UpsertRoom(const KRoom& r);
    void UpsertPlayer(const KPlayer& p);
};

} // namespace kc
#endif
