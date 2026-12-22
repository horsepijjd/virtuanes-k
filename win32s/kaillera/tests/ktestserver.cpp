// Minimal Kaillera 0.83 test server (loopback), a C++ port of fceuxk/tests/fceuxk/kaillera_test_server.py
// (GPL-2.0-or-later, (C) 2026 FCEUXK contributors) with SERVPING added.
// Usage: ktestserver [port] [delay] [maxPlayers]
#include <winsock.h>
#if _MSC_VER < 1300
#define for if (0) {} else for
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <string>
#include <vector>
#include <map>

enum { USERLEAV = 1, USERJOIN, USERLOGN, LONGSUCC, SERVPING, USERPONG, PARTCHAT, GAMECHAT, TMOUTRST,
       GAMEMAKE, GAMRLEAV, GAMRJOIN, GAMRSLST, GAMESTAT, GAMRKICK, GAMESHUT, GAMEBEGN,
       GAMEDATA, GAMCDATA, GAMRDROP, GAMRSRDY, LOGNSTAT, MOTDLINE };

typedef std::string Bytes;
static Bytes U16(unsigned v) { Bytes b; b += (char)(v & 255); b += (char)((v >> 8) & 255); return b; }
static Bytes U32(unsigned long v) { Bytes b; for (int i = 0; i < 4; i++) b += (char)((v >> (8 * i)) & 255); return b; }
static Bytes Z(const Bytes& s) { return s + Bytes(1, '\0'); }
static unsigned R16(const Bytes& s, size_t p) { return (unsigned char)s[p] | ((unsigned char)s[p + 1] << 8); }
static unsigned long R32(const Bytes& s, size_t p) { return R16(s, p) | ((unsigned long)R16(s, p + 2) << 16); }
static Bytes CStr(const Bytes& s, size_t& p) { size_t e = s.find('\0', p); if (e == Bytes::npos) e = s.size(); Bytes r = s.substr(p, e - p); p = e + 1; return r; }

struct Room;
struct Client {
    sockaddr_in addr;
    unsigned uid;
    Bytes nick, app;
    int conset;
    unsigned next_in;
    std::map<unsigned, Bytes> pending;
    unsigned out_serial;
    std::vector<std::pair<unsigned, Bytes> > out;
    Room* room;
    int player;
    std::vector<Bytes> queue;
    bool ready, dropped, logged_in;
    Client() : uid(0), conset(1), next_in(0), out_serial(0), room(NULL), player(0), ready(false), dropped(false), logged_in(false) {}
};
struct Room {
    unsigned id;
    Bytes name, app;
    Client* owner;
    std::vector<Client*> members;
    bool playing;
    Room() : id(0), owner(NULL), playing(false) {}
};

static SOCKET hello, game;
static int gamePort, delayVal = 1, maxPlayers = 8;
static std::map<unsigned __int64, Client*> clients;
static std::map<unsigned, Room*> rooms;
static unsigned nextUid = 1, nextRoom = 100;

static unsigned __int64 Key(const sockaddr_in& a) { return ((unsigned __int64)a.sin_addr.s_addr << 16) | a.sin_port; }
static void Log(const char* what, const Bytes& who = "", int n = 0) { printf("[server %lu] %s %s %d\n", (unsigned long)GetTickCount(), what, who.c_str(), n); fflush(stdout); }

static void Send(Client* c, int op, const Bytes& user = "", const Bytes& payload = "")
{
    Bytes body = Bytes(1, (char)op) + user + Bytes(1, '\0') + payload;
    c->out.push_back(std::make_pair(c->out_serial, body));
    c->out_serial = (c->out_serial + 1) & 0xFFFF;
    while (c->out.size() > 3) c->out.erase(c->out.begin());
    Bytes d(1, (char)c->out.size());
    for (size_t i = c->out.size(); i-- > 0;) d += U16(c->out[i].first) + U16((unsigned)c->out[i].second.size()) + c->out[i].second;
    sendto(game, d.data(), (int)d.size(), 0, (sockaddr*)&c->addr, sizeof(c->addr));
}

static std::vector<Client*> Logged()
{
    std::vector<Client*> v;
    for (std::map<unsigned __int64, Client*>::iterator it = clients.begin(); it != clients.end(); ++it) if (it->second->logged_in) v.push_back(it->second);
    return v;
}
static void Broadcast(const std::vector<Client*>& to, int op, const Bytes& user = "", const Bytes& payload = "")
{
    std::vector<Client*> copy = to;
    for (size_t i = 0; i < copy.size(); i++) Send(copy[i], op, user, payload);
}
static void RoomStatus(Room* r)
{
    Bytes p = U32(r->id) + Bytes(1, (char)(r->playing ? 1 : 0)) + Bytes(1, (char)r->members.size()) + Bytes(1, (char)maxPlayers);
    Broadcast(Logged(), GAMESTAT, "", p);
}

static void Relay(Room* room)
{
    for (;;) {
        std::vector<Client*> active;
        for (size_t i = 0; i < room->members.size(); i++) if (room->members[i]->player && !room->members[i]->dropped) active.push_back(room->members[i]);
        if (active.empty()) return;
        for (size_t i = 0; i < active.size(); i++) if (active[i]->queue.empty()) return;
        std::map<int, Bytes> chunks;
        for (size_t i = 0; i < active.size(); i++) { chunks[active[i]->player] = active[i]->queue[0]; active[i]->queue.erase(active[i]->queue.begin()); }
        int conset = active[0]->conset < 1 ? 1 : active[0]->conset;
        size_t size = chunks[active[0]->player].size() / conset;
        Bytes out;
        for (int f = 0; f < conset; f++)
            for (size_t i = 0; i < room->members.size(); i++) {
                Client* m = room->members[i];
                if (!m->player) continue;
                std::map<int, Bytes>::iterator it = chunks.find(m->player);
                out += it != chunks.end() ? it->second.substr(f * size, size) : Bytes(size, '\0');
            }
        for (size_t i = 0; i < active.size(); i++) Send(active[i], GAMEDATA, "", U16((unsigned)out.size()) + out);
    }
}

static void Drop(Client* c)
{
    Room* room = c->room;
    if (!room || !room->playing || c->dropped || !c->player) return;
    c->dropped = true;
    c->queue.clear();
    Broadcast(room->members, GAMRDROP, c->nick, Bytes(1, (char)c->player));
    Log("drop", c->nick, c->player);
    bool all = true;
    for (size_t i = 0; i < room->members.size(); i++) if (room->members[i]->player && !room->members[i]->dropped) all = false;
    if (all) {
        room->playing = false;
        for (size_t i = 0; i < room->members.size(); i++) room->members[i]->player = 0;
        RoomStatus(room);
    } else Relay(room);
}

static void Leave(Client* c)
{
    Room* room = c->room;
    if (!room) return;
    Drop(c);
    if (room->owner == c) {
        Broadcast(Logged(), GAMESHUT, "", U32(room->id));
        for (size_t i = 0; i < room->members.size(); i++) { room->members[i]->room = NULL; room->members[i]->player = 0; }
        rooms.erase(room->id);
        delete room;
        Log("room closed");
        return;
    }
    Broadcast(room->members, GAMRLEAV, c->nick, U16(c->uid));
    for (size_t i = 0; i < room->members.size(); i++) if (room->members[i] == c) { room->members.erase(room->members.begin() + i); break; }
    c->room = NULL;
    c->player = 0;
    RoomStatus(room);
}

static void Instruction(Client* c, const Bytes& body)
{
    int op = (unsigned char)body[0];
    size_t pos = 1;
    Bytes user = CStr(body, pos);
    Bytes payload = body.substr(pos);
    if (op == USERLOGN) {
        c->nick = user.substr(0, 31);
        size_t p = 0;
        c->app = CStr(payload, p);
        c->conset = p < payload.size() ? (unsigned char)payload[p] : 1;
        c->logged_in = true;
        std::vector<Client*> users = Logged();
        Bytes out = U32((unsigned long)users.size()) + U32((unsigned long)rooms.size());
        for (size_t i = 0; i < users.size(); i++) out += Z(users[i]->nick) + U32(0) + Bytes(1, (char)1) + U16(users[i]->uid) + Bytes(1, (char)users[i]->conset);
        for (std::map<unsigned, Room*>::iterator it = rooms.begin(); it != rooms.end(); ++it) {
            Room* g = it->second;
            char pl[16];
            sprintf(pl, "%d/%d", (int)g->members.size(), maxPlayers);
            out += Z(g->name) + U32(g->id) + Z(g->app) + Z(g->owner->nick) + Z(pl) + Bytes(1, (char)(g->playing ? 1 : 0));
        }
        Send(c, LONGSUCC, "", out);
        Send(c, MOTDLINE, "Server", Z("Test server: welcome " + c->nick));
        for (size_t i = 0; i < users.size(); i++) if (users[i] != c) Send(users[i], USERJOIN, c->nick, U16(c->uid) + U32(0) + Bytes(1, (char)c->conset));
        Log("login", c->nick, c->conset);
    } else if (op == PARTCHAT) {
        Broadcast(Logged(), PARTCHAT, c->nick, payload);
    } else if (op == GAMEMAKE) {
        size_t p = 0;
        Bytes name = CStr(payload, p);
        Room* room = new Room;
        room->id = nextRoom++;
        room->name = name;
        room->app = c->app;
        room->owner = c;
        room->members.push_back(c);
        rooms[room->id] = room;
        c->room = room;
        Broadcast(Logged(), GAMEMAKE, c->nick, Z(name) + Z(c->app) + U32(room->id));
        Send(c, GAMRJOIN, "", U32(room->id) + Z(c->nick) + U32(0) + U16(c->uid) + Bytes(1, (char)c->conset));
        RoomStatus(room);
        Log("room", name, room->id);
    } else if (op == GAMRJOIN) {
        std::map<unsigned, Room*>::iterator it = rooms.find(R32(payload, 0));
        if (it == rooms.end() || it->second->playing || c->room || (int)it->second->members.size() >= maxPlayers) return;
        Room* room = it->second;
        Bytes out = U32((unsigned long)room->members.size());
        for (size_t i = 0; i < room->members.size(); i++) out += Z(room->members[i]->nick) + U32(0) + U16(room->members[i]->uid) + Bytes(1, (char)room->members[i]->conset);
        room->members.push_back(c);
        c->room = room;
        Send(c, GAMRSLST, "", out);
        Broadcast(room->members, GAMRJOIN, "", U32(room->id) + Z(c->nick) + U32(0) + U16(c->uid) + Bytes(1, (char)c->conset));
        RoomStatus(room);
        Log("join", c->nick, (int)room->members.size());
    } else if (op == GAMRKICK) {
        Room* room = c->room;
        if (!room || room->owner != c) return;
        unsigned id = R16(payload, 0);
        for (size_t i = 0; i < room->members.size(); i++) if (room->members[i]->uid == id && room->members[i] != c) {
            Client* k = room->members[i];
            Broadcast(room->members, GAMRLEAV, k->nick, U16(k->uid));
            room->members.erase(room->members.begin() + i);
            k->room = NULL;
            k->player = 0;
            RoomStatus(room);
            Log("kick", k->nick);
            break;
        }
    } else if (op == GAMEBEGN) {
        Room* room = c->room;
        if (!room || room->owner != c || room->playing) return;
        room->playing = true;
        int n = (int)room->members.size();
        for (int i = 0; i < n; i++) {
            Client* m = room->members[i];
            m->player = i + 1;
            m->queue.clear();
            m->ready = false;
            m->dropped = false;
            Send(m, GAMEBEGN, "", U16(delayVal) + Bytes(1, (char)(i + 1)) + Bytes(1, (char)n));
        }
        RoomStatus(room);
        Log("start", room->name, n);
    } else if (op == GAMRSRDY) {
        Room* room = c->room;
        if (!room || !room->playing) return;
        c->ready = true;
        bool all = true;
        for (size_t i = 0; i < room->members.size(); i++) if (!room->members[i]->ready) all = false;
        if (all) { Broadcast(room->members, GAMRSRDY); Log("all ready"); }
    } else if (op == GAMEDATA) {
        Room* room = c->room;
        if (!room || !room->playing || c->dropped) return;
        unsigned size = R16(payload, 0);
        c->queue.push_back(payload.substr(2, size));
        Relay(room);
    } else if (op == GAMECHAT) {
        if (c->room) Broadcast(c->room->members, GAMECHAT, c->nick, payload);
    } else if (op == GAMRDROP) {
        Drop(c);
    } else if (op == GAMRLEAV) {
        Leave(c);
    } else if (op == USERPONG || op == TMOUTRST) {
    } else if (op == USERLEAV) {
        Leave(c);
        c->logged_in = false;
        Bytes msg = payload.size() > 2 ? payload.substr(2) : Bytes(1, '\0');
        Broadcast(Logged(), USERLEAV, c->nick, U16(c->uid) + msg);
        Log("quit", c->nick);
        clients.erase(Key(c->addr));
        delete c;
    }
}

static void Datagram(const Bytes& data, const sockaddr_in& addr)
{
    Client* client;
    std::map<unsigned __int64, Client*>::iterator it = clients.find(Key(addr));
    if (it == clients.end()) {
        client = new Client;
        client->addr = addr;
        client->uid = nextUid++;
        clients[Key(addr)] = client;
    } else client = it->second;
    if (data.empty()) return;
    size_t count = (unsigned char)data[0], pos = 1;
    for (size_t i = 0; i < count; i++) {
        if (pos + 4 > data.size()) break;
        unsigned serial = R16(data, pos), size = R16(data, pos + 2);
        pos += 4;
        Bytes body = data.substr(pos, size);
        pos += size;
        if (((serial - client->next_in) & 0xFFFF) < 256) client->pending[serial] = body;
    }
    Key(addr);
    unsigned __int64 k = Key(addr);
    for (;;) {
        std::map<unsigned, Bytes>::iterator p = client->pending.find(client->next_in);
        if (p == client->pending.end()) break;
        Bytes body = p->second;
        client->pending.erase(p);
        client->next_in = (client->next_in + 1) & 0xFFFF;
        bool quit = body.size() && (unsigned char)body[0] == USERLEAV;
        if (body.size() > 1) Instruction(client, body);
        if (quit) break;   // client freed
    }
    (void)k;
}

int main(int argc, char** argv)
{
    int port = argc > 1 ? atoi(argv[1]) : 27888;
    delayVal = argc > 2 ? atoi(argv[2]) : 1;
    maxPlayers = argc > 3 ? atoi(argv[3]) : 8;
    WSADATA wd;
    WSAStartup(MAKEWORD(1, 1), &wd);
    hello = socket(AF_INET, SOCK_DGRAM, 0);
    game = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((u_short)port);
    if (bind(hello, (sockaddr*)&a, sizeof(a)) != 0) { printf("cannot bind %d\n", port); return 1; }
    a.sin_port = 0;
    bind(game, (sockaddr*)&a, sizeof(a));
    int len = sizeof(a);
    getsockname(game, (sockaddr*)&a, &len);
    gamePort = ntohs(a.sin_port);
    printf("[server] listening on %d, game port %d, delay %d\n", port, gamePort, delayVal);
    fflush(stdout);
    DWORD lastPing = GetTickCount();
    for (;;) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(hello, &fds);
        FD_SET(game, &fds);
        timeval tv = { 0, 200000 };
        if (select(0, &fds, NULL, NULL, &tv) > 0) {
            for (int s = 0; s < 2; s++) {
                SOCKET sk = s ? game : hello;
                if (!FD_ISSET(sk, &fds)) continue;
                char buf[65536];
                sockaddr_in from;
                int fl = sizeof(from);
                int n = recvfrom(sk, buf, sizeof(buf), 0, (sockaddr*)&from, &fl);
                if (n < 0) continue;
                Bytes d(buf, n);
                if (sk == hello) {
                    if (d.compare(0, 9, "HELLO0.83") == 0) { char r[32]; sprintf(r, "HELLOD00D%d", gamePort); sendto(hello, r, (int)strlen(r) + 1, 0, (sockaddr*)&from, sizeof(from)); }
                    else if (d.compare(0, 4, "PING") == 0) sendto(hello, "PONG", 5, 0, (sockaddr*)&from, sizeof(from));
                } else Datagram(d, from);
            }
        }
        if (GetTickCount() - lastPing > 5000) {
            lastPing = GetTickCount();
            std::vector<Client*> l = Logged();
            for (size_t i = 0; i < l.size(); i++) Send(l[i], SERVPING, "", Bytes());
        }
    }
}
