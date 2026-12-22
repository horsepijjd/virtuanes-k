// Shared application state of the Kaillera DLL. See kcommon.h for the license notice.
#ifndef KAPP_H
#define KAPP_H
#include "kcommon.h"
#include "kserver.h"
#include "kpeer.h"

// kailleraclient.h (API 0.84), copied here so that the DLL does not import its own functions.
struct kailleraInfos {
    char* appName;
    char* gameList;
    int (WINAPI* gameCallback)(char* game, int player, int numplayers);
    void (WINAPI* chatReceivedCallback)(char* nick, char* text);
    void (WINAPI* clientDroppedCallback)(char* nick, int playernb);
    void (WINAPI* moreInfosCallback)(char* gamename);
};

#define KVERSION "w32s 1.0"
#define KDEFAULT_PORT 27888

namespace kc {

// ---- settings (kailleraclient.ini next to the DLL) -------------------------------------------
struct Settings {
    std::string nick, lastServer, masterUrl, p2pAddr;
    int conn;          // 1 (LAN) .. 6 (Bad)
    int p2pPort;
    bool p2pHost;
    Settings() : conn(2), p2pPort(KDEFAULT_PORT), p2pHost(true) {}
};
extern Settings gSet;
void LoadSettings();
void SaveSettings();

struct ServerEntry {
    std::string name, host, users, games, version, location;
    int port, ping;          // ping: -1 unknown, -2 no answer
    bool fav;
    ServerEntry() : port(KDEFAULT_PORT), ping(-1), fav(false) {}
};
std::vector<ServerEntry> LoadFavorites();
void SaveFavorites(const std::vector<ServerEntry>& list);
std::vector<ServerEntry> ParseMasterList(const std::string& body);

// Nonblocking HTTP/1.0 GET over plain Winsock (http:// only, follows http redirects).
class HttpGet {
public:
    HttpGet();
    ~HttpGet();
    bool Start(const std::string& url, std::string& error);
    int Poll();                        // 0 running, 1 done (body), -1 failed (error)
    void Cancel();
    bool Busy() const { return state != 0; }
    std::string body, error;
private:
    SOCKET s;
    int state, redirects, port;
    DWORD t0;
    std::string host, path, raw;
    bool Open(const std::string& url, std::string& err);
    void Finish();
};

// UDP "PING" probes of Kaillera servers, answered with "PONG".
class Pinger {
public:
    struct Probe { std::string host; int port; sockaddr_in addr; DWORD sent; int ms; bool done; };
    std::vector<Probe> probes;
    bool Start(const std::vector<ServerEntry>& list);
    bool Poll();                       // true when something changed
    bool Active() const { return active; }
    Pinger() : active(false) {}
private:
    UdpSock sock;
    bool active;
    DWORD t0;
};

// ---- application state -----------------------------------------------------------------------
struct App {
    HINSTANCE hInst;
    HWND parent;
    kailleraInfos info;
    bool haveInfos, initialized;
    std::string appName;
    std::vector<std::string> games;
    std::map<std::string, int> gameSet;
    KServer* srv;
    KPeer* peer;
    int inModify;                    // depth of kailleraModifyPlayValues calls (the dialogs do not poll)
    bool inGameCb;                   // the application's gameCallback is running
    bool gameActive;                 // between gameCallback start and the end of the game
    std::string lobbyLog, roomLog;   // chat transcripts (CR LF separated)
    bool lobbyLogDirty, roomLogDirty;
    App() : hInst(NULL), parent(NULL), haveInfos(false), initialized(false), srv(NULL), peer(NULL), inModify(0),
            inGameCb(false), gameActive(false), lobbyLogDirty(false), roomLogDirty(false)
    { memset(&info, 0, sizeof(info)); }
};
extern App g;
extern HINSTANCE g_hInst;

bool HasGame(const std::string& name);
void AddLog(std::string& log, bool& dirty, const std::string& line);
// Hands chat lines and drops of the running game to the application's callbacks; other events stay queued.
void DeliverGameEvents(EventQueue& q);
// Calls the application's gameCallback (shows/hides the dialogs around it). Returns its result.
int RunGame(const std::string& game, int player, int players);
void EndLocalGame();                 // kailleraEndGame

// ---- UI (kui.cpp) ------------------------------------------------------------------------------
int UiRun(HWND parent);

} // namespace kc
#endif
