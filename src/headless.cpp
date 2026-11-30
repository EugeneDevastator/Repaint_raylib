#include "headless.h"
#include "network_broker.h"
#include "StrokeThrottle.h"
#include "stroke_engine.h"
#include "layerstack.h"
#include "texture_manager.h"
#include <stdio.h>
#include <string.h>
#include <chrono>
#include <thread>

/* Build the deterministic horizontal stroke used by both automation modes. */
static void make_test_segment(SegmentData* seg, TexSlotID slot) {
    DabBrush cb;
    memset(&cb, 0, sizeof(cb));
    cb.rad_out_px = 12.0f;
    cb.radInRatio = 1.0f;
    cb.scale_x    = 1.0f;
    cb.scale_y    = 1.0f;
    cb.opacity    = 1.0f;
    cb.col        = BLACK;
    cb.bmidx      = bmGamma;
    cb.spacing    = 0.25f;

    memset(seg, 0, sizeof(*seg));
    seg->pos1  = Vector2{80.0f,  300.0f};
    seg->pos2  = Vector2{480.0f, 300.0f};
    seg->ctrl0 = Vector2{80.0f + 133.3f, 300.0f};
    seg->ctrl3 = Vector2{480.0f - 133.3f, 300.0f};
    seg->brushFrom = cb;
    seg->brush     = cb;
    seg->seed      = 1234;
    seg->tool      = eBrush;
    seg->seamless  = 0;
    seg->pixelPerfect  = 0;
    seg->isStrokeStart = 1;
    seg->ppBias     = -1.0f;
    seg->smudgeSrcX = seg->pos1.x;
    seg->smudgeSrcY = seg->pos1.y;
    seg->targetSlot = slot;
    seg->userTexBucket = 0xFF;
    seg->userTexSlot   = 0xFF;
}

void Headless_InjectTestStroke(AppState* state) {
    if (!state) return;
    int layer = state->activeLayer;
    if (layer < 0 || layer >= LayerStack_Count()) layer = 0;
    if (LayerStack_Count() <= 0) return;

    SegmentData seg;
    make_test_segment(&seg, LayerStack_GetSlotID(layer));

    if (g_throttle) g_throttle->Push(seg);
    if (g_broker)   g_broker->on_segment(seg);
}

void Headless_SendTestStroke(void) {
    SegmentData seg;
    make_test_segment(&seg, TexSlotID{TM_BUCKET_LAYER, 0});
    networkBroker.on_segment(seg);
}

/* ── True headless: no window, no GL, network only ─────────────────────── */

int Headless_Run(HeadlessOptions opts) {
    networkBroker.persistConfig = false;
    networkBroker.verboseNet = true;

    if (!opts.host || !opts.host[0]) {
        fprintf(stderr, "[headless] no --connect host:port given\n");
        return 1;
    }
    if (opts.user && opts.user[0]) networkBroker.SetUsername(opts.user);

    if (networkBroker.Connect(opts.host, opts.port)) {
        fprintf(stderr, "[headless] connecting to %s:%d as %s (no window)\n",
                opts.host, opts.port, networkBroker.username);
    } else {
        fprintf(stderr, "[headless] connect failed: %s\n", networkBroker.statusMsg);
    }

    int frame = 0;
    bool injected = false;
    while (opts.frames < 0 || frame < opts.frames) {
        networkBroker.poll(NULL);

        if (opts.injectFrame >= 0 && !injected &&
            frame >= opts.injectFrame && networkBroker.IsConnected()) {
            fprintf(stderr, "[headless] sending test stroke at frame %d\n", frame);
            Headless_SendTestStroke();
            injected = true;
        }

        if (frame % 120 == 0) {
            fprintf(stderr,
                    "[headless] frame %d state=%d rx_segments=%u rx_actions=%u rx_layer=%u rx_bytes=%llu\n",
                    frame, (int)networkBroker.state,
                    (unsigned)networkBroker.rxSegments,
                    (unsigned)networkBroker.rxActions,
                    (unsigned)networkBroker.rxLayerActions,
                    (unsigned long long)networkBroker.rxPayloadBytes);
        }

        frame++;
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }

    fprintf(stderr,
            "[headless] done after %d frames: state=%d rx_segments=%u "
            "rx_actions=%u rx_layer=%u rx_bytes=%llu\n",
            frame, (int)networkBroker.state,
            (unsigned)networkBroker.rxSegments,
            (unsigned)networkBroker.rxActions,
            (unsigned)networkBroker.rxLayerActions,
            (unsigned long long)networkBroker.rxPayloadBytes);

    networkBroker.Disconnect();
    return 0;
}

/* ── Offscreen: hidden window + GL, draws and exports composites ───────── */

int Offscreen_Run(AppState* state, const HeadlessOptions& opts) {
    if (!state) return 1;

    if (opts.host && opts.host[0]) {
        if (opts.user && opts.user[0]) networkBroker.SetUsername(opts.user);
        // Do not overwrite the interactive instance's repaint.ini.
        networkBroker.persistConfig = false;
        if (networkBroker.Connect(opts.host, opts.port)) {
            fprintf(stderr, "[offscreen] connecting to %s:%d as %s\n",
                    opts.host, opts.port, networkBroker.username);
        } else {
            fprintf(stderr, "[offscreen] connect failed: %s\n", networkBroker.statusMsg);
        }
    }

    int frame = 0;
    bool injected = false;
    while (opts.frames < 0 || frame < opts.frames) {
        if (!IsWindowReady()) break;

        networkBroker.poll(state);

        if (opts.injectFrame >= 0 && !injected &&
            frame >= opts.injectFrame && networkBroker.IsConnected()) {
            fprintf(stderr, "[offscreen] injecting test stroke at frame %d\n", frame);
            Headless_InjectTestStroke(state);
            injected = true;
        }

        if (g_throttle) g_throttle->DrawPending(state);

        if (opts.snapshotPath && opts.snapshotPath[0] &&
            opts.snapshotEvery > 0 && frame > 0 && frame % opts.snapshotEvery == 0) {
            if (App_ExportComposite(opts.snapshotPath))
                fprintf(stderr, "[offscreen] snapshot frame %d -> %s\n", frame, opts.snapshotPath);
        }

        if (frame > 0 && frame % 300 == 0)
            fprintf(stderr, "[offscreen] frame %d state=%d\n", frame, (int)networkBroker.state);

        frame++;
        WaitTime(1.0 / 240.0);
    }

    if (opts.snapshotPath && opts.snapshotPath[0])
        App_ExportComposite(opts.snapshotPath);

    fprintf(stderr, "[offscreen] finished after %d frames\n", frame);
    return 0;
}
