#include "net_selftest.h"
#include "serialize.h"
#include "net_protocol.h"
#include "sock_platform.h"
#include <stdio.h>
#include <string.h>

static int g_failures = 0;

static void check(bool cond, const char* what) {
    if (cond) {
        printf("  ok   %s\n", what);
    } else {
        printf("  FAIL %s\n", what);
        g_failures++;
    }
}

static void fill_segment(SegmentData* s) {
    memset(s, 0, sizeof(*s));
    s->pos1 = Vector2{1.5f, 2.5f};
    s->pos2 = Vector2{101.25f, 202.75f};
    s->ctrl0 = Vector2{31.0f, 41.0f};
    s->ctrl3 = Vector2{81.0f, 91.0f};

    s->brushFrom.rad_out_px = 7.5f;
    s->brushFrom.radInRatio = 0.25f;
    s->brushFrom.opacity    = 0.75f;
    s->brushFrom.col        = Color{10, 20, 30, 40};
    s->brushFrom.bmidx      = bmMult;
    s->brushFrom.spacing    = 0.125f;
    s->brushFrom.eraseMode  = 2;
    s->brushFrom.baseSeed   = 0x1234;

    s->brush.rad_out_px = 9.5f;
    s->brush.radInRatio = 0.5f;
    s->brush.opacity    = 1.0f;
    s->brush.col        = Color{200, 100, 50, 255};
    s->brush.bmidx      = bmScreen;
    s->brush.spacing    = 0.5f;
    s->brush.eraseMode  = 1;
    s->brush.baseSeed   = 0x4321;

    s->seed           = 0xBEEF;
    s->targetSlot     = TexSlotID{1, 7};
    s->tool           = eSmudge;
    s->seamless       = 1;
    s->pixelPerfect   = 1;
    s->isStrokeStart  = 1;
    s->userTexBucket  = 0;
    s->userTexSlot    = 3;
    s->smudgeSrcX     = 12.25f;
    s->smudgeSrcY     = 34.5f;
    s->ppBias         = 0.5f;
    s->dabOffset      = 42;
    s->initAngle      = 1.25f;
    s->pixelPerfect   = 1;
}

static void test_segment_codec(void) {
    printf("[segment]\n");
    SegmentData a;
    fill_segment(&a);

    uint8_t buf[2048];
    size_t n = Segment_Serialize(a, buf, sizeof(buf));
    check(n == Segment_WireSize(), "serialize returns wire size");
    check(n > 0 && n < sizeof(buf), "payload fits buffer");

    SegmentData b;
    check(Segment_Deserialize(&b, buf, n), "deserialize accepts payload");
    check(memcmp(&a, &b, sizeof(a)) == 0, "round-trip is byte-identical");

    check(!Segment_Deserialize(&b, buf, n - 1), "rejects truncated payload");

    uint8_t saved = buf[0];
    buf[0] = (uint8_t)(saved + 1);
    check(!Segment_Deserialize(&b, buf, n), "rejects wrong wire version");
    buf[0] = saved;

    uint8_t savedSz = buf[1];
    buf[1] = (uint8_t)(savedSz + 1);
    check(!Segment_Deserialize(&b, buf, n), "rejects brush-size mismatch");
    buf[1] = savedSz;

    check(Segment_Serialize(a, buf, n - 1) == 0, "serialize rejects short buffer");
}

static void test_action_codec(void) {
    printf("[action]\n");
    d_Action a;
    memset(&a, 0, sizeof(a));
    a.ToolID    = eBrush;
    a.startseed = 7;
    a.Noisemode = 3;
    a.layer     = 2;
    a.Stroke.pos1 = Vector2{1, 2};
    a.Stroke.pos2 = Vector2{3, 4};
    a.Stroke.pos3 = Vector2{5, 6};
    a.Stroke.pos4 = Vector2{7, 8};
    a.Brush.Realb.rad_out = 3.5f;
    a.Brush.Realb.opacity = 0.5f;
    a.Brush.Realb.col     = Color{1, 2, 3, 4};

    uint8_t buf[4096];
    size_t n = Action_Serialize(&a, buf, sizeof(buf));
    check(n > 0, "serialize returns bytes");
    check(Action_Serialize(&a, buf, n - 1) == 0, "serialize rejects short buffer");

    d_Action b;
    memset(&b, 0, sizeof(b));
    check(Action_Deserialize(&b, buf, n), "deserialize accepts payload");
    check(memcmp(&a, &b, sizeof(a)) == 0, "round-trip is byte-identical");
    check(!Action_Deserialize(&b, buf, n - 1), "rejects truncated payload");
}

static void test_laction_codec(void) {
    printf("[laction]\n");
    d_LAction a;
    memset(&a, 0, sizeof(a));
    a.ActID  = laMove;
    a.layer  = 1;
    a.layerto = 4;
    a.bm     = bmOvr;
    a.op     = 0.625f;
    a.vis    = true;
    a.rect   = Rectangle{1, 2, 3, 4};

    uint8_t buf[256];
    size_t n = LAction_Serialize(&a, buf, sizeof(buf));
    check(n > 0, "serialize returns bytes");

    d_LAction b;
    memset(&b, 0, sizeof(b));
    check(LAction_Deserialize(&b, buf, n), "deserialize accepts payload");
    check(memcmp(&a, &b, sizeof(a)) == 0, "round-trip is byte-identical");
}

static void test_auth_codec(void) {
    printf("[auth]\n");
    sAuth a;
    memset(&a, 0, sizeof(a));
    strncpy(a.uname, "PainterOne", sizeof(a.uname) - 1);
    strncpy(a.upass, "secret", sizeof(a.upass) - 1);
    a.aType    = atLogin;
    a.protoVer = (uint8_t)NET_PROTO_VER;

    uint8_t buf[1024];
    size_t n = a.Serialize(buf, sizeof(buf));
    check(n == 2 + 2 + strlen("PainterOne") + 2 + strlen("secret"), "auth payload size");

    sAuth b;
    memset(&b, 0, sizeof(b));
    check(b.Deserialize(buf, n), "auth deserializes");
    check(strcmp(a.uname, b.uname) == 0, "username survives");
    check(strcmp(a.upass, b.upass) == 0, "password survives");
    check(b.protoVer == NET_PROTO_VER, "protocol version survives");

    stUserState us;
    memset(&us, 0, sizeof(us));
    us.Ustate = suOn;
    strncpy(us.Uname, "OtherUser", sizeof(us.Uname) - 1);
    size_t un = us.Serialize(buf, sizeof(buf));
    stUserState us2;
    memset(&us2, 0, sizeof(us2));
    check(us2.Deserialize(buf, un), "user state deserializes");
    check(us2.Ustate == suOn && strcmp(us2.Uname, "OtherUser") == 0, "user state survives");
}

static void test_socket_loopback(void) {
    printf("[socket]\n");
    if (!sock_init()) {
        check(false, "sock_init");
        return;
    }

    int port = 33991;
    sock_t listener = SOCK_INVALID;
    for (; port < 34010 && listener == SOCK_INVALID; port++)
        listener = sock_listen(port);
    port--;
    check(listener != SOCK_INVALID, "listen on loopback");

    if (listener == SOCK_INVALID) {
        sock_shutdown();
        return;
    }

    sock_t client = sock_connect("127.0.0.1", port);
    check(client != SOCK_INVALID, "connect to loopback");

    sock_t server = SOCK_INVALID;
    if (client != SOCK_INVALID)
        server = sock_accept(listener);
    check(server != SOCK_INVALID, "accept connection");

    if (client != SOCK_INVALID && server != SOCK_INVALID) {
        uint8_t out[1024], in[1024];
        for (int i = 0; i < (int)sizeof(out); i++) out[i] = (uint8_t)(i * 37 + 11);
        memset(in, 0, sizeof(in));

        check(sock_send_all(client, out, sizeof(out)), "send full packet");
        check(sock_recv_all(server, in, sizeof(in)), "receive full packet");
        check(memcmp(out, in, sizeof(out)) == 0, "packet payload matches");

        memset(in, 0, sizeof(in));
        check(sock_send_all(server, out, 777), "reply partial packet");
        check(sock_recv_all(client, in, 777), "receive reply");
        check(memcmp(out, in, 777) == 0, "reply payload matches");
    }

    if (client != SOCK_INVALID) sock_disconnect(client);
    if (server != SOCK_INVALID) sock_disconnect(server);
    sock_close(listener);
    sock_shutdown();
}

bool Net_SelfTest(void) {
    g_failures = 0;
    printf("== network self-test ==\n");
    test_segment_codec();
    test_action_codec();
    test_laction_codec();
    test_auth_codec();
    test_socket_loopback();
    printf("== %s (%d failure%s) ==\n",
           g_failures == 0 ? "PASS" : "FAIL",
           g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0;
}
