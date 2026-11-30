#ifndef HEADLESS_H
#define HEADLESS_H

#include "repaint.h"

/* Options for the automation modes. All strings are owned by the caller and
 * must stay alive for the duration of the run. */
struct HeadlessOptions {
    const char* host;          // NULL/"" = stay offline
    int         port;
    const char* user;          // NULL/"" = keep generated username
    const char* snapshotPath;  // NULL/"" = no export (offscreen only)
    int         frames;        // <0 = run until the window closes (offscreen)
                               //      or until interrupted (headless)
    int         snapshotEvery; // 0 = export only at the end (offscreen)
    int         injectFrame;   // <0 = never inject; else frame index
};

/* True headless: creates NO window and no GL context. Connects to the relay,
 * exchanges packets, and prints protocol statistics. No rendering. */
int  Headless_Run(HeadlessOptions opts);

/* Hidden-window (offscreen) renderer: no visible window, but raylib/GL is
 * initialized so strokes can be drawn and the composite exported for visual
 * comparison. */
int  Offscreen_Run(AppState* state, const HeadlessOptions& opts);

/* Queue a deterministic horizontal test stroke on the active layer and send
 * it through the active broker. Used by offscreen mode. */
void Headless_InjectTestStroke(AppState* state);

/* Send the same deterministic stroke without any AppState/GL dependency.
 * Used by true headless mode. */
void Headless_SendTestStroke(void);

#endif
