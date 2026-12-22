// kailleraclient.dll API (0.84) for Win32s / NT 3.1 / Windows 95 and later.
// Copyright (C) 2026 VirtuaNES-K contributors. GPL-2.0-or-later. See kcommon.h for the license notice.
#include "kapp.h"

namespace kc {

HINSTANCE g_hInst = NULL;
App g;

BOOL WINAPI DllMainImpl(HINSTANCE h, DWORD reason)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_hInst = h;
        g.hInst = h;
    }
    return TRUE;
}

bool HasGame(const std::string& name)
{
    return !name.empty() && g.gameSet.find(name) != g.gameSet.end();
}

void AddLog(std::string& log, bool& dirty, const std::string& line)
{
    log += line;
    log += "\r\n";
    if (log.size() > 24000) {
        size_t cut = log.find("\r\n", log.size() - 16000);
        log.erase(0, cut == std::string::npos ? log.size() - 16000 : cut + 2);
    }
    dirty = true;
}

void DeliverGameEvents(EventQueue& q)
{
    for (size_t i = 0; i < q.size();) {
        const Event& e = q[i];
        if (e.type != EV_GCHAT && e.type != EV_DROPPED) { i++; continue; }
        Event ev = e;
        q.erase(q.begin() + i);
        if (ev.type == EV_GCHAT) {
            // Lines starting with CR LF are data escapes of the sync layer, not chat for people.
            if (ev.b.compare(0, 2, "\r\n") != 0) {
                AddLog(g.roomLog, g.roomLogDirty, ev.a + ": " + ev.b);
                if (g.gameActive && g.info.chatReceivedCallback) {
                    std::vector<char> a(ev.a.begin(), ev.a.end()), b(ev.b.begin(), ev.b.end());
                    a.push_back(0);
                    b.push_back(0);
                    g.info.chatReceivedCallback(&a[0], &b[0]);
                }
            }
        } else {
            AddLog(g.roomLog, g.roomLogDirty, "* " + ev.a + " dropped (player " + Itoa(ev.x) + ")");
            if (g.gameActive && g.info.clientDroppedCallback) {
                std::vector<char> a(ev.a.begin(), ev.a.end());
                a.push_back(0);
                g.info.clientDroppedCallback(&a[0], ev.x);
            }
        }
    }
}

void EndLocalGame()
{
    if (g.srv) g.srv->Drop();
    if (g.peer) g.peer->DropGame();
    g.gameActive = false;
}

} // namespace kc

using namespace kc;

extern "C" {

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID)
{
    return DllMainImpl(h, reason);
}

int WINAPI kailleraGetVersion(char* version)
{
    if (!version) return -1;
    strcpy(version, KVERSION);
    return 0;
}

int WINAPI kailleraInit()
{
    if (g.initialized) return 0;
    if (!NetStart()) return -1;
    LoadSettings();
    g.initialized = true;
    return 0;
}

int WINAPI kailleraShutdown()
{
    if (g.srv) { g.srv->Disconnect("Application exiting"); delete g.srv; g.srv = NULL; }
    if (g.peer) { g.peer->Disconnect(); delete g.peer; g.peer = NULL; }
    if (g.initialized) {
        g.initialized = false;
        NetStop();
    }
    return 0;
}

int WINAPI kailleraSetInfos(kailleraInfos* infos)
{
    if (!infos) return -1;
    g.info = *infos;
    g.haveInfos = true;
    g.appName = infos->appName ? Trunc(infos->appName, 127) : std::string("Application");
    g.games.clear();
    g.gameSet.clear();
    for (const char* p = infos->gameList; p && *p && g.games.size() < 100000; p += strlen(p) + 1) {
        std::string n = Trunc(p, 127);
        if (g.gameSet.find(n) == g.gameSet.end()) {
            g.gameSet[n] = 1;
            g.games.push_back(n);
        }
    }
    return 0;
}

int WINAPI kailleraSelectServerDialog(HWND parent)
{
    if (!g.initialized && kailleraInit() != 0) return -1;
    return UiRun(parent);
}

int WINAPI kailleraModifyPlayValues(void* values, int size)
{
    if (!values || size < 1 || size > 32 || !g.gameActive) return -1;
    unsigned char buf[32 * 8];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, values, size);
    g.inModify++;
    int r = -1;
    EventQueue* q = NULL;
    if (g.srv) { r = g.srv->Modify(buf, size); q = &g.srv->events; }
    else if (g.peer) { r = g.peer->Modify(buf, size); q = &g.peer->events; }
    if (q) DeliverGameEvents(*q);
    g.inModify--;
    if (r < 0 || r > size * 8 || (r > 0 && r % size != 0)) {
        if (g.gameActive) EndLocalGame();
        return -1;
    }
    if (!g.gameActive) return -1;
    memcpy(values, buf, r);
    return r;
}

int WINAPI kailleraChatSend(char* text)
{
    if (!text || !*text) return -1;
    if (g.srv && g.srv->userStat >= 3) g.srv->GameChat(text);
    else if (g.peer) g.peer->SendChat(text);
    else return -1;
    return 0;
}

int WINAPI kailleraEndGame()
{
    EndLocalGame();
    return 0;
}

} // extern "C"

namespace kc {

int RunGame(const std::string& game, int player, int players)
{
    std::vector<char> name(game.begin(), game.end());
    name.push_back(0);
    g.gameActive = true;
    g.inGameCb = true;
    int r = 0;
    if (g.info.gameCallback) r = g.info.gameCallback(&name[0], player, players);
    g.inGameCb = false;
    if (g.gameActive) EndLocalGame();   // the application returned without ending the game
    return r;
}

} // namespace kc
