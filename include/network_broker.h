#ifndef NETWORK_BROKER_H
#define NETWORK_BROKER_H

#include "sock_platform.h"
#include "repaint.h"
#include "net_protocol.h"
#include <thread>
#include <mutex>
#include <queue>
#include <atomic>

enum NetState {
    NS_DISCONNECTED,
    NS_CONNECTING,
    NS_AUTH_WAITING,
    NS_AUTH_SENT,
    NS_CONNECTED
};

struct ReceivedPacket {
    uint8_t  hid;
    uint8_t* data;
    uint32_t size;
};

struct NetworkBroker : ICommandBroker {
    static const int CMD_CAPACITY  = 4096;
    static const int RECV_BUF_SIZE = 65536;
    static const int MAX_QUEUED_PKTS = 4096;

    NetState state;
    sock_t   sockfd;

    AppState* appState;
    char serverAddr[256];
    int  serverPort;
    char username[64];
    char statusMsg[2048];
    bool showUI;

    SegmentData segQueue[CMD_CAPACITY];
    volatile int segHead;
    volatile int segTail;

    std::thread* recvThread;
    std::atomic<bool> threadRunning;
    std::atomic<bool> linkLost;
    uint8_t      recvBuf[RECV_BUF_SIZE];
    uint32_t     recvPos;
    uint32_t     recvNeed;

    std::mutex              pktMtx;
    std::queue<ReceivedPacket> pktQueue;

    char ownName[64];
    char userNames[64][256];
    int  userCount;
    bool layersDirty;

    char configPath[1024];
    bool persistConfig;
    bool verboseNet;

    std::atomic<uint32_t> rxSegments;
    std::atomic<uint32_t> rxActions;
    std::atomic<uint32_t> rxLayerActions;
    std::atomic<uint64_t> rxPayloadBytes;

    NetworkBroker();
    ~NetworkBroker();

    void on_segment(const SegmentData& seg) override;
    void poll(AppState* state) override;

    bool Connect(const char* addr, int port);
    void Disconnect();
    void SetUsername(const char* name);
    bool IsConnected() const { return state == NS_CONNECTED; }

    void SendPacket(uint8_t hid, const uint8_t* data, uint32_t size);
    void SendAction(const d_Action* act);
    void SendSegment(const SegmentData& seg);
    void SendLAction(const d_LAction* lact);

    void LoadConfig(const char* path);
    void SaveConfig();
    void DrawConnectionUI(void);

private:
    static void RecvThreadFunc(NetworkBroker* self);
    void ProcessReceived(uint8_t hid, uint8_t* data, uint32_t size);
    void EnqueueRemoteSegment(const SegmentData& seg);
};

extern NetworkBroker networkBroker;

#endif
