#include "repaint.h"
#include "test_broker.h"
#include "network_broker.h"
#include "headless.h"
#include "net_selftest.h"
#include "tablet.h"
#include "platform_utils.h"
#include "platform_clipboard.h"
#include "transform_handle.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct GLFWwindow GLFWwindow;
extern "C" GLFWwindow* glfwGetCurrentContext(void);
extern "C" void glfwMakeContextCurrent(GLFWwindow*);

static pthread_t renderThread;
static pthread_mutex_t renderMutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t renderCond = PTHREAD_COND_INITIALIZER;
static volatile bool framePending = false;
static volatile bool frameComplete = true;
static volatile bool running = true;
static GLFWwindow* mainWindow = NULL;

static void* RenderLoop(void* arg) {
    AppState* state = (AppState*)arg;

    glfwMakeContextCurrent(mainWindow);

    pthread_mutex_lock(&renderMutex);
    while (running) {
        while (!framePending && running)
            pthread_cond_wait(&renderCond, &renderMutex);
        if (!running) break;
        framePending = false;
        pthread_mutex_unlock(&renderMutex);

        App_Draw(state);

        pthread_mutex_lock(&renderMutex);
        frameComplete = true;
        pthread_cond_broadcast(&renderCond);
    }
    pthread_mutex_unlock(&renderMutex);

    glfwMakeContextCurrent(NULL);
    return NULL;
}

static bool parse_hostport(const char* text, char* host, size_t hostCap, int* port) {
    if (!text || !text[0]) return false;
    const char* colon = strrchr(text, ':');
    if (!colon) {
        snprintf(host, hostCap, "%s", text);
        return true;
    }
    size_t hlen = (size_t)(colon - text);
    if (hlen >= hostCap) hlen = hostCap - 1;
    memcpy(host, text, hlen);
    host[hlen] = '\0';
    *port = atoi(colon + 1);
    return true;
}

int main(int argc, char** argv) {
    // Hide a launcher-created console immediately when running network-only.
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--headless") == 0) {
            Platform_HideOwnConsole();
            break;
        }
    }

    HeadlessOptions headless = {};
    headless.port = NET_PORT;
    headless.frames = -1;
    headless.snapshotEvery = 300;
    headless.injectFrame = -1;

    bool headlessMode = false;
    bool offscreenMode = false;
    bool sessionEnabled = true;
    char connectHost[256] = "";
    int  connectPort = NET_PORT;
    char userName[64] = "";

    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (strcmp(a, "--net-selftest") == 0) {
            return Net_SelfTest() ? 0 : 1;
        } else if (strcmp(a, "--headless") == 0) {
            headlessMode = true;
        } else if (strcmp(a, "--offscreen") == 0) {
            offscreenMode = true;
        } else if (strcmp(a, "--no-session") == 0) {
            sessionEnabled = false;
        } else if (strcmp(a, "--connect") == 0 && i + 1 < argc) {
            parse_hostport(argv[++i], connectHost, sizeof(connectHost), &connectPort);
        } else if (strcmp(a, "--host") == 0 && i + 1 < argc) {
            snprintf(connectHost, sizeof(connectHost), "%s", argv[++i]);
        } else if (strcmp(a, "--port") == 0 && i + 1 < argc) {
            connectPort = atoi(argv[++i]);
        } else if (strcmp(a, "--user") == 0 && i + 1 < argc) {
            snprintf(userName, sizeof(userName), "%s", argv[++i]);
        } else if (strcmp(a, "--frames") == 0 && i + 1 < argc) {
            headless.frames = atoi(argv[++i]);
        } else if (strcmp(a, "--snapshot") == 0 && i + 1 < argc) {
            headless.snapshotPath = argv[++i];
        } else if (strcmp(a, "--snapshot-every") == 0 && i + 1 < argc) {
            headless.snapshotEvery = atoi(argv[++i]);
        } else if (strcmp(a, "--inject-at") == 0 && i + 1 < argc) {
            headless.injectFrame = atoi(argv[++i]);
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            printf("RePaint options:\n"
                   "  --headless                no window at all; network-only client\n"
                   "  --offscreen               hidden window; draws and exports PNGs\n"
                   "  --connect HOST[:PORT]     auto-connect to a relay server\n"
                   "  --host HOST --port PORT   auto-connect (split form)\n"
                   "  --user NAME               username to authenticate with\n"
                   "  --frames N                frame budget (-1 = until closed)\n"
                   "  --snapshot PATH           export composite PNG (--offscreen only)\n"
                   "  --snapshot-every N        export every N frames (0 = only at end)\n"
                   "  --inject-at N             send a test stroke at frame N\n"
                   "  --no-session              do not load/save the session file\n"
                   "  --net-selftest            run wire/socket checks and exit\n");
            return 0;
        }
    }

    headless.host = connectHost;
    headless.port = connectPort;
    headless.user = userName;

    // True headless: never touches raylib/GLFW, so no window is created.
    if (headlessMode && !offscreenMode)
        return Headless_Run(headless);

    App_SetOffscreen(offscreenMode);
    App_SetSessionEnabled(sessionEnabled);

    AppState state = {0};
    App_Init(&state);

    if (offscreenMode) {
        int rc = Offscreen_Run(&state, headless);
        App_Close(&state);
        return rc;
    }

    if (connectHost[0]) {
        if (userName[0]) networkBroker.SetUsername(userName);
        networkBroker.Connect(connectHost, connectPort);
    }

    Tablet_Init(Platform_GetNativeWindowHandle());
    SetExitKey(KEY_NULL);
    while (!WindowShouldClose()) {
        Tablet_UpdateModulators();
        Clipboard_Update();
        bool devReportConsumed = false;
        if (!App_IsOtherDialogActive())
            devReportConsumed = App_DevReportHandleInput();
        if (!devReportConsumed && !App_IsDialogActive()) {
            UpdateUI(&state);
            viewport.broker = g_useTestBroker
                ? (ICommandBroker*)&g_testBroker
                : (ICommandBroker*)&networkBroker;
            InputState input;

            // KEY_R: repeat last transform — works globally regardless of mouse position
            if (g_activeHud == HUD_LAYER_XFORM && state.activeLayer >= 0 &&
                state.activeLayer < LayerStack_Count() && IsKeyPressed(KEY_R))
            {
                sLayerProps* lp = LayerStack_GetProps(state.activeLayer);
                TransformHandle_RepeatLast(&lp->xform, Vector2{g_pivotCursorX, g_pivotCursorY});
                layersDirty = true;
                DisplayInfoText("Repeated transform");
            }

            g_moduleStack.HandleInput(input);
        }
        App_Draw(&state);
    }

    App_Close(&state);
    return 0;
}
