#ifndef VIRTUANES_K_UDP_H
#define VIRTUANES_K_UDP_H

#include "KNet.h"

class KUdpBridge {
public:
    KUdpBridge();
    ~KUdpBridge();
    SOCKET Listen(unsigned short port);
    SOCKET Connect(const sockaddr_in& endpoint, const volatile LONG* cancel);
    void SetProof(const std::string& request, const std::string& proof);

private:
    struct Peer;
    static unsigned __stdcall Thread(void* context);
    void Run();
    bool Start();
    void Receive(const char* packet, int size, const sockaddr_in& address, DWORD now);
    bool Pump(Peer& peer, DWORD now);
    void Send(const Peer& peer, BYTE type, DWORD sequence, const char* payload = NULL, int length = 0);
    SOCKET network;
    sockaddr_in loopback;
    HANDLE worker;
    CRITICAL_SECTION proofLock;
    std::string probeRequest, proof;
    std::vector<Peer*> peers;
    volatile LONG stopping, connected;
    bool hosting;

    KUdpBridge(const KUdpBridge&);
    KUdpBridge& operator=(const KUdpBridge&);
};

#endif
