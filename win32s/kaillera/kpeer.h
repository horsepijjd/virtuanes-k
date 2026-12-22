// Peer-to-peer client speaking the n02 v0.18 wire protocol (two players), polled.
// See kcommon.h for the license notice. Wire format: see the comment in kpeer.cpp.
#ifndef KPEER_H
#define KPEER_H
#include "kcommon.h"

namespace kc {

class KPeer {
public:
    KPeer();
    ~KPeer();

    bool Start(bool host, int port, const std::string& app, const std::string& game, const std::string& nick,
               std::string& error);
    bool ConnectTo(const std::string& host, int port, std::string& error);   // guest
    void Disconnect();
    void Poll();
    void SetReady(bool ready);
    void SendChat(const std::string& text);
    void DropGame();
    int Modify(void* values, int size);

    // state (read by the UI)
    bool host, connected, userReady, peerReady, started;
    int status;                    // 0 none, 1 connected/idle, 2 loading, 3 playing
    std::string app, game, nick, peerName, peerApp;
    int port, ping, delay;
    EventQueue events;
    UdpSock sock;

private:
    struct Instr { int type, flags; std::string body; };
    struct Pending { unsigned long serial; std::string bytes; };

    bool peerKnown, joined, peerLoaded, loadSent, ackDue, active;
    sockaddr_in peer;
    unsigned long nextSerial, lastIn;
    std::deque<Pending> unacked;
    std::deque<Instr> inbox;
    DWORD lastSend, lastRecv;
    int peerStart, frame, dataLen;
    std::deque<std::string> peerData, userData;

    void SendRaw(const std::string& d);
    void SendAck();
    void SendWindow();
    void Queue(int type, int flags, const std::string& body = std::string());
    void QueueLogin(int flags);
    void Parse(const unsigned char* b, int len);
    void Receive();
    void ResetPeer();
    void StartGameIfReady();
    void EndedByPeer();
    void PeerLeft();
    bool Handle(const Instr& in);
    void Housekeeping();
    bool Pump();
    bool LoadGame();
};

} // namespace kc
#endif
