// Dialog user interface: servers, lobby, room, peer-to-peer, game picker.
// Copyright (C) 2026 VirtuaNES-K contributors. GPL-2.0-or-later. See kcommon.h for the license notice.
//
// One top-level dialog (page) is visible at a time and the page follows the connection state
// (see Wanted()). Every window is at most 190 x 126 dialog units, so it fits a 320x240 screen,
// and re-lays out its controls when resized. Everything runs on the thread that called
// kailleraSelectServerDialog: a 25 ms WM_TIMER of a hidden controller window polls the sockets.
#include "kapp.h"
#include "kresource.h"

namespace kc {
namespace {

enum { PG_SERVER, PG_LOBBY, PG_ROOM, PG_P2P, PG_N };
enum { A_X = 1, A_Y = 2, A_W = 4, A_H = 8, A_HY = 16, A_HH = 32 };

struct Anch { int id, f; };
struct CtlPos { int id, f; RECT r; };
struct Lay {
    int cw, ch, minW, minH;
    std::vector<CtlPos> c;
    Lay() : cw(0), ch(0), minW(0), minH(0) {}
};

HWND hCtl = NULL;
HWND hPage[PG_N];
Lay lay[PG_N];
std::string sig[8];                 // last contents of the lists, by slot
int curPage = -1;
bool running = false, inTick = false, pendingStart = false, p2pSetup = false, showUsers = false;
int modalDepth = 0, startPlayer = 0, startPlayers = 0;
std::string startGame, statusText, shownStatus[PG_N], p2pGame;
std::vector<ServerEntry> gList;
HttpGet http;
Pinger pinger;
DWORD peerStartedAt = 0;
Lay pickLay;
std::vector<std::string> lowerGames;
std::string pickResult;

const Anch aServer[] = {
    { IDC_LBL1, A_X }, { IDC_CONN, A_X }, { IDC_SRVLIST, A_W | A_H }, { IDC_LBL2, A_Y }, { IDC_ADDR, A_Y | A_W },
    { IDC_ADDFAV, A_X | A_Y }, { IDC_DELFAV, A_X | A_Y }, { IDOK, A_Y }, { IDC_PING, A_Y }, { IDC_MASTER, A_Y },
    { IDC_P2P, A_Y }, { IDCANCEL, A_X | A_Y }, { IDC_STATUS, A_Y | A_W }, { 0, 0 } };
const Anch aLobby[] = {
    { IDC_ROOMS, A_W | A_HH }, { IDC_USERS, A_W | A_HH }, { IDC_LOG, A_W | A_HY | A_HH }, { IDC_INPUT, A_Y | A_W },
    { IDOK, A_X | A_Y }, { IDC_CREATE, A_Y }, { IDC_JOIN, A_Y }, { IDC_SWITCH, A_Y }, { IDC_LEAVE, A_X | A_Y },
    { IDC_STATUS, A_Y | A_W }, { 0, 0 } };
const Anch aRoom[] = {
    { IDC_TITLE, A_W }, { IDC_PLAYERS, A_W | A_HH }, { IDC_LOG, A_W | A_HY | A_HH }, { IDC_INPUT, A_Y | A_W },
    { IDOK, A_X | A_Y }, { IDC_START, A_Y }, { IDC_DROP, A_Y }, { IDC_KICK, A_Y }, { IDC_LEAVE, A_X | A_Y },
    { IDC_STATUS, A_Y | A_W }, { 0, 0 } };
const Anch aP2P[] = {
    { IDC_ADDR, A_W }, { IDC_GAMENAME, A_W }, { IDC_PICKGAME, A_X }, { IDC_STATUS, A_W | A_H },
    { IDOK, A_Y }, { IDCANCEL, A_X | A_Y }, { 0, 0 } };
const Anch aPick[] = {
    { IDC_FILTER, A_W }, { IDC_GAMES, A_W | A_H }, { IDC_COUNT, A_Y }, { IDOK, A_X | A_Y }, { IDCANCEL, A_X | A_Y }, { 0, 0 } };

// column widths in percent of the list width (the last column takes the rest)
const int cSrv[] = { 36, 30, 12, 22, 0 };
const int cRooms[] = { 36, 8, 12, 18, 26, 0 };
const int cUsers[] = { 40, 12, 14, 34, 0 };
const int cPlayers[] = { 44, 14, 42, 0 };

const char* const kConnNames[] = { "LAN", "Excellent", "Good", "Average", "Low", "Bad" };

std::string GetText(HWND dlg, int id)
{
    char buf[512];
    buf[0] = 0;
    GetDlgItemText(dlg, id, buf, sizeof(buf));
    return buf;
}

std::string Trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) b--;
    return s.substr(a, b - a);
}

std::string ConnName(int c) { return c >= 1 && c <= 6 ? kConnNames[c - 1] : "?"; }

void Warn(HWND dlg, const std::string& text)
{
    modalDepth++;
    MessageBox(dlg, text.c_str(), "Kaillera", MB_OK | MB_ICONINFORMATION);
    modalDepth--;
}

// ---- layout -------------------------------------------------------------------------------------
void LayCapture(HWND dlg, Lay& L, const Anch* a)
{
    RECT rc;
    GetClientRect(dlg, &rc);
    L.cw = rc.right;
    L.ch = rc.bottom;
    GetWindowRect(dlg, &rc);
    L.minW = rc.right - rc.left;
    L.minH = rc.bottom - rc.top;
    L.c.clear();
    for (; a->id; a++) {
        HWND h = GetDlgItem(dlg, a->id);
        if (!h) continue;
        CtlPos p;
        p.id = a->id;
        p.f = a->f;
        GetWindowRect(h, &rc);
        POINT tl = { rc.left, rc.top }, br = { rc.right, rc.bottom };
        ScreenToClient(dlg, &tl);
        ScreenToClient(dlg, &br);
        p.r.left = tl.x; p.r.top = tl.y; p.r.right = br.x; p.r.bottom = br.y;
        L.c.push_back(p);
    }
}

void LayApply(HWND dlg, const Lay& L)
{
    RECT rc;
    GetClientRect(dlg, &rc);
    int dx = rc.right - L.cw, dy = rc.bottom - L.ch;
    for (size_t i = 0; i < L.c.size(); i++) {
        const CtlPos& p = L.c[i];
        int x = p.r.left, y = p.r.top, w = p.r.right - p.r.left, h = p.r.bottom - p.r.top;
        if (p.f & A_X) x += dx;
        if (p.f & A_Y) y += dy;
        if (p.f & A_W) w += dx;
        if (p.f & A_H) h += dy;
        if (p.f & A_HY) y += dy / 2;
        if (p.f & A_HH) h += dy / 2;
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        HWND c = GetDlgItem(dlg, p.id);
        if (c) MoveWindow(c, x, y, w, h, TRUE);
    }
}

void Place(HWND win, HWND prev)
{
    RECT r;
    GetWindowRect(win, &r);
    int w = r.right - r.left, h = r.bottom - r.top;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (w > sw) w = sw;
    if (h > sh) h = sh;
    int x, y;
    if (prev) {
        RECT p;
        GetWindowRect(prev, &p);
        x = p.left;
        y = p.top;
    } else {
        x = (sw - w) / 2;
        y = (sh - h) / 2;
    }
    if (x + w > sw) x = sw - w;
    if (y + h > sh) y = sh - h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    SetWindowPos(win, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

// ---- owner-drawn multi-column lists --------------------------------------------------------------
const int* ColsFor(int id)
{
    switch (id) {
    case IDC_SRVLIST: return cSrv;
    case IDC_ROOMS: return cRooms;
    case IDC_USERS: return cUsers;
    case IDC_PLAYERS: return cPlayers;
    }
    return NULL;
}

void DrawListItem(const DRAWITEMSTRUCT* d)
{
    const int* cols = ColsFor(d->CtlID);
    if (!cols || d->itemID == (UINT)-1) return;
    char text[512];
    text[0] = 0;
    if (SendMessage(d->hwndItem, LB_GETTEXTLEN, d->itemID, 0) < (LRESULT)sizeof(text))
        SendMessage(d->hwndItem, LB_GETTEXT, d->itemID, (LPARAM)text);
    bool sel = (d->itemState & ODS_SELECTED) != 0;
    HDC dc = d->hDC;
    RECT rc = d->rcItem;
    SetBkColor(dc, GetSysColor(sel ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    SetTextColor(dc, GetSysColor(sel ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    ExtTextOut(dc, rc.left, rc.top, ETO_OPAQUE, &rc, "", 0, NULL);
    int width = rc.right - rc.left, pct = 0, k = 0;
    const char* p = text;
    for (;;) {
        const char* tab = strchr(p, '\t');
        int len = tab ? (int)(tab - p) : (int)strlen(p);
        int x0 = rc.left + width * pct / 100;
        int c = cols[k];
        int x1 = (c && tab) ? rc.left + width * (pct + c) / 100 : rc.right;
        RECT clip = { x0, rc.top, x1 - 2, rc.bottom };
        if (clip.right > clip.left)
            ExtTextOut(dc, x0 + 2, rc.top, ETO_CLIPPED, &clip, p, len, NULL);
        if (!tab) break;
        pct += c;
        k++;
        p = tab + 1;
        if (!cols[k - 1]) break;
    }
    if (d->itemState & ODS_FOCUS) DrawFocusRect(dc, &rc);
}

void FixItemHeight(HWND lb)
{
    HDC dc = GetDC(lb);
    HFONT f = (HFONT)SendMessage(lb, WM_GETFONT, 0, 0);
    HGDIOBJ old = f ? SelectObject(dc, f) : NULL;
    TEXTMETRIC tm;
    GetTextMetrics(dc, &tm);
    if (old) SelectObject(dc, old);
    ReleaseDC(lb, dc);
    SendMessage(lb, LB_SETITEMHEIGHT, 0, tm.tmHeight + 1);
}

// Replaces the rows of a list when `rows` differ from the last call; keeps the selected item data.
void FillList(HWND dlg, int id, int slot, const std::vector<std::string>& rows, const std::vector<long>& data)
{
    std::string s;
    for (size_t i = 0; i < rows.size(); i++) { s += rows[i]; s += '\n'; }
    for (size_t i = 0; i < data.size(); i++) { char b[16]; sprintf(b, "%ld,", data[i]); s += b; }
    if (s == sig[slot]) return;
    sig[slot] = s;
    HWND lb = GetDlgItem(dlg, id);
    int cur = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
    long selData = cur >= 0 ? (long)SendMessage(lb, LB_GETITEMDATA, cur, 0) : -1;
    int top = (int)SendMessage(lb, LB_GETTOPINDEX, 0, 0);
    SendMessage(lb, WM_SETREDRAW, FALSE, 0);
    SendMessage(lb, LB_RESETCONTENT, 0, 0);
    int newSel = -1;
    for (size_t i = 0; i < rows.size(); i++) {
        int ix = (int)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)rows[i].c_str());
        long dv = i < data.size() ? data[i] : (long)i;
        SendMessage(lb, LB_SETITEMDATA, ix, dv);
        if (cur >= 0 && dv == selData) newSel = ix;
    }
    if (newSel >= 0) SendMessage(lb, LB_SETCURSEL, newSel, 0);
    if (top > 0 && top < (int)rows.size()) SendMessage(lb, LB_SETTOPINDEX, top, 0);
    SendMessage(lb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lb, NULL, TRUE);
}

long SelData(HWND dlg, int id)
{
    HWND lb = GetDlgItem(dlg, id);
    int cur = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
    if (cur < 0) return -1;
    return (long)SendMessage(lb, LB_GETITEMDATA, cur, 0);
}

void SetTextIfChanged(HWND dlg, int id, const std::string& t)
{
    HWND h = GetDlgItem(dlg, id);
    if (!h) return;
    char cur[512];
    cur[0] = 0;
    GetWindowText(h, cur, sizeof(cur));
    if (t != cur) SetWindowText(h, t.c_str());
}

void ShowLog(HWND dlg, const std::string& log)
{
    HWND e = GetDlgItem(dlg, IDC_LOG);
    SetWindowText(e, log.c_str());
    int n = GetWindowTextLength(e);
    SendMessage(e, EM_SETSEL, n, n);
    SendMessage(e, EM_SCROLLCARET, 0, 0);
}

void EnableCtl(HWND dlg, int id, bool on)
{
    HWND h = GetDlgItem(dlg, id);
    if (h && (IsWindowEnabled(h) != 0) != on) EnableWindow(h, on);
}

void SetStatus(const std::string& t) { statusText = t; }

// ---- state -> page ----------------------------------------------------------------------------------
int Wanted()
{
    if (g.srv) {
        if (g.srv->userStat >= 3) return PG_ROOM;
        if (g.srv->userStat == 2) return PG_LOBBY;
        return PG_SERVER;
    }
    if (g.peer) return (g.peer->host || g.peer->connected) ? PG_ROOM : PG_P2P;
    return p2pSetup ? PG_P2P : PG_SERVER;
}

void DropServer(const char* quit)
{
    if (g.srv) {
        g.srv->Disconnect(quit);
        delete g.srv;
        g.srv = NULL;
    }
    g.lobbyLog.erase();
    g.roomLog.erase();
    g.lobbyLogDirty = g.roomLogDirty = true;
    showUsers = false;
}

void DropPeer()
{
    if (g.peer) {
        g.peer->Disconnect();
        delete g.peer;
        g.peer = NULL;
    }
    g.roomLog.erase();
    g.roomLogDirty = true;
}

void RefreshPage(int pg);

HWND EnsurePage(int pg);

void ShowPage(int pg)
{
    if (pg == curPage && hPage[pg] && IsWindowVisible(hPage[pg])) return;
    HWND prev = (curPage >= 0 && curPage != pg) ? hPage[curPage] : NULL;
    HWND next = EnsurePage(pg);
    if (!next) return;
    if (prev) Place(next, prev);
    ShowWindow(next, SW_SHOW);
    if (prev) ShowWindow(prev, SW_HIDE);
    for (int i = 0; i < PG_N; i++)
        if (i != pg && hPage[i] && IsWindowVisible(hPage[i])) ShowWindow(hPage[i], SW_HIDE);
    curPage = pg;
    for (int i = 0; i < 8; i++) sig[i].erase();
    g.lobbyLogDirty = g.roomLogDirty = true;
    SetActiveWindow(next);
    RefreshPage(pg);
}

void SyncPage()
{
    if (modalDepth || g.inGameCb) return;
    int w = Wanted();
    if (w != curPage || !hPage[w] || !IsWindowVisible(hPage[w])) ShowPage(w);
}

// ---- refreshing the pages ------------------------------------------------------------------------------
std::string PingText(int ms)
{
    if (ms == -1) return "";
    if (ms == -2) return "n/a";
    return Itoa(ms) + " ms";
}

void RefreshServer(HWND dlg)
{
    std::vector<std::string> rows;
    std::vector<long> data;
    for (size_t i = 0; i < gList.size(); i++) {
        const ServerEntry& e = gList[i];
        std::string users = e.users.empty() ? "" : e.users + "/" + e.games;
        rows.push_back((e.fav ? "* " : "") + e.name + "\t" + e.host + ":" + Itoa(e.port) + "\t" + PingText(e.ping) + "\t" + users);
        data.push_back((long)i);
    }
    FillList(dlg, IDC_SRVLIST, 0, rows, data);
    SetTextIfChanged(dlg, IDOK, g.srv ? "Cancel" : "Connect");
    SetTextIfChanged(dlg, IDC_MASTER, http.Busy() ? "Stop" : "List");
    EnableCtl(dlg, IDC_P2P, !g.srv);
}

std::string RoomStatus(int s) { return s == 0 ? "Waiting" : s == 1 ? "Playing" : s == 2 ? "Netsync" : "?"; }
std::string UserStatus(int s) { return s == 0 ? "Playing" : s == 1 ? "Idle" : "Busy"; }

void RefreshLobby(HWND dlg)
{
    if (!g.srv) return;
    KServer& s = *g.srv;
    std::vector<std::string> rows;
    std::vector<long> data;
    for (size_t i = 0; i < s.rooms.size(); i++) {
        const KRoom& r = s.rooms[i];
        rows.push_back(r.name + "\t" + r.count + "\t" + RoomStatus(r.status) + "\t" + r.owner + "\t" + r.emu);
        data.push_back((long)r.id);
    }
    FillList(dlg, IDC_ROOMS, 1, rows, data);
    rows.clear();
    data.clear();
    for (size_t i = 0; i < s.users.size(); i++) {
        const KUser& u = s.users[i];
        rows.push_back(u.name + "\t" + Itoa(u.ping) + "\t" + UserStatus(u.status) + "\t" + ConnName(u.conn));
        data.push_back((long)u.id);
    }
    FillList(dlg, IDC_USERS, 2, rows, data);
    ShowWindow(GetDlgItem(dlg, IDC_ROOMS), showUsers ? SW_HIDE : SW_SHOW);
    ShowWindow(GetDlgItem(dlg, IDC_USERS), showUsers ? SW_SHOW : SW_HIDE);
    SetTextIfChanged(dlg, IDC_SWITCH, showUsers ? "Rooms" : "Users");
    EnableCtl(dlg, IDC_JOIN, !showUsers);
    if (g.lobbyLogDirty) { g.lobbyLogDirty = false; ShowLog(dlg, g.lobbyLog); }
    std::string cap = "Kaillera - " + (s.serverName.empty() ? s.host : s.serverName) + " - " + s.nick;
    char cur[256];
    GetWindowText(dlg, cur, sizeof(cur));
    if (cap != cur) SetWindowText(dlg, cap.c_str());
}

void RefreshRoom(HWND dlg)
{
    std::vector<std::string> rows;
    std::vector<long> data;
    std::string title;
    bool canStart = false, canKick = false, canDrop = false;
    std::string startLabel = "Start";
    if (g.srv) {
        KServer& s = *g.srv;
        title = "Game: " + s.roomName + (s.owner ? "  (you are the owner)" : "");
        std::string ownerName;
        for (size_t i = 0; i < s.rooms.size(); i++) if (s.rooms[i].id == s.roomId) ownerName = s.rooms[i].owner;
        for (size_t i = 0; i < s.players.size(); i++) {
            const KPlayer& p = s.players[i];
            rows.push_back(p.name + (p.name == ownerName ? " *" : "") + "\t" + Itoa(p.ping) + "\t" + ConnName(p.conn));
            data.push_back((long)p.id);
        }
        canStart = s.owner;
        canKick = s.owner;
        canDrop = true;
    } else if (g.peer) {
        KPeer& p = *g.peer;
        std::string me = p.nick, other = p.peerName;
        if (p.connected) title = "Game: " + p.game; else title = p.host ? "Waiting for a player on UDP port " + Itoa(p.port) + "..." : "Connecting...";
        std::string a = p.host ? me : other, b = p.host ? other : me;
        bool ra = p.host ? p.userReady : p.peerReady, rb = p.host ? p.peerReady : p.userReady;
        rows.push_back(a + " (1)\t" + (p.host || p.ping < 0 ? std::string() : Itoa(p.ping)) + "\t" + (ra ? "Ready" : "Not ready"));
        data.push_back(1);
        if (p.connected) { rows.push_back(b + " (2)\t\t" + (rb ? "Ready" : "Not ready")); data.push_back(2); }
        canStart = p.connected && !p.game.empty();
        startLabel = p.userReady ? "Not ready" : "Ready";
    }
    FillList(dlg, IDC_PLAYERS, 3, rows, data);
    SetTextIfChanged(dlg, IDC_TITLE, title);
    SetTextIfChanged(dlg, IDC_START, startLabel);
    EnableCtl(dlg, IDC_START, canStart);
    EnableCtl(dlg, IDC_KICK, canKick);
    EnableCtl(dlg, IDC_DROP, canDrop);
    if (g.roomLogDirty) { g.roomLogDirty = false; ShowLog(dlg, g.roomLog); }
    std::string cap = g.srv ? "Kaillera - Room - " + g.srv->nick : "Kaillera - Peer to peer";
    char cur[256];
    GetWindowText(dlg, cur, sizeof(cur));
    if (cap != cur) SetWindowText(dlg, cap.c_str());
}

void RefreshP2P(HWND dlg)
{
    bool host = IsDlgButtonChecked(dlg, IDC_P2PHOST) != 0;
    bool busy = g.peer != NULL;
    EnableCtl(dlg, IDC_P2PHOST, !busy);
    EnableCtl(dlg, IDC_P2PJOIN, !busy);
    EnableCtl(dlg, IDC_ADDR, !host && !busy);
    EnableCtl(dlg, IDC_HOSTLBL, !host);
    EnableCtl(dlg, IDC_P2PPORT, host && !busy);
    EnableCtl(dlg, IDC_PICKGAME, host && !busy);
    EnableCtl(dlg, IDC_NICK, !busy);
    SetTextIfChanged(dlg, IDC_GAMENAME, host ? p2pGame : "(chosen by the host)");
    SetTextIfChanged(dlg, IDOK, busy ? "Cancel" : (host ? "Host" : "Join"));
}

void RefreshPage(int pg)
{
    HWND dlg = hPage[pg];
    if (!dlg) return;
    switch (pg) {
    case PG_SERVER: RefreshServer(dlg); break;
    case PG_LOBBY: RefreshLobby(dlg); break;
    case PG_ROOM: RefreshRoom(dlg); break;
    case PG_P2P: RefreshP2P(dlg); break;
    }
    if (shownStatus[pg] != statusText) {
        shownStatus[pg] = statusText;
        SetTextIfChanged(dlg, IDC_STATUS, statusText);
    }
}

// ---- actions ------------------------------------------------------------------------------------------------
std::string SelectedAddr(const ServerEntry& e) { return e.host + ":" + Itoa(e.port); }

void DoConnect(HWND dlg)
{
    if (g.srv) {
        DropServer("Cancelled");
        SetStatus("Cancelled.");
        return;
    }
    std::string nick = Trunc(Trim(GetText(dlg, IDC_NICK)), 31);
    if (nick.empty()) { Warn(dlg, "Enter a nickname."); return; }
    std::string host;
    int port;
    if (!ParseAddr(GetText(dlg, IDC_ADDR), host, port, KDEFAULT_PORT)) { Warn(dlg, "Enter the server as host or host:port."); return; }
    int conn = (int)SendDlgItemMessage(dlg, IDC_CONN, CB_GETCURSEL, 0, 0) + 1;
    if (conn < 1 || conn > 6) conn = 2;
    gSet.nick = nick;
    gSet.conn = conn;
    gSet.lastServer = host + ":" + Itoa(port);
    SaveSettings();
    g.srv = new KServer;
    std::string err;
    if (!g.srv->Connect(host, port, g.appName, nick, conn, err)) {
        delete g.srv;
        g.srv = NULL;
        SetStatus(err);
        return;
    }
    for (size_t i = 0; i < gList.size(); i++)
        if (gList[i].host == host && gList[i].port == port) g.srv->serverName = gList[i].name;
    g.lobbyLog.erase();
    g.lobbyLogDirty = true;
    SetStatus("Connecting to " + host + ":" + Itoa(port) + "...");
}

void DoAddFav(HWND dlg)
{
    ServerEntry e;
    if (!ParseAddr(GetText(dlg, IDC_ADDR), e.host, e.port, KDEFAULT_PORT)) { Warn(dlg, "Enter the server as host or host:port."); return; }
    for (size_t i = 0; i < gList.size(); i++)
        if (gList[i].host == e.host && gList[i].port == e.port) {
            if (!gList[i].fav) { gList[i].fav = true; SaveFavorites(gList); }
            return;
        }
    e.name = e.host + ":" + Itoa(e.port);
    e.fav = true;
    gList.insert(gList.begin(), e);
    SaveFavorites(gList);
    SetStatus("Added to the favorites.");
}

void DoDelFav(HWND dlg)
{
    long i = SelData(dlg, IDC_SRVLIST);
    if (i < 0 || i >= (long)gList.size()) return;
    gList.erase(gList.begin() + i);
    SaveFavorites(gList);
}

void DoPing(HWND dlg)
{
    (void)dlg;
    if (gList.empty()) return;
    for (size_t i = 0; i < gList.size(); i++) gList[i].ping = -1;
    if (pinger.Start(gList)) SetStatus("Pinging " + Itoa((int)gList.size()) + " servers...");
}

void DoMaster(HWND dlg)
{
    if (http.Busy()) {
        http.Cancel();
        SetStatus("Cancelled.");
        return;
    }
    std::string err;
    if (!http.Start(gSet.masterUrl, err)) { SetStatus(err); return; }
    (void)dlg;
    SetStatus("Fetching the server list...");
}

void MergeMaster(const std::vector<ServerEntry>& found)
{
    for (size_t i = 0; i < gList.size();) {
        if (!gList[i].fav) gList.erase(gList.begin() + i); else i++;
    }
    for (size_t i = 0; i < found.size(); i++) {
        bool dup = false;
        for (size_t k = 0; k < gList.size(); k++)
            if (gList[k].host == found[i].host && gList[k].port == found[i].port) { dup = true; break; }
        if (!dup) gList.push_back(found[i]);
    }
}

bool PickGame(HWND owner, std::string& out);

void DoCreate(HWND dlg)
{
    if (!g.srv || g.srv->userStat != 2) return;
    if (g.games.empty()) { Warn(dlg, "The application did not provide any game."); return; }
    std::string game;
    if (!PickGame(dlg, game)) return;
    g.srv->CreateGame(game);
    SetStatus("Creating " + game + "...");
}

void DoJoin(HWND dlg)
{
    if (!g.srv || g.srv->userStat != 2) return;
    long id = SelData(dlg, IDC_ROOMS);
    if (id < 0) { SetStatus("Select a room first."); return; }
    for (size_t i = 0; i < g.srv->rooms.size(); i++) {
        const KRoom& r = g.srv->rooms[i];
        if ((long)r.id != id) continue;
        if (r.emu != g.appName) { SetStatus("This room uses another emulator: " + r.emu); return; }
        if (!HasGame(r.name)) { SetStatus("This game is not in your game list."); return; }
        if (r.status != 0) { SetStatus("The game already started."); return; }
        g.roomLog.erase();
        g.roomLogDirty = true;
        g.srv->JoinGame(r.id, r.name);
        SetStatus("Joining " + r.name + "...");
        return;
    }
}

void DoSend(HWND dlg, bool room)
{
    std::string t = Trim(GetText(dlg, IDC_INPUT));
    SetDlgItemText(dlg, IDC_INPUT, "");
    if (t.empty()) return;
    if (g.srv) { if (room) g.srv->GameChat(t); else g.srv->Chat(t); }
    else if (g.peer && room) g.peer->SendChat(t);
}

void DoStartRoom()
{
    if (g.srv) {
        if (g.srv->owner) { g.srv->StartGame(); SetStatus("Starting the game..."); }
    } else if (g.peer) {
        if (!g.peer->userReady && !HasGame(g.peer->game)) { SetStatus("This game is not in your game list."); return; }
        g.peer->SetReady(!g.peer->userReady);
    }
}

void DoKick(HWND dlg)
{
    long id = SelData(dlg, IDC_PLAYERS);
    if (!g.srv || !g.srv->owner || id < 0) return;
    for (size_t i = 0; i < g.srv->players.size(); i++)
        if (g.srv->players[i].id == id) { g.srv->Kick((int)id); SetStatus("Kicking " + g.srv->players[i].name + "..."); }
}

void DoP2PStart(HWND dlg)
{
    if (g.peer) {
        DropPeer();
        SetStatus("Cancelled.");
        return;
    }
    bool host = IsDlgButtonChecked(dlg, IDC_P2PHOST) != 0;
    std::string nick = Trunc(Trim(GetText(dlg, IDC_NICK)), 31);
    if (nick.empty()) { Warn(dlg, "Enter a nickname."); return; }
    gSet.nick = nick;
    gSet.p2pHost = host;
    std::string err;
    if (host) {
        int port = atoi(GetText(dlg, IDC_P2PPORT).c_str());
        if (port < 1 || port > 65535) { Warn(dlg, "Enter a UDP port between 1 and 65535."); return; }
        if (!HasGame(p2pGame)) { Warn(dlg, "Choose the game to host first."); return; }
        gSet.p2pPort = port;
        SaveSettings();
        g.peer = new KPeer;
        if (!g.peer->Start(true, port, g.appName, p2pGame, nick, err)) { delete g.peer; g.peer = NULL; SetStatus(err); return; }
        g.roomLog.erase();
        g.roomLogDirty = true;
        SetStatus("Waiting for a player on UDP port " + Itoa(g.peer->port) + ".");
    } else {
        std::string h;
        int port;
        if (!ParseAddr(GetText(dlg, IDC_ADDR), h, port, KDEFAULT_PORT)) { Warn(dlg, "Enter the host as address or address:port."); return; }
        gSet.p2pAddr = h + ":" + Itoa(port);
        SaveSettings();
        g.peer = new KPeer;
        if (!g.peer->Start(false, 0, g.appName, "", nick, err) || !g.peer->ConnectTo(h, port, err)) {
            delete g.peer;
            g.peer = NULL;
            SetStatus(err);
            return;
        }
        g.roomLog.erase();
        g.roomLogDirty = true;
        peerStartedAt = Now();
        SetStatus("Connecting to " + h + ":" + Itoa(port) + "...");
    }
}

void DoClosePage(int pg)
{
    switch (pg) {
    case PG_SERVER:
        running = false;
        break;
    case PG_LOBBY:
        DropServer("Leaving");
        SetStatus("Disconnected.");
        break;
    case PG_ROOM:
        if (g.srv) { g.srv->LeaveGame(); SetStatus("Left the room."); }
        else if (g.peer) { DropPeer(); p2pSetup = true; SetStatus("Left the game."); }
        break;
    case PG_P2P:
        DropPeer();
        p2pSetup = false;
        SetStatus("");
        break;
    }
}

// ---- game picker (modal) -----------------------------------------------------------------------------------------
static const int kPickMax = 2000;

void PickFill(HWND dlg)
{
    std::string f = GetText(dlg, IDC_FILTER);
    for (size_t i = 0; i < f.size(); i++) f[i] = (char)tolower((unsigned char)f[i]);
    std::vector<std::string> words;
    size_t p = 0;
    while (p < f.size()) {
        while (p < f.size() && f[p] == ' ') p++;
        size_t e = p;
        while (e < f.size() && f[e] != ' ') e++;
        if (e > p) words.push_back(f.substr(p, e - p));
        p = e;
    }
    HWND lb = GetDlgItem(dlg, IDC_GAMES);
    SendMessage(lb, WM_SETREDRAW, FALSE, 0);
    SendMessage(lb, LB_RESETCONTENT, 0, 0);
    int shown = 0, total = 0;
    for (size_t i = 0; i < g.games.size(); i++) {
        bool ok = true;
        for (size_t w = 0; w < words.size() && ok; w++) ok = lowerGames[i].find(words[w]) != std::string::npos;
        if (!ok) continue;
        total++;
        if (shown < kPickMax) {
            int ix = (int)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)g.games[i].c_str());
            SendMessage(lb, LB_SETITEMDATA, ix, (LPARAM)i);
            shown++;
        }
    }
    if (shown) SendMessage(lb, LB_SETCURSEL, 0, 0);
    SendMessage(lb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lb, NULL, TRUE);
    std::string c = total == shown ? Itoa(total) + " games" : "first " + Itoa(shown) + " of " + Itoa(total) + ": type more";
    SetDlgItemText(dlg, IDC_COUNT, c.c_str());
    EnableCtl(dlg, IDOK, shown > 0);
}

BOOL CALLBACK PickProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_INITDIALOG: {
        LayCapture(h, pickLay, aPick);
        Place(h, GetParent(h));
        SendDlgItemMessage(h, IDC_FILTER, EM_LIMITTEXT, 100, 0);
        PickFill(h);
        return TRUE;
    }
    case WM_SIZE:
        if (w != SIZE_MINIMIZED) LayApply(h, pickLay);
        return TRUE;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)l;
        mm->ptMinTrackSize.x = pickLay.minW;
        mm->ptMinTrackSize.y = pickLay.minH;
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_FILTER:
            if (HIWORD(w) == EN_CHANGE) PickFill(h);
            return TRUE;
        case IDC_GAMES:
            if (HIWORD(w) != LBN_DBLCLK) return TRUE;
            // fall through
        case IDOK: {
            HWND lb = GetDlgItem(h, IDC_GAMES);
            int cur = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
            if (cur < 0) return TRUE;
            size_t gi = (size_t)SendMessage(lb, LB_GETITEMDATA, cur, 0);
            if (gi < g.games.size()) pickResult = g.games[gi];
            EndDialog(h, 1);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(h, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

bool PickGame(HWND owner, std::string& out)
{
    lowerGames.clear();
    for (size_t i = 0; i < g.games.size(); i++) {
        std::string s = g.games[i];
        for (size_t k = 0; k < s.size(); k++) s[k] = (char)tolower((unsigned char)s[k]);
        lowerGames.push_back(s);
    }
    pickResult.erase();
    modalDepth++;
    int r = DialogBox(g.hInst, MAKEINTRESOURCE(IDD_PICK), owner, PickProc);
    modalDepth--;
    lowerGames.clear();
    if (r != 1 || pickResult.empty()) return false;
    out = pickResult;
    return true;
}

// ---- page procedure ------------------------------------------------------------------------------------------------------------------
void InitPage(int pg, HWND h)
{
    static const int lists[PG_N][2] = { { IDC_SRVLIST, 0 }, { IDC_ROOMS, IDC_USERS }, { IDC_PLAYERS, 0 }, { 0, 0 } };
    for (int i = 0; i < 2; i++) if (lists[pg][i]) FixItemHeight(GetDlgItem(h, lists[pg][i]));
    switch (pg) {
    case PG_SERVER:
        LayCapture(h, lay[pg], aServer);
        SetDlgItemText(h, IDC_NICK, gSet.nick.c_str());
        SendDlgItemMessage(h, IDC_NICK, EM_LIMITTEXT, 31, 0);
        for (int i = 0; i < 6; i++) SendDlgItemMessage(h, IDC_CONN, CB_ADDSTRING, 0, (LPARAM)kConnNames[i]);
        SendDlgItemMessage(h, IDC_CONN, CB_SETCURSEL, gSet.conn - 1, 0);
        SetDlgItemText(h, IDC_ADDR, gSet.lastServer.c_str());
        SendDlgItemMessage(h, IDC_ADDR, EM_LIMITTEXT, 200, 0);
        break;
    case PG_LOBBY:
        LayCapture(h, lay[pg], aLobby);
        SendDlgItemMessage(h, IDC_INPUT, EM_LIMITTEXT, 200, 0);
        ShowWindow(GetDlgItem(h, IDC_USERS), SW_HIDE);
        break;
    case PG_ROOM:
        LayCapture(h, lay[pg], aRoom);
        SendDlgItemMessage(h, IDC_INPUT, EM_LIMITTEXT, 200, 0);
        break;
    case PG_P2P:
        LayCapture(h, lay[pg], aP2P);
        SetDlgItemText(h, IDC_NICK, gSet.nick.c_str());
        SendDlgItemMessage(h, IDC_NICK, EM_LIMITTEXT, 31, 0);
        SetDlgItemInt(h, IDC_P2PPORT, gSet.p2pPort, FALSE);
        SetDlgItemText(h, IDC_ADDR, gSet.p2pAddr.c_str());
        CheckRadioButton(h, IDC_P2PHOST, IDC_P2PJOIN, gSet.p2pHost ? IDC_P2PHOST : IDC_P2PJOIN);
        break;
    }
}

void OnCommand(int pg, HWND h, int id, int code)
{
    // Edit and combo box notifications (EN_CHANGE from SetWindowText...) do not change the state.
    if (id == IDC_LOG || id == IDC_INPUT || id == IDC_NICK || id == IDC_ADDR || id == IDC_P2PPORT || id == IDC_CONN ||
        id == IDC_STATUS || id == IDC_TITLE || id == IDC_GAMENAME)
        return;
    switch (pg) {
    case PG_SERVER:
        switch (id) {
        case IDOK: DoConnect(h); break;
        case IDCANCEL: DoClosePage(pg); break;
        case IDC_ADDFAV: DoAddFav(h); break;
        case IDC_DELFAV: DoDelFav(h); break;
        case IDC_PING: DoPing(h); break;
        case IDC_MASTER: DoMaster(h); break;
        case IDC_P2P: p2pSetup = true; break;
        case IDC_SRVLIST:
            if (code == LBN_SELCHANGE || code == LBN_DBLCLK) {
                long i = SelData(h, IDC_SRVLIST);
                if (i >= 0 && i < (long)gList.size()) SetDlgItemText(h, IDC_ADDR, SelectedAddr(gList[i]).c_str());
                if (code == LBN_DBLCLK) DoConnect(h);
            }
            break;
        }
        break;
    case PG_LOBBY:
        switch (id) {
        case IDOK: DoSend(h, false); break;
        case IDC_CREATE: DoCreate(h); break;
        case IDC_JOIN: DoJoin(h); break;
        case IDC_SWITCH: showUsers = !showUsers; break;
        case IDC_LEAVE: DoClosePage(pg); break;
        case IDC_ROOMS: if (code == LBN_DBLCLK) DoJoin(h); break;
        }
        break;
    case PG_ROOM:
        switch (id) {
        case IDOK: DoSend(h, true); break;
        case IDC_START: DoStartRoom(); break;
        case IDC_DROP: if (g.srv) g.srv->Drop(); break;
        case IDC_KICK: DoKick(h); break;
        case IDC_LEAVE: DoClosePage(pg); break;
        }
        break;
    case PG_P2P:
        switch (id) {
        case IDOK: DoP2PStart(h); break;
        case IDCANCEL: DoClosePage(pg); break;
        case IDC_PICKGAME: {
            std::string game;
            if (PickGame(h, game)) p2pGame = game;
            break;
        }
        case IDC_P2PHOST:
        case IDC_P2PJOIN:
            break;
        }
        break;
    }
    RefreshPage(pg);
}

BOOL PageProcInner(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    int pg = msg == WM_INITDIALOG ? (int)l : (int)GetWindowLong(h, GWL_USERDATA);
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowLong(h, GWL_USERDATA, pg);
        hPage[pg] = h;
        InitPage(pg, h);
        return TRUE;
    case WM_SIZE:
        if (w != SIZE_MINIMIZED && pg >= 0 && pg < PG_N) LayApply(h, lay[pg]);
        return TRUE;
    case WM_GETMINMAXINFO:
        if (pg >= 0 && pg < PG_N && lay[pg].minW) {
            MINMAXINFO* mm = (MINMAXINFO*)l;
            mm->ptMinTrackSize.x = lay[pg].minW;
            mm->ptMinTrackSize.y = lay[pg].minH;
        }
        return 0;
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT*)l)->itemHeight = 13;
        return TRUE;
    case WM_DRAWITEM:
        DrawListItem((const DRAWITEMSTRUCT*)l);
        return TRUE;
    case WM_COMMAND:
        OnCommand(pg, h, LOWORD(w), HIWORD(w));
        return TRUE;
    case WM_CLOSE:
        DoClosePage(pg);
        RefreshPage(pg);
        return TRUE;
    }
    return FALSE;
}

LONG KExc(EXCEPTION_POINTERS* p)
{
    Log("EXCEPTION %lx at %p (module base %p)", p->ExceptionRecord->ExceptionCode, p->ExceptionRecord->ExceptionAddress, (void*)g.hInst);
    return EXCEPTION_EXECUTE_HANDLER;
}

BOOL CALLBACK PageProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    __try {
        return PageProcInner(h, msg, w, l);
    } __except (KExc(GetExceptionInformation())) {
    }
    return FALSE;
}

HWND EnsurePage(int pg)
{
    if (hPage[pg]) return hPage[pg];
    static const int ids[PG_N] = { IDD_SERVER, IDD_LOBBY, IDD_ROOM, IDD_P2P };
    HWND h = CreateDialogParam(g.hInst, MAKEINTRESOURCE(ids[pg]), g.parent, PageProc, pg);
    if (h) Place(h, NULL);
    return h;
}

// ---- events and the 25 ms tick ----------------------------------------------------------------------------------------------------------------
void ProcessEvents()
{
    EventQueue local;
    bool fromSrv = g.srv != NULL;
    if (g.srv) { DeliverGameEvents(g.srv->events); local.swap(g.srv->events); }
    else if (g.peer) { DeliverGameEvents(g.peer->events); local.swap(g.peer->events); }
    for (size_t i = 0; i < local.size(); i++) {
        const Event& e = local[i];
        switch (e.type) {
        case EV_STATUS:
        case EV_ERROR: SetStatus(e.a); break;
        case EV_CHAT:
            if (e.b.compare(0, 2, "\r\n") != 0) AddLog(g.lobbyLog, g.lobbyLogDirty, e.a + ": " + e.b);
            break;
        case EV_MOTD: AddLog(g.lobbyLog, g.lobbyLogDirty, e.a + ": " + e.b); break;
        case EV_INFO:
            if (e.x) AddLog(g.roomLog, g.roomLogDirty, e.a); else AddLog(g.lobbyLog, g.lobbyLogDirty, e.a);
            break;
        case EV_LOGGEDIN: SetStatus("Logged in."); break;
        case EV_JOINED:
            g.roomLog.erase();
            g.roomLogDirty = true;
            SetStatus("In room: " + e.a);
            break;
        case EV_LEFT:
            g.roomLog.erase();
            g.roomLogDirty = true;
            if (!e.a.empty()) SetStatus(e.a);
            break;
        case EV_BEGIN:
            pendingStart = true;
            startGame = e.a;
            startPlayer = e.x;
            startPlayers = e.y;
            break;
        case EV_LOST:
            SetStatus(e.a);
            if (fromSrv && g.srv) DropServer(NULL);
            else if (!fromSrv && g.peer) { DropPeer(); p2pSetup = true; }
            return;
        default:
            break;
        }
    }
}

void MaybeStartGame()
{
    if (!pendingStart || g.inGameCb || modalDepth) return;
    pendingStart = false;
    std::string name = g.srv ? g.srv->roomName : (g.peer ? g.peer->game : std::string());
    if (!g.srv && !g.peer) return;
    if (!HasGame(name) || startPlayer < 0 || startPlayers < 1) {
        EndLocalGame();
        SetStatus("The game \"" + name + "\" is not in your game list.");
        return;
    }
    SetStatus("Game running.");
    for (int i = 0; i < PG_N; i++) if (hPage[i]) ShowWindow(hPage[i], SW_HIDE);
    curPage = -1;
    if (g.parent) EnableWindow(g.parent, TRUE);
    RunGame(name, startPlayer, startPlayers);
    if (g.parent && running) EnableWindow(g.parent, FALSE);
    if (running) {
        SetStatus("The game ended.");
        ShowPage(Wanted());
    }
}

void Tick()
{
    if (g.inModify || inTick) return;
    inTick = true;
    if (g.srv) g.srv->Poll();
    else if (g.peer) g.peer->Poll();
    ProcessEvents();
    if (g.peer && !g.peer->host && !g.peer->connected && Since(peerStartedAt) > 15000) {
        DropPeer();
        SetStatus("The host did not answer.");
    }
    if (pinger.Active() && pinger.Poll()) {
        for (size_t i = 0; i < pinger.probes.size(); i++)
            for (size_t k = 0; k < gList.size(); k++)
                if (gList[k].host == pinger.probes[i].host && gList[k].port == pinger.probes[i].port && pinger.probes[i].done)
                    gList[k].ping = pinger.probes[i].ms;
        if (!pinger.Active()) SetStatus("Ping finished.");
    }
    if (http.Busy()) {
        int r = http.Poll();
        if (r == 1) {
            std::vector<ServerEntry> found = ParseMasterList(http.body);
            MergeMaster(found);
            SetStatus(found.empty() ? "The list is empty." : Itoa((int)found.size()) + " servers in the list.");
        } else if (r < 0) {
            SetStatus(http.error);
        }
    }
    if (!modalDepth && !g.inGameCb) {
        SyncPage();
        if (curPage >= 0) RefreshPage(curPage);
    }
    inTick = false;
    MaybeStartGame();
}

LONG KExc(EXCEPTION_POINTERS* p);

LRESULT CALLBACK CtlProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_TIMER && w == 1) {
        __try {
            Tick();
        } __except (KExc(GetExceptionInformation())) {
        }
        return 0;
    }
    return DefWindowProc(h, msg, w, l);
}

} // namespace

int UiRun(HWND parent)
{
    if (!g.haveInfos) return -1;
    g.parent = parent;
    static bool registered = false;
    if (!registered) {
        WNDCLASS wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = CtlProc;
        wc.hInstance = g.hInst;
        wc.lpszClassName = "KailleraW32sCtl";
        if (!RegisterClass(&wc)) return -1;
        registered = true;
    }
    hCtl = CreateWindow("KailleraW32sCtl", "", WS_POPUP, 0, 0, 0, 0, parent, NULL, g.hInst, NULL);
    if (!hCtl) return -1;
    for (int i = 0; i < PG_N; i++) hPage[i] = NULL;
    curPage = -1;
    running = true;
    inTick = false;
    pendingStart = false;
    p2pSetup = false;
    statusText.erase();
    for (int i = 0; i < PG_N; i++) shownStatus[i] = "\x01";
    gList = LoadFavorites();
    if (parent) EnableWindow(parent, FALSE);
    SetTimer(hCtl, 1, 25, NULL);
    ShowPage(PG_SERVER);

    MSG m;
    while (running && GetMessage(&m, NULL, 0, 0)) {
        HWND dlg = curPage >= 0 ? hPage[curPage] : NULL;
        if (dlg && IsDialogMessage(dlg, &m)) continue;
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    if (running) {   // WM_QUIT: pass it on to the application's loop
        running = false;
        PostQuitMessage((int)m.wParam);
    }
    KillTimer(hCtl, 1);
    http.Cancel();
    DropServer("Closing");
    DropPeer();
    for (int i = 0; i < PG_N; i++) {
        if (hPage[i]) DestroyWindow(hPage[i]);
        hPage[i] = NULL;
    }
    DestroyWindow(hCtl);
    hCtl = NULL;
    if (parent) {
        EnableWindow(parent, TRUE);
        SetActiveWindow(parent);
    }
    SaveSettings();
    return 0;
}

} // namespace kc
