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
enum { KMaxDelay = 20, KMaxPlayers = 4, KBackBufferFrames = 8 };

class NES;

inline LONG KAtomicSet(volatile LONG* target, LONG value) {
    return InterlockedExchange(const_cast<LONG*>(target), value);
}

typedef std::vector<BYTE> KBytes;

struct KSetup {
    KSetup();
    bool host, romTransfer, stateTransfer, separateDelay;
    bool allowSpectators, allowLateJoin, spectate, backBuffer;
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

struct KAdmission {
    KAdmission() : socket(INVALID_SOCKET), needsRom(false), spectator(false), allowsState(false), offset(0) {}
    SOCKET socket;
    bool needsRom, spectator, allowsState;
    std::string name;
    KBytes output;
    size_t offset;
};

// One TCP packet can arrive over several emulation ticks.
struct KPacketReader {
    KPacketReader() : headerSize(0), bodySize(0) {}
    int Poll(SOCKET socket, BYTE type, size_t limit);
    void Reset();
    BYTE header[5];
    size_t headerSize, bodySize;
    KBytes body;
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
    bool Spectating() const { return self == KMaxPlayers; }
    bool StatesAllowed() const { return setup.stateTransfer; }
    bool BackBuffer() const { return active == 1 && setup.backBuffer; }
    bool Exchange(BYTE input, KFrame& frame, const KBytes& state, NES* nes);
    bool SubmitInput(BYTE input);
    int PollFrame(KFrame& frame, const KBytes& state, NES* nes);
    unsigned long PendingFrames() const { return submitted - sequence; }
    DWORD PredictPads(DWORD lastPads, unsigned long offset) const;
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
    int WaitingSpectators() const { return (int)waitingSpectators; }
    bool CanStart() const { return waiting >= 2 || waitingSpectators > 0; }
    int Ping(int slot) const { return (int)ping[slot]; }
    int PlayerDelay() const { return Spectating() ? 0 : setup.delay[self]; }
    bool SeparateDelay() const { return separateDelay != 0; }
    int WaitingSlot() const { return static_cast<int>(waitingSlot); }
    bool Starting() const { return startRequested != 0; }
    void SetSeparateDelay(bool enabled) { KAtomicSet(&separateDelay, enabled); }
    void SetInputDelay(int delay);
    void StartHost(KSetup* prepared = NULL);

private:
    static unsigned __stdcall SetupThread(void* context);
    static unsigned __stdcall AdmissionThread(void* context);
    bool Run();
    bool RunHost();
    bool RunClient();
    bool ReadAdmission(SOCKET socket, bool running, bool full, KAdmission& admission);
    bool SendWelcome(const KAdmission& admission, int slot, bool running, const KBytes& save, const KBytes& state);
    void AdmitRunningPeer(NES* nes, const KBytes& state);
    bool UpdateWaitingPeer(int slot, bool separate, bool starting, int& delay);
    static int WINAPI KailleraStart(char* game, int player, int players);
    static void WINAPI KailleraChat(char* nick, char* text);
    static void WINAPI KailleraDrop(char* nick, int player);
    bool KailleraTransfer(KBytes& data, unsigned kind, size_t limit);
    bool ExchangeKaillera(BYTE input, KFrame& frame, const KBytes& state);
    bool SendInput(unsigned long tick, BYTE input, const std::string& message);
    bool ReadFrame(const KBytes& packet, KFrame& frame);
    bool SendFrame(KFrame& frame, const KBytes& state);
    void AddChat(KFrame& frame, int player, const std::string& message);
    std::string TakeOutgoing();
    bool DropPlayer(int slot);
    void Received(const std::string& text);

    KSetup setup;
    std::string error, names[4];
    HANDLE worker, admissionWorker;
    SOCKET listener;
    SOCKET peers[3];
    DWORD firstInput[4];
    std::vector<KAdmission> spectators;
    KAdmission pendingAdmission;
    unsigned long sequence, submitted, inputStart;
    DWORD lastFrameTime;
    KPacketReader frameReader, inputReaders[3];
    bool inputReady[3], frameStarted;
    std::string localChat[KBackBufferFrames];
    int self;
    volatile LONG cancel, result, waiting, waitingSpectators, active, dropped;
    volatile LONG ping[4], startRequested, separateDelay, inputDelay, waitingSlot;
    BYTE localInputs[32]; // Holds the input delay plus the outstanding frames.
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
bool KReadRomImage(const char* path, KSetup& setup);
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
