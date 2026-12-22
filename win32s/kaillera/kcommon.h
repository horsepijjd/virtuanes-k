// Kaillera client for Win32s / NT 3.1 / Windows 95 and later (single-threaded, polled).
// Copyright (C) 2026 VirtuaNES-K contributors. GPL-2.0-or-later.
//
// Derived from the FCEUXK Kaillera client (GPL-2.0-or-later), which in turn ports Open Kaillera n02
// (MIT, (c) 2007 Moosehead / n02 authors; see LICENSE-n02.txt in this folder). The server wire format
// follows Kaillera 0.83/0.86 as in n02 kcore; the peer-to-peer format follows n02 v0.18.
#ifndef KCOMMON_H
#define KCOMMON_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock.h>
#include <mmsystem.h>
#include <string>
#include <vector>
#include <deque>
#include <map>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>

#if defined(_MSC_VER) && _MSC_VER < 1300
#define for if (0) {} else for   /* VC6: standard for-scope */
#endif

namespace kc {

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

inline int Min(int a, int b) { return a < b ? a : b; }
inline int Max(int a, int b) { return a > b ? a : b; }

DWORD Now();                                  // milliseconds (timeGetTime)
inline int Since(DWORD t) { return (int)(Now() - t); }
bool IsWin32s();
void Log(const char* fmt, ...);               // appends to kailleraclient.log when Debug=1
void SetDebug(bool on);
std::string ModulePath(const char* ext);      // <dll dir>\kailleraclient<ext>
std::string Trunc(const std::string& s, size_t n);
std::string Itoa(int v);
bool ParseAddr(const std::string& text, std::string& host, int& port, int defport);

// ---- UDP socket (nonblocking) -------------------------------------------------------------
bool NetStart();
void NetStop();

class UdpSock {
public:
    UdpSock();
    ~UdpSock();
    bool Open(int port);                      // 0 = any port
    void Close();
    bool IsOpen() const { return s != INVALID_SOCKET; }
    int Port() const { return port; }
    SOCKET Handle() const { return s; }
    bool SendTo(const sockaddr_in& to, const void* data, int len);
    int RecvFrom(void* buf, int len, sockaddr_in* from);   // >0 bytes, 0 = nothing waiting
    bool WaitReadable(int ms);
private:
    SOCKET s;
    int port;
    UdpSock(const UdpSock&);
    UdpSock& operator=(const UdpSock&);
};

bool Resolve(const std::string& host, int port, sockaddr_in* out);
bool SameAddr(const sockaddr_in& a, const sockaddr_in& b);

// Gives other tasks time while a call waits for the network: Win32s (cooperative) yields through
// PeekMessage, other systems wait on the socket for a millisecond.
void Idle(UdpSock* sock);

// ---- events from the protocol cores to the UI/API layer -----------------------------------
enum EventType {
    EV_STATUS,      // a = text for the status line
    EV_ERROR,       // a = text (connection failed etc.)
    EV_CHAT,        // a = nick, b = text (lobby)
    EV_GCHAT,       // a = nick, b = text (room / in-game)
    EV_MOTD,        // a = nick, b = text
    EV_INFO,        // a = text line for the lobby log
    EV_LOGGEDIN,    // lobby is available
    EV_JOINED,      // entered a room (created or joined)
    EV_LEFT,        // left the room (a = reason)
    EV_BEGIN,       // x = player number, y = number of players
    EV_DROPPED,     // a = nick, x = player number (clientDroppedCallback)
    EV_ENDED,       // the local game ended
    EV_LOST,        // a = reason: the connection is gone
    EV_PEER         // peer-to-peer state changed (guest connected, game name, ready...)
};

struct Event {
    int type;
    std::string a, b;
    int x, y;
    Event() : type(0), x(0), y(0) {}
};

typedef std::deque<Event> EventQueue;
void Push(EventQueue& q, int type, const std::string& a = "", const std::string& b = "", int x = 0, int y = 0);

} // namespace kc

#endif
