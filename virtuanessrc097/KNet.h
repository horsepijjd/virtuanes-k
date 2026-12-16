#ifndef VIRTUANES_K_NET_H
#define VIRTUANES_K_NET_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock.h>
#include <deque>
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
class KUdpBridge;

inline LONG KAtomicSet(volatile LONG* target, LONG value) {
    return InterlockedExchange(const_cast<LONG*>(target), value);
}

typedef std::vector<BYTE> KBytes;
enum KEncryption { KEncryptNone, KEncryptData, KEncryptAll };
enum { KCipherCount = 3, KGroupCount = 6 };

struct KAlgorithmPolicy {
    KAlgorithmPolicy(DWORD preferred = 0, DWORD disallowed = 0) : preferred(preferred), disallowed(disallowed) {}
    bool HasAllowed(int count) const { return (~disallowed & ((1UL << count) - 1)) != 0; }
    DWORD preferred, disallowed;
};

inline bool KUsesTls(KEncryption mode) { return mode == KEncryptData || mode == KEncryptAll; }

struct KSecureStream;

struct KChannel {
    KChannel(SOCKET fd = INVALID_SOCKET) : socket(fd), tls(NULL) {}
    SOCKET socket;
    KSecureStream* tls;
};

struct KConnection {
    KConnection(SOCKET fd = INVALID_SOCKET) : control(fd), forcedMode(-1) {}
    bool Open() const { return control.socket != INVALID_SOCKET; }
    void Close();
    KChannel control, gameplay;
    int forcedMode;
};

struct KWirePacket {
    KBytes gameplay, control;
};

struct KSetup {
    KSetup();
    bool host, romTransfer, stateTransfer, separateDelay;
    bool allowSpectators, allowLateJoin, spectate, backBuffer;
    int inputDelay;
    int players, maxPlayers;
    unsigned short port;
    KEncryption encryption;
    bool forceEncryption, listedLegacy, udp, directoryTls;
    KAlgorithmPolicy ciphers, groups;
    std::string address, directory, title, nick, localRom, expectedFingerprint, certificateFile, privateKeyFile;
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
    KFrame() : pads(0), disk(0) {}
    DWORD pads;
    BYTE disk; // 0 = idle, 1 = eject, 2..9 = side A..H
    KBytes state;
    std::vector<std::string> chat;
};

struct KAdmission {
    KAdmission() : needsRom(false), spectator(false), allowsState(false), offset(0), controlOffset(0), queuedBytes(0) {}
    KConnection connection;
    bool needsRom, spectator, allowsState;
    std::string name;
    std::deque<KWirePacket> output;
    size_t offset, controlOffset, queuedBytes;
};

// One TCP packet can arrive over several emulation ticks.
struct KPacketReader {
    KPacketReader() : headerSize(0), bodySize(0), bindingSize(0), waitWrite(false) {}
    int Poll(const KConnection& peer, BYTE type, size_t limit);
    void Reset();
    BYTE header[5];
    size_t headerSize, bodySize;
    BYTE binding[9];
    size_t bindingSize;
    bool waitWrite;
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
    void QueueDisk(BYTE command);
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
    const char* HostFingerprint() const { return hostFingerprint.c_str(); }
    const char* PendingFingerprint() const { return trustDecision == 1 ? pendingFingerprint.c_str() : NULL; }
    void ConfirmFingerprint(bool trusted) { KAtomicSet(&trustDecision, trusted ? 2 : -1); }
    bool CustomCertificateFailed() const { return customCertificateFailed; }
    bool EncryptionReady() const { return encryptionReady != 0; }
    std::string ConnectionInfo();
    void SetSeparateDelay(bool enabled) { KAtomicSet(&separateDelay, enabled); }
    void SetInputDelay(int delay);
    void StartHost(KSetup* prepared = NULL);

private:
    static unsigned __stdcall SetupThread(void* context);
    static unsigned __stdcall AdmissionThread(void* context);
    bool Run();
    bool RunHost();
    bool RunClient();
    bool AcceptPeer(SOCKET listener, KConnection& peer, bool running);
    bool ResolveLobbyMode(const KConnection& candidate, KEncryption& mode) const;
    bool SetPeerTransport(SOCKET listener, KConnection& peer, KEncryption mode);
    bool ConnectLobby(KConnection& peer);
    void UpdateConnectionInfo(const KConnection* host = NULL);
    SOCKET DialGame(const sockaddr_in& endpoint);
    bool ConnectGameTransport(KConnection& peer, const KBytes& packet);
    bool ReadAdmission(const KConnection& connection, bool running, bool full, KAdmission& admission);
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
    KBytes hostCertificate, hostPrivateKey;
    std::string hostFingerprint, pendingFingerprint;
    std::string connectionInfo;
    bool customCertificateFailed;
    volatile LONG trustDecision, encryptionReady;
    HANDLE worker, admissionWorker;
    SOCKET listener;
    KUdpBridge* udpHost;
    std::vector<KUdpBridge*> udpGuests;
    sockaddr_in hostEndpoint;
    std::vector<SOCKET> pendingSockets;
    KConnection peers[3];
    DWORD firstInput[4];
    std::vector<KAdmission> spectators;
    KAdmission pendingAdmission;
    unsigned long sequence, submitted, inputStart;
    std::deque<BYTE> diskCommands;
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
bool KNetAesAccelerated();
const char* KNetUpdateRoots();
extern volatile LONG KTyping;

bool KReadRom(NES* nes, KSetup& setup);
bool KReadRomImage(const char* path, KSetup& setup);
bool KCheckRom(KBytes& data, const BYTE identity[32]);
void KScanRoms(std::vector<KRomEntry>& games, const volatile LONG* cancel = NULL);
bool KMatchRomPath(const char* path, const BYTE identity[32]);
std::string KDatabaseTitle(const BYTE* image, DWORD size);
std::string KKailleraTitle(const char* path);
bool KReadFile(const char* path, KBytes& data, size_t limit);
bool KWriteFile(const char* path, const KBytes& data);
bool KCaptureState(NES* nes, KBytes& data);
bool KApplyState(NES* nes, const KBytes& data);
bool KValidState(NES* nes, const KBytes& data);
void KCaptureSave(NES* nes, KBytes& data, const KBytes& original);
bool KDiskSaveMatches(NES* nes, const BYTE* data, size_t size);
bool KApplySave(NES* nes, const KSetup& setup);
bool KListGames(const char* directory, bool secure, std::vector<std::string>& addresses,
                std::vector<std::string>& labels, std::vector<std::string>& fingerprints,
                std::vector<BYTE>& transports);

#endif
