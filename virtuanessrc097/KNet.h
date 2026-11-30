#ifndef VIRTUANES_K_NET_H
#define VIRTUANES_K_NET_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock.h>
#include <map>
#include <string>
#include <vector>

#define WM_KNET_KAILLERA_START (WM_APP + 130)
#define WM_KNET_KAILLERA_LOAD (WM_APP + 131)
#define WM_KNET_KAILLERA_RESUME (WM_APP + 132)
#define WM_KNET_CHAT_UPDATE (WM_APP + 133)
#define WM_KNET_CHAT_SEND (WM_APP + 134)
enum { KMaxDelay = 20, KMaxPlayers = 4 };

class NES;

inline LONG KAtomicSet(volatile LONG* target, LONG value) {
    return InterlockedExchange(const_cast<LONG*>(target), value);
}

typedef std::vector<BYTE> KBytes;

struct KSetup {
    KSetup();
    bool host, romTransfer, stateTransfer, separateDelay;
    int inputDelay;
    int players, maxPlayers;
    unsigned short port;
    std::string address, directory, title, nick, localRom;
    KBytes rom, save, state;
    BYTE identity[32];
    BYTE settings[5];
    BYTE delay[4];
};

struct KRomEntry {
    std::string path, title;
    BYTE identity[32];
};

struct KFrame {
    KFrame() : pads(0) {}
    DWORD pads;
    KBytes state;
    std::vector<std::string> chat;
};

class KNetwork {
public:
    KNetwork();
    ~KNetwork();
    bool Begin(const KSetup& setup);
    int Poll();
    void Close();
    bool Activate(NES* nes);
    bool Kaillera(HWND parent, const char* currentRom);
    bool KailleraOpen() const { return kailleraParent != NULL; }
    bool Connected() const { return active != 0; }
    bool Ready() const { return result == 1; }
    bool IsKaillera() const { return active == 2; }
    bool Host() const { return self == 0; }
    bool StatesAllowed() const { return setup.stateTransfer; }
    bool Exchange(BYTE input, KFrame& frame, const KBytes& state);
    void Chat(const char* text);
    void RecordChat(const std::string& text) { Received(text); }
    void TakeChat(std::vector<std::string>& messages);
    void QueueWindowChat(const std::string& text);
    void ResetWindowChat();
    bool TakeWindowChat(std::vector<std::string>& messages);
    void Interrupt() { if (Connected()) KAtomicSet(&cancel, 1); }
    const KSetup& Result() const { return setup; }
    const char* Error() const { return error.c_str(); }
    int WaitingPlayers() const { return (int)waiting; }
    int Ping(int slot) const { return (int)ping[slot]; }
    int PlayerDelay() const { return setup.delay[self]; }
    bool SeparateDelay() const { return separateDelay != 0; }
    int WaitingSlot() const { return static_cast<int>(waitingSlot); }
    bool Starting() const { return startRequested != 0; }
    void SetSeparateDelay(bool enabled) { KAtomicSet(&separateDelay, enabled); }
    void SetInputDelay(int delay);
    void StartHost();

private:
    static unsigned __stdcall SetupThread(void* context);
    bool Run();
    bool RunHost();
    bool RunClient();
    bool UpdateWaitingPeer(int slot, bool separate, bool starting, int& delay);
    static int WINAPI KailleraStart(char* game, int player, int players);
    static void WINAPI KailleraChat(char* nick, char* text);
    static void WINAPI KailleraDrop(char* nick, int player);
    bool KailleraTransfer(KBytes& data, unsigned kind, size_t limit);
    bool ExchangeKaillera(BYTE input, KFrame& frame, const KBytes& state);
    void Received(const std::string& text);

    KSetup setup;
    std::string error, names[4];
    HANDLE worker;
    SOCKET peers[3];
    unsigned long sequence;
    int self;
    volatile LONG cancel, result, waiting, active, dropped;
    volatile LONG ping[4], startRequested, separateDelay, inputDelay, waitingSlot;
    BYTE localInputs[KMaxDelay + 1];
    CRITICAL_SECTION chatLock;
    std::vector<std::string> outgoing, incoming, windowChat;
    bool windowChatReset;
    HWND kailleraParent;
    NES* kailleraNes;
    std::map<std::string, std::string> kailleraGames;
};

extern KNetwork KNet;
extern volatile LONG KTyping;

bool KReadRom(NES* nes, KSetup& setup);
bool KCheckRom(KBytes& data, const BYTE identity[32]);
void KScanRoms(std::vector<KRomEntry>& games, const volatile LONG* cancel = NULL);
bool KMatchRomPath(const char* path, const BYTE identity[32]);
std::string KKailleraTitle(const char* path);
bool KReadFile(const char* path, KBytes& data, size_t limit);
bool KWriteFile(const char* path, const KBytes& data);
bool KCaptureState(NES* nes, KBytes& data);
bool KApplyState(NES* nes, const KBytes& data);
bool KValidState(NES* nes, const KBytes& data);
void KCaptureSave(NES* nes, KBytes& data);
bool KApplySave(NES* nes, const KBytes& data);
bool KListGames(const char* directory, std::vector<std::string>& addresses,
                std::vector<std::string>& labels);

#endif
