// Settings, favorites, master list (HTTP), server ping. Copyright (C) 2026 VirtuaNES-K contributors, GPL-2.0-or-later.
// The master list format is the one of FCEUXK kaillera/directory.cpp (Kaillera Reborn server_list.php).
#include "kapp.h"

namespace kc {

Settings gSet;

static std::string IniPath() { return ModulePath(".ini"); }

static std::string GetIni(const char* section, const char* key, const char* def)
{
    char buf[1024];
    buf[0] = 0;
    GetPrivateProfileStringA(section, key, def, buf, sizeof(buf), IniPath().c_str());
    return buf;
}

static int GetIniInt(const char* section, const char* key, int def)
{
    return (int)GetPrivateProfileIntA(section, key, def, IniPath().c_str());
}

static void PutIni(const char* section, const char* key, const std::string& v)
{
    WritePrivateProfileStringA(section, key, v.c_str(), IniPath().c_str());
}

void LoadSettings()
{
    gSet.nick = Trunc(GetIni("Settings", "Nick", "Player"), 31);
    if (gSet.nick.empty()) gSet.nick = "Player";
    gSet.conn = GetIniInt("Settings", "Connection", 2);
    if (gSet.conn < 1 || gSet.conn > 6) gSet.conn = 2;
    gSet.lastServer = GetIni("Settings", "LastServer", "127.0.0.1:27888");
    gSet.masterUrl = GetIni("Settings", "MasterUrl", "http://kaillerareborn.2manygames.fr/server_list.php");
    gSet.p2pHost = GetIniInt("P2P", "Host", 1) != 0;
    gSet.p2pPort = GetIniInt("P2P", "Port", KDEFAULT_PORT);
    if (gSet.p2pPort < 1 || gSet.p2pPort > 65535) gSet.p2pPort = KDEFAULT_PORT;
    gSet.p2pAddr = GetIni("P2P", "Address", "");
    SetDebug(GetIniInt("Settings", "Debug", 0) != 0);
}

void SaveSettings()
{
    PutIni("Settings", "Nick", gSet.nick);
    PutIni("Settings", "Connection", Itoa(gSet.conn));
    PutIni("Settings", "LastServer", gSet.lastServer);
    PutIni("Settings", "MasterUrl", gSet.masterUrl);
    PutIni("P2P", "Host", gSet.p2pHost ? "1" : "0");
    PutIni("P2P", "Port", Itoa(gSet.p2pPort));
    PutIni("P2P", "Address", gSet.p2pAddr);
}

std::vector<ServerEntry> LoadFavorites()
{
    std::vector<ServerEntry> out;
    int n = GetIniInt("Favorites", "Count", -1);
    if (n < 0) {
        ServerEntry e;
        e.name = "Local server";
        e.host = "127.0.0.1";
        e.fav = true;
        out.push_back(e);
        return out;
    }
    for (int i = 0; i < n && i < 200; i++) {
        std::string v = GetIni("Favorites", ("Fav" + Itoa(i)).c_str(), "");
        size_t bar = v.find('|');
        if (bar == std::string::npos) continue;
        ServerEntry e;
        e.name = v.substr(0, bar);
        if (!ParseAddr(v.substr(bar + 1), e.host, e.port, KDEFAULT_PORT)) continue;
        e.fav = true;
        out.push_back(e);
    }
    return out;
}

void SaveFavorites(const std::vector<ServerEntry>& list)
{
    int n = 0;
    for (size_t i = 0; i < list.size(); i++) {
        if (!list[i].fav) continue;
        std::string name = list[i].name;
        for (size_t k = 0; k < name.size(); k++) if (name[k] == '|' || name[k] == '\r' || name[k] == '\n') name[k] = ' ';
        PutIni("Favorites", ("Fav" + Itoa(n)).c_str(), name + "|" + list[i].host + ":" + Itoa(list[i].port));
        n++;
    }
    PutIni("Favorites", "Count", Itoa(n));
}

std::vector<ServerEntry> ParseMasterList(const std::string& body)
{
    // "server name" line, then "host:port;users;games;version;location"
    std::vector<ServerEntry> out;
    std::string server;
    size_t pos = 0;
    while (pos < body.size() && out.size() < 500) {
        size_t e = body.find('\n', pos);
        if (e == std::string::npos) e = body.size();
        std::string line = body.substr(pos, e - pos);
        pos = e + 1;
        while (!line.empty() && (line[line.size() - 1] == '\r' || line[line.size() - 1] == ' ')) line.erase(line.size() - 1);
        if (line.empty()) continue;
        std::vector<std::string> f;
        size_t p = 0;
        for (;;) {
            size_t s = line.find(';', p);
            f.push_back(line.substr(p, s == std::string::npos ? std::string::npos : s - p));
            if (s == std::string::npos) break;
            p = s + 1;
        }
        ServerEntry en;
        if (f.size() >= 5 && !server.empty() && f[0].find(':') != std::string::npos &&
            ParseAddr(f[0], en.host, en.port, KDEFAULT_PORT)) {
            en.name = server;
            en.users = f[1];
            en.games = f[2];
            en.version = f[3];
            en.location = f[4];
            out.push_back(en);
            server.erase();
        } else {
            server = Trunc(line, 60);
        }
    }
    return out;
}

// ---- HTTP -----------------------------------------------------------------------------------
HttpGet::HttpGet() : s(INVALID_SOCKET), state(0), redirects(0), port(80), t0(0) {}
HttpGet::~HttpGet() { Cancel(); }

void HttpGet::Cancel()
{
    if (s != INVALID_SOCKET) closesocket(s);
    s = INVALID_SOCKET;
    state = 0;
}

bool HttpGet::Open(const std::string& url, std::string& err)
{
    if (url.compare(0, 8, "https://") == 0) {
        err = "HTTPS is not supported here. Set MasterUrl in the INI to an http:// address.";
        return false;
    }
    if (url.compare(0, 7, "http://") != 0) { err = "The master list address must start with http://."; return false; }
    std::string rest = url.substr(7);
    size_t slash = rest.find('/');
    std::string hp = rest.substr(0, slash);
    path = slash == std::string::npos ? "/" : rest.substr(slash);
    if (!ParseAddr(hp, host, port, 80)) { err = "Bad master list address."; return false; }
    sockaddr_in a;
    if (!Resolve(host, port, &a)) { err = "Cannot resolve " + host + "."; return false; }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) { err = "Cannot open a TCP socket."; return false; }
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    if (connect(s, (sockaddr*)&a, sizeof(a)) != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
        closesocket(s);
        s = INVALID_SOCKET;
        err = "Cannot connect to " + host + ".";
        return false;
    }
    raw.erase();
    state = 1;
    return true;
}

bool HttpGet::Start(const std::string& url, std::string& err)
{
    Cancel();
    redirects = 0;
    body.erase();
    error.erase();
    t0 = Now();
    return Open(url, err);
}

void HttpGet::Finish()
{
    Cancel();
    size_t hdrEnd = raw.find("\r\n\r\n");
    if (raw.compare(0, 5, "HTTP/") != 0 || hdrEnd == std::string::npos) { error = "Unexpected answer from the master server."; state = -1; return; }
    int code = atoi(raw.substr(9, 3).c_str());
    std::string head = raw.substr(0, hdrEnd);
    if (code >= 300 && code < 400) {
        std::string lower = head;
        for (size_t i = 0; i < lower.size(); i++) lower[i] = (char)tolower((unsigned char)lower[i]);
        size_t l = lower.find("\nlocation:");
        if (l == std::string::npos || ++redirects > 3) { error = "Redirect without a usable Location."; state = -1; return; }
        size_t e = head.find('\r', l + 1);
        std::string loc = head.substr(l + 10, e == std::string::npos ? std::string::npos : e - l - 10);
        while (!loc.empty() && loc[0] == ' ') loc.erase(0, 1);
        if (!loc.empty() && loc[0] == '/') loc = "http://" + host + (port != 80 ? ":" + Itoa(port) : "") + loc;
        std::string err;
        t0 = Now();
        if (!Open(loc, err)) { error = err; state = -1; }
        return;
    }
    if (code != 200) { error = "The master server answered " + Itoa(code) + "."; state = -1; return; }
    body = raw.substr(hdrEnd + 4);
    state = -2;   // done
}

int HttpGet::Poll()
{
    if (state == 0) return error.empty() ? 1 : -1;
    if (state == -1) { state = 0; return -1; }
    if (state == -2) { state = 0; return 1; }
    if (Since(t0) > 20000) { Cancel(); error = "The master server did not answer."; return -1; }
    if (state == 1) {
        fd_set w, x;
        FD_ZERO(&w); FD_ZERO(&x);
        FD_SET(s, &w); FD_SET(s, &x);
        timeval tv = { 0, 0 };
        int r = select(0, NULL, &w, &x, &tv);
        if (r > 0) {
            if (FD_ISSET(s, &x) && !FD_ISSET(s, &w)) { Cancel(); error = "Cannot connect to " + host + "."; return -1; }
            std::string req = "GET " + path + " HTTP/1.0\r\nHost: " + host + "\r\nUser-Agent: kailleraclient-w32s/1.0\r\nAccept: */*\r\nConnection: close\r\n\r\n";
            if (send(s, req.data(), (int)req.size(), 0) == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK) {
                Cancel(); error = "Cannot send to " + host + "."; return -1;
            }
            state = 2;
        }
        return 0;
    }
    for (int k = 0; k < 32; k++) {
        char buf[2048];
        int n = recv(s, buf, sizeof(buf), 0);
        if (n > 0) {
            raw.append(buf, n);
            if (raw.size() > 512 * 1024) { Cancel(); error = "The master list is too large."; return -1; }
        } else if (n == 0 || WSAGetLastError() != WSAEWOULDBLOCK) {
            Finish();
            if (state == -1) { state = 0; return -1; }
            if (state == -2) { state = 0; return 1; }
            return 0;   // redirected
        } else {
            break;
        }
    }
    return 0;
}

// ---- ping ---------------------------------------------------------------------------------------
bool Pinger::Start(const std::vector<ServerEntry>& list)
{
    probes.clear();
    if (!sock.Open(0)) return false;
    active = true;
    t0 = Now();
    for (size_t i = 0; i < list.size() && i < 200; i++) {
        Probe p;
        p.host = list[i].host;
        p.port = list[i].port;
        p.sent = Now();
        p.ms = -1;
        p.done = false;
        if (!Resolve(p.host, p.port, &p.addr)) { p.ms = -2; p.done = true; }
        else {
            static const char ping[] = "PING";
            sock.SendTo(p.addr, ping, sizeof(ping));
        }
        probes.push_back(p);
    }
    return true;
}

bool Pinger::Poll()
{
    if (!active) return false;
    bool changed = false;
    for (int k = 0; k < 100; k++) {
        char buf[64];
        sockaddr_in from;
        int n = sock.RecvFrom(buf, sizeof(buf), &from);
        if (n <= 0) break;
        if (n < 4 || memcmp(buf, "PONG", 4) != 0) continue;
        for (size_t i = 0; i < probes.size(); i++)
            if (!probes[i].done && SameAddr(probes[i].addr, from)) {
                probes[i].ms = Since(probes[i].sent);
                probes[i].done = true;
                changed = true;
            }
    }
    bool all = true;
    for (size_t i = 0; i < probes.size(); i++) {
        if (!probes[i].done && Since(probes[i].sent) > 2500) { probes[i].ms = -2; probes[i].done = true; changed = true; }
        if (!probes[i].done) all = false;
    }
    if (all) { active = false; sock.Close(); }
    return changed;
}

} // namespace kc
