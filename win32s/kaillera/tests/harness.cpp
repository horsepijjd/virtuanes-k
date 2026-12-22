// Test harness for kailleraclient.dll: a fake emulator (parent window, gameCallback running a frame loop that
// pumps messages and calls kailleraModifyPlayValues) plus a UI automation thread that drives the dialogs with
// window messages (set text, click) and saves screenshots. Runs on a modern Windows host only.
// Copyright (C) 2026 VirtuaNES-K contributors. GPL-2.0-or-later.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include "../kresource.h"
#if _MSC_VER < 1300
#define for if (0) {} else for
#endif

struct kailleraInfos {
    char* appName;
    char* gameList;
    int (WINAPI* gameCallback)(char*, int, int);
    void (WINAPI* chatReceivedCallback)(char*, char*);
    void (WINAPI* clientDroppedCallback)(char*, int);
    void (WINAPI* moreInfosCallback)(char*);
};

typedef int (WINAPI* PFN0)();
typedef int (WINAPI* PFNV)(char*);
typedef int (WINAPI* PFNI)(kailleraInfos*);
typedef int (WINAPI* PFNH)(HWND);
typedef int (WINAPI* PFNM)(void*, int);

static PFNV pGetVersion; static PFN0 pInit, pShutdown, pEnd; static PFNI pSetInfos; static PFNH pSelect;
static PFNM pModify; static PFNV pChat;

// options
static std::string optDll = "kailleraclient.dll", optMode = "server", optRole = "create", optAddr = "127.0.0.1:27888";
static std::string optNick = "Tester", optGame = "Test Game", optChat, optShots, optApp = "VirtuaNES-K w32s test";
static int optConn = 2, optPlayers = 2, optFrames = 600, optSize = 5, optStrict = 1, optBurst = 0, optW = 0, optH = 0;
static int optPort = 27888, optGames = 3000, optLeave = 1, optSkip = 0;
static std::string optKvirt;
static DWORD uiThread;
static LONG done = 0, gameStarted = 0;
static HWND hMain;

// results
static int nonzero, zeros, errors, chatRecv, dropRecv, shots;

static void Fail(const char* what, int a = 0)
{
    printf("ERROR: %s %d\n", what, a);
    fflush(stdout);
    errors++;
}

// ---- screenshots ------------------------------------------------------------------------------------
static void Shot(HWND h, const char* name)
{
    RECT r;
    GetWindowRect(h, &r);
    int w = r.right - r.left, hh = r.bottom - r.top;
    printf("WINDOW %s: %d x %d at %d,%d\n", name, w, hh, r.left, r.top);
    if (w > 320 || hh > 240) { printf("ERROR: window %s does not fit 320x240\n", name); errors++; }
    if (optShots.empty()) return;
    HDC sd = GetDC(NULL), md = CreateCompatibleDC(sd);
    HBITMAP bm = CreateCompatibleBitmap(sd, w, hh);
    HGDIOBJ old = SelectObject(md, bm);
    typedef BOOL(WINAPI * PW)(HWND, HDC, UINT);
    PW pw = (PW)GetProcAddress(GetModuleHandleA("user32.dll"), "PrintWindow");
    if (!pw || !pw(h, md, 0)) BitBlt(md, 0, 0, w, hh, sd, r.left, r.top, SRCCOPY);
    BITMAPINFOHEADER bi = { sizeof(bi), w, -hh, 1, 24, BI_RGB, 0, 0, 0, 0, 0 };
    int stride = (w * 3 + 3) & ~3;
    std::vector<unsigned char> px(stride * hh);
    GetDIBits(md, bm, 0, hh, &px[0], (BITMAPINFO*)&bi, DIB_RGB_COLORS);
    SelectObject(md, old);
    DeleteObject(bm);
    DeleteDC(md);
    ReleaseDC(NULL, sd);
    char path[MAX_PATH];
    sprintf(path, "%s\\%s.bmp", optShots.c_str(), name);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    BITMAPFILEHEADER bf = { 0x4D42, (DWORD)(sizeof(bf) + sizeof(bi) + px.size()), 0, 0, sizeof(bf) + sizeof(bi) };
    bi.biHeight = -hh;
    fwrite(&bf, sizeof(bf), 1, f);
    fwrite(&bi, sizeof(bi), 1, f);
    fwrite(&px[0], 1, px.size(), f);
    fclose(f);
    shots++;
}

// ---- automation ---------------------------------------------------------------------------------------
struct Find { int id; HWND found; };
static BOOL CALLBACK EnumFn(HWND h, LPARAM l)
{
    Find* f = (Find*)l;
    DWORD pid;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
    HWND c = GetDlgItem(h, f->id);
    if (c && IsWindowVisible(c)) { f->found = h; return FALSE; }
    return TRUE;
}

static HWND WaitPage(int ctl, int ms = 25000)
{
    DWORD t = GetTickCount();
    while ((int)(GetTickCount() - t) < ms) {
        Find f = { ctl, NULL };
        EnumWindows(EnumFn, (LPARAM)&f);
        if (f.found) return f.found;
        Sleep(30);
    }
    printf("AUTO TIMEOUT waiting for control %d\n", ctl);
    fflush(stdout);
    ExitProcess(2);
    return NULL;
}

static void Click(HWND dlg, int id)
{
    HWND b = GetDlgItem(dlg, id);
    PostMessage(dlg, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)b);
}

static void SetText(HWND dlg, int id, const char* t) { SendMessage(GetDlgItem(dlg, id), WM_SETTEXT, 0, (LPARAM)t); }

static int Count(HWND dlg, int id) { return (int)SendMessage(GetDlgItem(dlg, id), LB_GETCOUNT, 0, 0); }

static void WaitEnabled(HWND dlg, int id)
{
    DWORD t = GetTickCount();
    while (!IsWindowEnabled(GetDlgItem(dlg, id))) {
        if (GetTickCount() - t > 25000) { printf("AUTO TIMEOUT: control %d never enabled\n", id); fflush(stdout); ExitProcess(2); }
        Sleep(30);
    }
}

static void Prepare(HWND h, const char* shot)
{
    if (optW && optH) SetWindowPos(h, NULL, 0, 0, optW, optH, SWP_NOZORDER);
    Sleep(150);
    Shot(h, shot);
}

static void PickGameDialog(HWND page)
{
    DWORD t = GetTickCount();
    HWND p = NULL;
    while (!(p = FindWindowA(NULL, "Choose a game"))) {
        if (GetTickCount() - t > 10000) { printf("AUTO TIMEOUT: picker\n"); ExitProcess(2); }
        Sleep(30);
    }
    Sleep(100);
    Shot(p, "pick-all");
    std::string f = optGame;
    SendMessage(GetDlgItem(p, IDC_FILTER), WM_SETTEXT, 0, (LPARAM)f.c_str());
    Sleep(150);
    Shot(p, "pick-filtered");
    int n = Count(p, IDC_GAMES);
    printf("PICK: %d matches for '%s'\n", n, f.c_str());
    if (n < 1) { Fail("picker found no game"); }
    PostMessage(p, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), (LPARAM)GetDlgItem(p, IDOK));
    (void)page;
}

static void CloseAll()
{
    // Leave the room/lobby and close the server page: kailleraSelectServerDialog returns.
    for (int i = 0; i < 6; i++) {
        Find f = { IDC_SRVLIST, NULL };
        EnumWindows(EnumFn, (LPARAM)&f);
        if (f.found) { SendMessage(f.found, WM_CLOSE, 0, 0); return; }
        Find g = { IDC_P2PHOST, NULL };
        EnumWindows(EnumFn, (LPARAM)&g);
        if (g.found) { SendMessage(g.found, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0); Sleep(200); continue; }
        Find l = { IDC_LEAVE, NULL };
        EnumWindows(EnumFn, (LPARAM)&l);
        if (l.found) { SendMessage(l.found, WM_CLOSE, 0, 0); Sleep(200); continue; }
        Sleep(100);
    }
}

static DWORD WINAPI Automation(LPVOID)
{
    if (optMode == "server") {
        HWND srv = WaitPage(IDC_SRVLIST);
        SetText(srv, IDC_NICK, optNick.c_str());
        SetText(srv, IDC_ADDR, optAddr.c_str());
        SendMessage(GetDlgItem(srv, IDC_CONN), CB_SETCURSEL, optConn - 1, 0);
        Prepare(srv, "01-server");
        Click(srv, IDOK);
        HWND lob = WaitPage(IDC_ROOMS);
        Sleep(400);
        Prepare(lob, "02-lobby");
        if (optRole == "create") {
            Click(lob, IDC_CREATE);
            PickGameDialog(lob);
            HWND room = WaitPage(IDC_PLAYERS);
            Sleep(300);
            DWORD t = GetTickCount();
            while (Count(room, IDC_PLAYERS) < optPlayers) {
                if (GetTickCount() - t > 40000) { printf("AUTO TIMEOUT: players\n"); ExitProcess(2); }
                Sleep(50);
            }
            if (!optChat.empty()) {
                SetText(room, IDC_INPUT, "hello from the room");
                Click(room, IDOK);
            }
            Sleep(300);
            Prepare(room, "03-room-owner");
            Click(room, IDC_START);
        } else {
            DWORD t = GetTickCount();
            while (Count(lob, IDC_ROOMS) < 1) {
                if (GetTickCount() - t > 40000) { printf("AUTO TIMEOUT: no room\n"); ExitProcess(2); }
                Sleep(50);
            }
            SendMessage(GetDlgItem(lob, IDC_ROOMS), LB_SETCURSEL, 0, 0);
            Sleep(100);
            Shot(lob, "02b-lobby-room");
            Click(lob, IDC_JOIN);
            HWND room = WaitPage(IDC_PLAYERS);
            Sleep(500);
            Prepare(room, "03-room-guest");
        }
    } else {
        HWND srv = WaitPage(IDC_SRVLIST);
        Prepare(srv, "01-server");
        Click(srv, IDC_P2P);
        HWND p2p = WaitPage(IDC_P2PHOST);
        SetText(p2p, IDC_NICK, optNick.c_str());
        char port[16];
        sprintf(port, "%d", optPort);
        if (optRole == "host") {
            SendMessage(GetDlgItem(p2p, IDC_P2PHOST), BM_CLICK, 0, 0);
            SetText(p2p, IDC_P2PPORT, port);
            Click(p2p, IDC_PICKGAME);
            PickGameDialog(p2p);
            Sleep(200);
            Prepare(p2p, "02-p2p-host");
            Click(p2p, IDOK);
            HWND room = WaitPage(IDC_PLAYERS);
            DWORD t = GetTickCount();
            while (Count(room, IDC_PLAYERS) < 2) {
                if (GetTickCount() - t > 40000) { printf("AUTO TIMEOUT: guest\n"); ExitProcess(2); }
                Sleep(50);
            }
            if (!optChat.empty()) { SetText(room, IDC_INPUT, "hello from the p2p room"); Click(room, IDOK); }
            WaitEnabled(room, IDC_START);
            Sleep(300);
            Prepare(room, "03-p2p-room-host");
            Click(room, IDC_START);
        } else {
            SendMessage(GetDlgItem(p2p, IDC_P2PJOIN), BM_CLICK, 0, 0);
            SetText(p2p, IDC_ADDR, optAddr.c_str());
            Sleep(200);
            Prepare(p2p, "02-p2p-join");
            Click(p2p, IDOK);
            HWND room = WaitPage(IDC_PLAYERS);
            Sleep(1200);
            WaitEnabled(room, IDC_START);
            Prepare(room, "03-p2p-room-guest");
            Click(room, IDC_START);
        }
    }
    // wait for the game, then for its end
    DWORD t = GetTickCount();
    while (!*(volatile LONG*)&gameStarted) {
        if (GetTickCount() - t > 60000) { printf("AUTO TIMEOUT: game never started\n"); fflush(stdout); ExitProcess(2); }
        Sleep(50);
    }
    while (!*(volatile LONG*)&done) Sleep(50);
    Sleep(800);
    // After the game the dialogs come back: screenshot the room, then close everything.
    Find f = { IDC_PLAYERS, NULL };
    EnumWindows(EnumFn, (LPARAM)&f);
    if (f.found) Shot(f.found, "04-room-after");
    if (optLeave) CloseAll();
    return 0;
}

// ---- the fake emulator ---------------------------------------------------------------------------------------
static void Pump()
{
    MSG m;
    while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
        if (m.message == WM_QUIT) { PostQuitMessage((int)m.wParam); return; }
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
}

static void WINAPI OnChat(char* nick, char* text)
{
    chatRecv++;
    printf("CHAT <%s> %s\n", nick, text);
}

static void WINAPI OnDrop(char* nick, int n)
{
    dropRecv++;
    printf("DROPPED %s (player %d)\n", nick, n);
}

static int WINAPI OnGame(char* game, int player, int players)
{
    printf("GAME START '%s' player %d of %d\n", game, player, players);
    fflush(stdout);
    InterlockedExchange(&gameStarted, 1);
    unsigned char buf[32 * 8];
    int expect = 0;
    DWORD t0 = GetTickCount();
    int sizeTotal = optSize;
    // startup burst like VirtuaNES-K's record transfer: many back-to-back calls
    for (int i = 0; i < optBurst; i++) {
        memset(buf, 0, sizeof(buf));
        buf[0] = (unsigned char)i;
        int r = pModify(buf, sizeTotal);
        if (r < 0) { Fail("burst call failed", i); break; }
        if (!(i & 15)) Pump();
    }
    if (optBurst) printf("BURST %d calls in %lu ms\n", optBurst, GetTickCount() - t0);
    t0 = GetTickCount();
    int chatSent = 0;
    for (int f = 0; f < optFrames; f++) {
        memset(buf, 0, sizeof(buf));
        buf[0] = (unsigned char)player;
        buf[1] = (unsigned char)(f & 255);
        buf[2] = (unsigned char)((f >> 8) & 255);
        buf[3] = 0xA5;
        buf[4] = 0x5A;
        int r = pModify(buf, sizeTotal);
        if (r < 0) { Fail("ModifyPlayValues returned -1 at call", f); break; }
        if (r == 0) {
            zeros++;
        } else {
            if (r != players * sizeTotal) { Fail("wrong length", r); break; }
            nonzero++;
            if (optStrict && expect >= optSkip) {
                for (int p = 0; p < players; p++) {
                    const unsigned char* s = buf + p * sizeTotal;
                    int c = s[1] | (s[2] << 8);
                    static int base[8];
                    if (expect == optSkip) base[p] = c - expect;
                    if (s[0] != p + 1 || c != ((expect + base[p]) & 0xFFFF) || s[3] != 0xA5 || s[4] != 0x5A) {
                        if (errors < 10) printf("MISMATCH frame %d slot %d: %02x %02x %02x %02x %02x (expected player %d counter %d)\n", expect, p, s[0], s[1], s[2], s[3], s[4], p + 1, expect);
                        errors++;
                    }
                }
            }
            expect++;
        }
        if (f == 30 && !optChat.empty() && !chatSent) {
            chatSent = 1;
            pChat((char*)optChat.c_str());
        }
        if (!(f & 3)) Pump();
    }
    DWORD dt = GetTickCount() - t0;
    // let in-game chat of the peers arrive
    for (int i = 0; i < 20; i++) { Sleep(10); Pump(); }
    printf("GAME END: %d calls, %d nonzero, %d zero in %lu ms (%.1f us/call)\n", optFrames, nonzero, zeros, dt, optFrames ? dt * 1000.0 / optFrames : 0.0);
    pEnd();
    InterlockedExchange(&done, 1);
    return 0;
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProc(h, m, w, l);
}

static LONG WINAPI Unhandled(EXCEPTION_POINTERS* p)
{
    void* a = p->ExceptionRecord->ExceptionAddress;
    MEMORY_BASIC_INFORMATION mi;
    char mod[MAX_PATH] = "?";
    if (VirtualQuery(a, &mi, sizeof(mi))) GetModuleFileNameA((HMODULE)mi.AllocationBase, mod, MAX_PATH);
    fprintf(stderr, "CRASH %08lx at %p in %s+%lx thread %lu\n", p->ExceptionRecord->ExceptionCode, a, mod,
            (unsigned long)((char*)a - (char*)mi.AllocationBase), GetCurrentThreadId());
    printf("CRASH %08lx at %p in %s+%lx (thread %s)\n", p->ExceptionRecord->ExceptionCode, a, mod,
           (unsigned long)((char*)a - (char*)mi.AllocationBase), GetCurrentThreadId() == uiThread ? "ui" : "automation");
    return EXCEPTION_CONTINUE_SEARCH;
}

static FARPROC Export(HMODULE m, const char* name, int bytes)
{
    FARPROC p = GetProcAddress(m, name);
    if (!p) {
        char d[64];
        sprintf(d, "_%s@%d", name, bytes);
        p = GetProcAddress(m, d);
    }
    return p;
}

static std::string Arg(int argc, char** argv, int& i) { return ++i < argc ? argv[i] : ""; }

int main(int argc, char** argv)
{
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--dll") optDll = Arg(argc, argv, i);
        else if (a == "--mode") optMode = Arg(argc, argv, i);
        else if (a == "--role") optRole = Arg(argc, argv, i);
        else if (a == "--addr") optAddr = Arg(argc, argv, i);
        else if (a == "--nick") optNick = Arg(argc, argv, i);
        else if (a == "--game") optGame = Arg(argc, argv, i);
        else if (a == "--chat") optChat = Arg(argc, argv, i);
        else if (a == "--shots") optShots = Arg(argc, argv, i);
        else if (a == "--app") optApp = Arg(argc, argv, i);
        else if (a == "--conn") optConn = atoi(Arg(argc, argv, i).c_str());
        else if (a == "--players") optPlayers = atoi(Arg(argc, argv, i).c_str());
        else if (a == "--frames") optFrames = atoi(Arg(argc, argv, i).c_str());
        else if (a == "--size") optSize = atoi(Arg(argc, argv, i).c_str());
        else if (a == "--strict") optStrict = atoi(Arg(argc, argv, i).c_str());
        else if (a == "--burst") optBurst = atoi(Arg(argc, argv, i).c_str());
        else if (a == "--port") optPort = atoi(Arg(argc, argv, i).c_str());
        else if (a == "--games") optGames = atoi(Arg(argc, argv, i).c_str());
        else if (a == "--kvirt") optKvirt = Arg(argc, argv, i);
        else if (a == "--skip") optSkip = atoi(Arg(argc, argv, i).c_str());
        else if (a == "--leave") optLeave = atoi(Arg(argc, argv, i).c_str());
        else if (a == "--resize") { sscanf(Arg(argc, argv, i).c_str(), "%dx%d", &optW, &optH); }
        else { printf("unknown option %s\n", a.c_str()); return 1; }
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    typedef LONG(WINAPI * PVEH)(EXCEPTION_POINTERS*);
    typedef PVOID(WINAPI * PAV)(ULONG, PVEH);
    PAV av = (PAV)GetProcAddress(GetModuleHandleA("kernel32.dll"), "AddVectoredExceptionHandler");
    if (av) av(1, Unhandled);
    HMODULE dll = LoadLibraryA(optDll.c_str());
    if (!dll) { printf("cannot load %s (%lu)\n", optDll.c_str(), GetLastError()); return 1; }
    pGetVersion = (PFNV)Export(dll, "kailleraGetVersion", 4);
    pInit = (PFN0)Export(dll, "kailleraInit", 0);
    pShutdown = (PFN0)Export(dll, "kailleraShutdown", 0);
    pSetInfos = (PFNI)Export(dll, "kailleraSetInfos", 4);
    pSelect = (PFNH)Export(dll, "kailleraSelectServerDialog", 4);
    pModify = (PFNM)Export(dll, "kailleraModifyPlayValues", 8);
    pChat = (PFNV)Export(dll, "kailleraChatSend", 4);
    pEnd = (PFN0)Export(dll, "kailleraEndGame", 0);
    if (!pGetVersion || !pInit || !pShutdown || !pSetInfos || !pSelect || !pModify || !pChat || !pEnd) {
        printf("missing exports\n");
        return 1;
    }
    char ver[16] = "";
    pGetVersion(ver);
    printf("DLL version: %s\n", ver);

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = MainProc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = "KTestMain";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassA(&wc);
    hMain = CreateWindowA("KTestMain", "Fake emulator", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 20, 300, 200, NULL, NULL, wc.hInstance, NULL);

    std::string list = optGame;
    list += (char)0;
    for (int i = 0; i < optGames; i++) {
        char n[64];
        sprintf(n, "Filler Game %04d", i);
        list += n;
        list += (char)0;
    }
    list += (char)0;
    kailleraInfos info;
    info.appName = (char*)optApp.c_str();
    info.gameList = (char*)list.c_str();
    info.gameCallback = OnGame;
    info.chatReceivedCallback = OnChat;
    info.clientDroppedCallback = OnDrop;
    info.moreInfosCallback = NULL;
    pInit();
    pSetInfos(&info);
    uiThread = GetCurrentThreadId();
    if (!optKvirt.empty() && !LoadLibraryA(optKvirt.c_str())) printf("cannot load %s\n", optKvirt.c_str());
    printf("PID %lu\n", GetCurrentProcessId());
    HANDLE th = optMode == "external" ? NULL : CreateThread(NULL, 0, Automation, NULL, 0, NULL);
    int r = pSelect(hMain);
    printf("kailleraSelectServerDialog returned %d\n", r);
    pShutdown();
    if (th) TerminateThread(th, 0);
    printf("RESULT %s: nonzero=%d zero=%d errors=%d chat=%d drops=%d shots=%d\n", errors || !done ? "FAIL" : "OK", nonzero, zeros, errors, chatRecv, dropRecv, shots);
    fflush(stdout);
    return errors || !done ? 1 : 0;
}
