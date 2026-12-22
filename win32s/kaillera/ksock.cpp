// Winsock 1.1 UDP helpers, time, logging. Copyright (C) 2026 VirtuaNES-K contributors, GPL-2.0-or-later.
#include "kcommon.h"

namespace kc {

static bool g_net = false;
static int g_netRefs = 0;
static bool g_debug = false;
static int g_win32s = -1;
extern HINSTANCE g_hInst;

DWORD Now() { return timeGetTime(); }

bool IsWin32s()
{
    if (g_win32s < 0) {
        DWORD v = GetVersion();
        g_win32s = ((v & 0x80000000UL) != 0 && LOBYTE(LOWORD(v)) == 3) ? 1 : 0;
    }
    return g_win32s == 1;
}

void SetDebug(bool on) { g_debug = on; }

std::string ModulePath(const char* ext)
{
    char path[MAX_PATH + 8];
    path[0] = 0;
    GetModuleFileNameA(g_hInst, path, MAX_PATH);
    std::string p(path);
    size_t dot = p.rfind('.');
    size_t slash = p.find_last_of("\\/");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) dot = p.size();
    return p.substr(0, dot) + ext;
}

void Log(const char* fmt, ...)
{
    if (!g_debug) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    FILE* f = fopen(ModulePath(".log").c_str(), "a");
    if (f) {
        fprintf(f, "%lu %s\n", (unsigned long)Now(), buf);
        fclose(f);
    }
}

std::string Trunc(const std::string& s, size_t n) { return s.size() > n ? s.substr(0, n) : s; }

std::string Itoa(int v)
{
    char b[16];
    sprintf(b, "%d", v);
    return b;
}

bool ParseAddr(const std::string& text, std::string& host, int& port, int defport)
{
    std::string t = text;
    while (!t.empty() && (t[0] == ' ' || t[0] == '\t')) t.erase(0, 1);
    while (!t.empty() && (t[t.size() - 1] == ' ' || t[t.size() - 1] == '\t')) t.erase(t.size() - 1);
    if (t.empty() || t.find_first_of(" \t\r\n") != std::string::npos) return false;
    size_t colon = t.rfind(':');
    port = defport;
    if (colon != std::string::npos) {
        std::string ps = t.substr(colon + 1);
        if (ps.empty() || ps.size() > 5 || ps.find_first_not_of("0123456789") != std::string::npos) return false;
        port = atoi(ps.c_str());
        t = t.substr(0, colon);
    }
    if (t.empty() || t.size() > 200 || port < 1 || port > 65535) return false;
    host = t;
    return true;
}

bool NetStart()
{
    if (g_netRefs++ > 0) return g_net;
    WSADATA wd;
    g_net = WSAStartup(MAKEWORD(1, 1), &wd) == 0;
    return g_net;
}

void NetStop()
{
    if (g_netRefs > 0 && --g_netRefs == 0 && g_net) {
        WSACleanup();
        g_net = false;
    }
}

UdpSock::UdpSock() : s(INVALID_SOCKET), port(0) {}
UdpSock::~UdpSock() { Close(); }

bool UdpSock::Open(int p)
{
    Close();
    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET) return false;
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)p);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (sockaddr*)&a, sizeof(a)) != 0) { Close(); return false; }
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    int buf = 65536;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, (char*)&buf, sizeof(buf));
    int len = sizeof(a);
    port = p;
    if (getsockname(s, (sockaddr*)&a, &len) == 0) port = ntohs(a.sin_port);
    return true;
}

void UdpSock::Close()
{
    if (s != INVALID_SOCKET) closesocket(s);
    s = INVALID_SOCKET;
    port = 0;
}

bool UdpSock::SendTo(const sockaddr_in& to, const void* data, int len)
{
    if (s == INVALID_SOCKET) return false;
    return sendto(s, (const char*)data, len, 0, (const sockaddr*)&to, sizeof(to)) != SOCKET_ERROR;
}

int UdpSock::RecvFrom(void* buf, int len, sockaddr_in* from)
{
    if (s == INVALID_SOCKET) return 0;
    for (int tries = 0; tries < 8; tries++) {
        sockaddr_in a;
        int al = sizeof(a);
        int n = recvfrom(s, (char*)buf, len, 0, (sockaddr*)&a, &al);
        if (n > 0) {
            if (from) *from = a;
            return n;
        }
        if (n == SOCKET_ERROR && WSAGetLastError() == WSAECONNRESET) continue;   // ICMP unreachable of an earlier send
        break;
    }
    return 0;
}

bool UdpSock::WaitReadable(int ms)
{
    if (s == INVALID_SOCKET) return false;
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(s, &fds);
    timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return select(0, &fds, NULL, NULL, &tv) > 0;
}

bool Resolve(const std::string& host, int port, sockaddr_in* out)
{
    memset(out, 0, sizeof(*out));
    out->sin_family = AF_INET;
    out->sin_port = htons((u_short)port);
    unsigned long ip = inet_addr(host.c_str());
    if (ip == INADDR_NONE) {
        hostent* h = gethostbyname(host.c_str());
        if (!h || h->h_addrtype != AF_INET || !h->h_addr_list || !h->h_addr_list[0]) return false;
        memcpy(&out->sin_addr, h->h_addr_list[0], 4);
    } else {
        out->sin_addr.s_addr = ip;
    }
    return true;
}

bool SameAddr(const sockaddr_in& a, const sockaddr_in& b)
{
    return a.sin_port == b.sin_port && a.sin_addr.s_addr == b.sin_addr.s_addr;
}

void Idle(UdpSock* sock)
{
    if (IsWin32s()) {
        MSG m;
        PeekMessage(&m, NULL, 0, 0, PM_NOREMOVE);   // Windows 3.1 switches tasks inside PeekMessage
    } else if (sock && sock->IsOpen()) {
        sock->WaitReadable(1);
    } else {
        Sleep(1);
    }
}

void Push(EventQueue& q, int type, const std::string& a, const std::string& b, int x, int y)
{
    Event e;
    e.type = type;
    e.a = a;
    e.b = b;
    e.x = x;
    e.y = y;
    q.push_back(e);
}

} // namespace kc
