#include "network_broker.h"
#include "viewport_manager.h"
#include "layerstack.h"
#include "serialize.h"
#include "sock_platform.h"
#include "app_config.h"
#include "brush_draw.h"
#include "stroke_engine.h"
#include "StrokeThrottle.h"
#include "imgui.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

/* ── NetworkBroker ──────────────────────────────────────────────────────── */

NetworkBroker::NetworkBroker() {
    state      = NS_DISCONNECTED;
    sockfd     = SOCK_INVALID;
    appState   = NULL;
    configPath[0] = '\0';
    persistConfig = true;
    verboseNet = false;
    rxSegments = 0;
    rxActions = 0;
    rxLayerActions = 0;
    rxPayloadBytes = 0;
    strcpy(serverAddr, "127.0.0.1");
    serverPort    = NET_PORT;
    ownName[0]    = '\0';
    userCount     = 0;
    statusMsg[0]  = '\0';
    showUI        = false;
    segHead       = 0;
    segTail       = 0;
    recvThread    = NULL;
    threadRunning = false;
    linkLost      = false;
    recvPos       = 0;
    recvNeed      = NET_HEADER_SIZE;
    layersDirty   = false;

    unsigned int r = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)this;
    r = r * 1103515245u + 12345u;
    snprintf(username, sizeof(username), "User%04u", (r / 65536u) % 10000u);

    sock_init();
}

NetworkBroker::~NetworkBroker() {
    Disconnect();
    sock_shutdown();
}

/* ── Recv thread ────────────────────────────────────────────────────────── */

void NetworkBroker::RecvThreadFunc(NetworkBroker* self) {
    uint8_t headerBuf[NET_HEADER_SIZE];

    while (self->threadRunning) {
        if (!sock_recv_all(self->sockfd, headerBuf, NET_HEADER_SIZE)) {
            self->linkLost = true;
            self->threadRunning = false;
            break;
        }

        stNetHead head;
        head.Deserialize(headerBuf);

        if (head.Hsize > (uint32_t)(RECV_BUF_SIZE - NET_HEADER_SIZE)) {
            self->linkLost = true;
            self->threadRunning = false;
            break;
        }

        uint8_t* payload = (uint8_t*)malloc(head.Hsize + 1);
        if (!payload) break;
        payload[head.Hsize] = '\0';

        if (head.Hsize > 0) {
            if (!sock_recv_all(self->sockfd, payload, head.Hsize)) {
                free(payload);
                self->linkLost = true;
                self->threadRunning = false;
                break;
            }
        }

        ReceivedPacket pkt;
        pkt.hid  = head.Hid;
        pkt.data = payload;
        pkt.size = head.Hsize;

        {
            std::lock_guard<std::mutex> lock(self->pktMtx);
            if (self->pktQueue.size() >= (size_t)MAX_QUEUED_PKTS) {
                // Peer is outrunning the frame loop: drop the oldest packet
                // instead of growing without bound.
                free(self->pktQueue.front().data);
                self->pktQueue.pop();
            }
            self->pktQueue.push(pkt);
        }
    }

    std::lock_guard<std::mutex> lock(self->pktMtx);
    while (!self->pktQueue.empty()) {
        free(self->pktQueue.front().data);
        self->pktQueue.pop();
    }
}

/* ── Connect / Disconnect ───────────────────────────────────────────────── */

bool NetworkBroker::Connect(const char* addr, int port) {
    if (state != NS_DISCONNECTED) return false;

    snprintf(statusMsg, sizeof(statusMsg), "Connecting to %s:%d...", addr, port);

    sockfd = sock_connect(addr, port);
    if (sockfd == SOCK_INVALID) {
        snprintf(statusMsg, sizeof(statusMsg), "Connection failed: %s", sock_last_error());
        return false;
    }

    strncpy(serverAddr, addr, sizeof(serverAddr) - 1);
    serverPort    = port;
    state         = NS_CONNECTING;
    linkLost      = false;
    threadRunning = true;
    recvThread    = new std::thread(RecvThreadFunc, this);

    sAuth auth;
    memset(&auth, 0, sizeof(auth));
    strncpy(auth.uname, username, sizeof(auth.uname) - 1);
    auth.upass[0] = '\0';
    auth.aType    = atLogin;
    auth.protoVer = (uint8_t)NET_PROTO_VER;

    uint8_t authBuf[1024];
    size_t  authSz = auth.Serialize(authBuf, sizeof(authBuf));
    SendPacket(sdAuth, authBuf, (uint32_t)authSz);

    // SendPacket() may have torn the link down on failure; don't leave a
    // zombie NS_AUTH_SENT state over an invalid socket.
    if (state == NS_DISCONNECTED || sockfd == SOCK_INVALID)
        return false;

    state = NS_AUTH_SENT;
    snprintf(statusMsg, sizeof(statusMsg), "Authenticating as %s...", username);
    return true;
}

void NetworkBroker::Disconnect() {
    if (state == NS_DISCONNECTED) return;

    threadRunning = false;
    if (sockfd != SOCK_INVALID) {
        sock_disconnect(sockfd);
        sockfd = SOCK_INVALID;
    }
    if (recvThread && recvThread->joinable()) {
        recvThread->join();
        delete recvThread;
        recvThread = NULL;
    }

    {
        std::lock_guard<std::mutex> lock(pktMtx);
        while (!pktQueue.empty()) {
            free(pktQueue.front().data);
            pktQueue.pop();
        }
    }

    state     = NS_DISCONNECTED;
    linkLost  = false;
    ownName[0] = '\0';
    userCount  = 0;
    snprintf(statusMsg, sizeof(statusMsg), "Disconnected");
}

void NetworkBroker::SetUsername(const char* name) {
    if (!name || !name[0]) return;
    strncpy(username, name, sizeof(username) - 1);
    username[sizeof(username) - 1] = '\0';
}

/* ── Send ───────────────────────────────────────────────────────────────── */

void NetworkBroker::SendPacket(uint8_t hid, const uint8_t* data, uint32_t size) {
    if (sockfd == SOCK_INVALID) return;

    stNetHead head;
    head.Hid   = hid;
    head.Hsize = size;

    uint8_t headerBuf[NET_HEADER_SIZE];
    head.Serialize(headerBuf);

    if (!sock_send_all(sockfd, headerBuf, NET_HEADER_SIZE)) {
        Disconnect(); return;
    }
    if (size > 0) {
        if (!sock_send_all(sockfd, data, size)) {
            Disconnect();
        }
    }
}

void NetworkBroker::SendAction(const d_Action* act) {
    uint8_t buf[4096];
    size_t sz = Action_Serialize((d_Action*)act, buf, sizeof(buf));
    if (sz > 0) SendPacket(sdAction, buf, (uint32_t)sz);
}

void NetworkBroker::SendLAction(const d_LAction* lact) {
    uint8_t buf[512];
    size_t sz = LAction_Serialize((d_LAction*)lact, buf, sizeof(buf));
    if (sz > 0) SendPacket(sdLAction, buf, (uint32_t)sz);
}

/* ── ICommandBroker ─────────────────────────────────────────────────────── */

void NetworkBroker::on_segment(const SegmentData& seg) {
    int next = (segTail + 1) % CMD_CAPACITY;
    if (next == segHead) return;
    segQueue[segTail] = seg;
    segTail = next;
}

void NetworkBroker::poll(AppState* st) {
    this->appState = st;

    // The receive thread exits on link failure. Tear the connection down on
    // the main thread so socket state and the UI stay in sync.
    if (linkLost && state != NS_DISCONNECTED) {
        snprintf(statusMsg, sizeof(statusMsg), "Connection lost");
        Disconnect();
    }

    // Drain segments for remote send (rendering is via StrokeThrottle)
    while (segHead != segTail) {
        SegmentData& d = segQueue[segHead];
        if (this->state == NS_CONNECTED)
            SendSegment(d);
        segHead = (segHead + 1) % CMD_CAPACITY;
    }

    {
        std::unique_lock<std::mutex> lock(pktMtx);
        while (!pktQueue.empty()) {
            ReceivedPacket pkt = pktQueue.front();
            pktQueue.pop();
            lock.unlock();
            ProcessReceived(pkt.hid, pkt.data, pkt.size);
            free(pkt.data);
            lock.lock();
        }
    }
}

/* ── Packet dispatch ────────────────────────────────────────────────────── */

void NetworkBroker::ProcessReceived(uint8_t hid, uint8_t* data, uint32_t size) {
    rxPayloadBytes += size;
    switch (hid) {
    case sdLogin:
        snprintf(statusMsg, sizeof(statusMsg), "Server requested auth for %s", username);
        break;

    case sdLoginS: {
        if (size < 2) {
            snprintf(statusMsg, sizeof(statusMsg), "Malformed login response");
            Disconnect();
            break;
        }
        char name[256] = "";
        SZstring_unpack(data, size, name, sizeof(name));
        state = NS_CONNECTED;
        strncpy(ownName,      name, sizeof(ownName)      - 1);
        ownName[sizeof(ownName) - 1] = '\0';
        strncpy(username,     name, sizeof(username)     - 1);
        username[sizeof(username) - 1] = '\0';
        strncpy(userNames[0], name, sizeof(userNames[0]) - 1);
        userNames[0][sizeof(userNames[0]) - 1] = '\0';
        userCount = 1;
        snprintf(statusMsg, sizeof(statusMsg), "Connected as %s", name);
        showUI = false;
        SaveConfig();
        break;
    }

    case sdAction: {
        d_Action act;
        if (Action_Deserialize(&act, data, size)) {
            rxActions++;
            if (verboseNet)
                fprintf(stderr, "[net] rx action tool=%d layer=%d\n", act.ToolID, act.layer);
            if (!appState) break;
            SegmentData seg;
            memset(&seg, 0, sizeof(seg));
            seg.pos1 = act.Stroke.pos1;
            seg.pos2 = act.Stroke.pos2;
            seg.ctrl0 = seg.pos1;
            seg.ctrl3 = seg.pos2;
            UserBrushConfig cfg;
            CaptureBrushConfig(&cfg);
            ModulatorTable mt; Modulator_GetTable(&mt);
            ModulatedBrushConfig mod = ResolveModulatedConfig(cfg, act.ToolID, 0.0f, &mt);
            seg.brushFrom = MakeDabBrush(mod, act.Brush.Realb.rad_out);
            seg.brush = seg.brushFrom;
            seg.seed = act.Brush.Realb.seed;
            seg.tool = act.ToolID;
            seg.seamless = 0;
            seg.isStrokeStart = 1;
            seg.smudgeSrcX = seg.pos1.x;
            seg.smudgeSrcY = seg.pos1.y;
            seg.userTexBucket = 0xFF;
            seg.userTexSlot = 0xFF;
            seg.targetSlot = LayerStack_GetSlotID(act.layer);
            EnqueueRemoteSegment(seg);
        }
        break;
    }

    case sdSegment: {
        SegmentData seg;
        if (Segment_Deserialize(&seg, data, size)) {
            rxSegments++;
            if (verboseNet)
                fprintf(stderr, "[net] rx segment tool=%d pos1=(%.2f,%.2f) pos2=(%.2f,%.2f) slot=(%u,%u)\n",
                        seg.tool, seg.pos1.x, seg.pos1.y, seg.pos2.x, seg.pos2.y,
                        (unsigned)seg.targetSlot.bucket, (unsigned)seg.targetSlot.slot);
            EnqueueRemoteSegment(seg);
        } else if (verboseNet) {
            fprintf(stderr, "[net] rx segment rejected (%u bytes)\n", size);
        }
        break;
    }

    case sdUserStat: {
        stUserState us;
        us.Deserialize(data, size);
        snprintf(statusMsg, sizeof(statusMsg), "User %s status=%d", us.Uname, us.Ustate);
        break;
    }

    case sdUserAdded: {
        char name[256] = "";
        SZstring_unpack(data, size, name, sizeof(name));
        bool already = false;
        for (int i = 0; i < userCount; i++)
            if (strcmp(userNames[i], name) == 0) { already = true; break; }
        if (!already && userCount < 64) {
            strncpy(userNames[userCount], name, sizeof(userNames[userCount]) - 1);
            userNames[userCount][sizeof(userNames[userCount]) - 1] = '\0';
            userCount++;
        }
        snprintf(statusMsg, sizeof(statusMsg), "User joined: %s", name);
        break;
    }

    case sdUserDel: {
        char name[256] = "";
        SZstring_unpack(data, size, name, sizeof(name));
        for (int i = 0; i < userCount; i++) {
            if (strcmp(userNames[i], name) == 0) {
                for (int j = i; j < userCount - 1; j++)
                    strcpy(userNames[j], userNames[j + 1]);
                userCount--;
                break;
            }
        }
        snprintf(statusMsg, sizeof(statusMsg), "User left: %s", name);
        break;
    }

    case sdLAction: {
        if (size < 3) break;
        char   senderName[256] = "";
        size_t nameBytes = SZstring_unpack(data, size, senderName, sizeof(senderName));
        if (nameBytes == 0 || nameBytes >= size) break;
        bool createdByMe = (strcmp(senderName, ownName) == 0);
        d_LAction lact;
        if (!LAction_Deserialize(&lact, data + nameBytes, size - (uint32_t)nameBytes)) break;

        rxLayerActions++;
        if (verboseNet)
            fprintf(stderr, "[net] rx layer-action act=%d layer=%d from=%s\n",
                    lact.ActID, lact.layer, senderName);

        if (!appState) break;
        switch (lact.ActID) {
        case laAdd: {
            int insertAfter = lact.layer < 0 ? 0 : lact.layer;
            LayerStack_InsertLayer(insertAfter);
            if (createdByMe)
                appState->activeLayer = insertAfter;
            else if (appState->activeLayer >= insertAfter)
                appState->activeLayer++;
            layersDirty = true;
            break;
        }
        case laDel: {
            int idx = lact.layer;
            if (idx < 0 || idx >= LayerStack_Count()) break;
            LayerStack_DeleteLayer(idx);
            if (appState->activeLayer >= LayerStack_Count())
                appState->activeLayer = LayerStack_Count() - 1;
            layersDirty = true;
            break;
        }
        case laDup: {
            int idx = lact.layer;
            if (idx < 0 || idx >= LayerStack_Count()) break;
            LayerStack_DuplicateLayer(idx);
            layersDirty = true;
            break;
        }
        case laMove: {
            int fromIdx = lact.layer;
            int toIdx   = lact.layerto;
            if (fromIdx < 0 || fromIdx >= LayerStack_Count()) break;
            if (toIdx   < 0 || toIdx   >= LayerStack_Count()) break;
            if (fromIdx == toIdx) break;
            LayerStack_MoveLayer(fromIdx, toIdx);
            if (appState->activeLayer == fromIdx)
                appState->activeLayer = toIdx;
            layersDirty = true;
            break;
        }
        case laDrop: {
            int idx = lact.layer;
            if (idx <= 0 || idx >= LayerStack_Count()) break;
            ViewportManager_MergeDown(idx);
            if (appState->activeLayer >= LayerStack_Count())
                appState->activeLayer = LayerStack_Count() - 1;
            layersDirty = true;
            break;
        }
        case laOp: {
            int idx = lact.layer;
            if (idx < 0 || idx >= LayerStack_Count()) break;
            LayerStack_GetProps(idx)->op = lact.op;
            layersDirty = true;
            break;
        }
        case laBm: {
            int idx = lact.layer;
            if (idx < 0 || idx >= LayerStack_Count()) break;
            LayerStack_GetProps(idx)->blendmode = lact.bm;
            layersDirty = true;
            break;
        }
        default: break;
        }
        break;
    }

    case sdFAIL:
        snprintf(statusMsg, sizeof(statusMsg), "Server rejected connection");
        Disconnect();
        break;

    default:
        break;
    }
}

void NetworkBroker::SendSegment(const SegmentData& seg) {
    uint8_t buf[4096];
    size_t sz = Segment_Serialize(seg, buf, sizeof(buf));
    if (sz > 0) SendPacket(sdSegment, buf, (uint32_t)sz);
}

void NetworkBroker::EnqueueRemoteSegment(const SegmentData& segIn) {
    if (!g_throttle) return;

    SegmentData seg = segIn;
    // A peer may reference a layer slot we do not share (different document
    // or layer count). Fall back to the active layer so strokes still land
    // somewhere visible instead of silently disappearing.
    if (!TM_IsValid(seg.targetSlot) || seg.targetSlot.bucket != TM_BUCKET_LAYER) {
        if (appState && appState->activeLayer >= 0 && appState->activeLayer < LayerStack_Count())
            seg.targetSlot = LayerStack_GetSlotID(appState->activeLayer);
    } else if (TM_Get(seg.targetSlot) == NULL) {
        if (appState && appState->activeLayer >= 0 && appState->activeLayer < LayerStack_Count())
            seg.targetSlot = LayerStack_GetSlotID(appState->activeLayer);
    }

    g_throttle->Push(seg);
}

/* ── Config ─────────────────────────────────────────────────────────────── */

void NetworkBroker::LoadConfig(const char* path) {
    strncpy(configPath, path, sizeof(configPath) - 1);
    configPath[sizeof(configPath) - 1] = '\0';

    AppConfig cfg;
    AppConfig_Load(&cfg, path);

    if (cfg.lastServer[0])
        strncpy(serverAddr, cfg.lastServer,   sizeof(serverAddr)  - 1);
    if (cfg.lastUsername[0])
        strncpy(username,   cfg.lastUsername, sizeof(username)    - 1);
}

void NetworkBroker::SaveConfig() {
    if (!persistConfig) return;
    AppConfig cfg;
    strncpy(cfg.lastServer,   serverAddr, sizeof(cfg.lastServer)   - 1);
    strncpy(cfg.lastUsername, username,   sizeof(cfg.lastUsername) - 1);

    if (configPath[0] && AppConfig_Save(&cfg, configPath)) return;
    if (AppConfig_Save(&cfg, "repaint.ini")) return;
    const char* ad = GetApplicationDirectory();
    if (ad && ad[0]) {
        char buf[1024];
        snprintf(buf, sizeof(buf), "%srepaint.ini", ad);
        AppConfig_Save(&cfg, buf);
    }
}

/* ── Connection UI ──────────────────────────────────────────────────────── */

void NetworkBroker::DrawConnectionUI(void) {
    if (!showUI) return;

    ImGui::SetNextWindowSize(ImVec2(300, 220), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Network", &showUI)) { ImGui::End(); return; }

    ImGui::Text("Status: %s", statusMsg);
    ImGui::Separator();

    if (state == NS_DISCONNECTED) {
        ImGui::InputText("Server",   serverAddr, sizeof(serverAddr));
        ImGui::InputInt ("Port",    &serverPort);
        ImGui::InputText("Username", username,   sizeof(username));
        ImGui::TextDisabled("Password not required (local test server)");
        if (ImGui::Button("Connect", ImVec2(120, 0))) {
            if (serverAddr[0] && username[0]) {
                SaveConfig();
                Connect(serverAddr, serverPort);
            }
        }
    } else {
        if (ImGui::Button("Disconnect", ImVec2(120, 0)))
            Disconnect();
    }

    ImGui::End();
}

/* ── Config ─────────────────────────────────────────────────────────────── */
