# DevReport (C)

Small reusable in-game developer bug/work report overlay for C / Raylib projects.

The module is split into two independent source modules, mirroring the C# DevReport package:

- `dev_report.h` / `dev_report.c` — no game or UI dependencies. Session state, text editor state, provider hooks, capture service, and the default filesystem writer.
- `dev_report_raylib.h` / `dev_report_raylib.c` — a replaceable default Raylib renderer/input adapter plus its visual style.

Both headers are C++ compatible (`extern "C"`), and the implementation is pure C.

## Install into another project

Copy the `dev_report` folder into the project (or add its files to the build), then include:

```c
#include "dev_report.h"
#include "dev_report_raylib.h"
```

The host project supplies three required hooks:

1. `DevReportUiPathProvider` — return the current UI breadcrumb/path.
2. `DevReportArtifactProvider` — capture state artifacts (for example `ui_state.toml` and `game_state.toml`).
3. `DevReportWriter` — where reports are persisted. `DevReportFileWriter` is the default.

Optional hooks: `DevReportLogProvider` for `logs.txt`, and extra `DevReportArtifactProvider`s for screenshots or other files.

Minimal wiring:

```c
DevReportOptions options;
DevReportOptions_Init(&options);
DevReportOptions_SetOutputRoot(&options, "dev_reports");
DevReportOptions_SetAppName(&options, "My Game");
DevReportOptions_SetAppVersion(&options, "1.0");

DevReportFileWriter file_writer;
DevReportFileWriter_Init(&file_writer, &options);

DevReportUiPathProvider ui_path = { app, capture_ui_path };
DevReportArtifactProvider state = { app, capture_app_state };
DevReportWriter writer = { &file_writer, DevReportFileWriter_Write };

DevReportService service;
DevReportService_Init(&service, &options, ui_path, state, writer);

DevReportArtifactProvider screenshot = { app, capture_screenshot };
DevReportService_AddArtifactProvider(&service, screenshot);

DevReportRaylibUi ui;
DevReportStyle style;
DevReportStyle_Init(&style);
DevReportRaylibUi_Init(&ui, &style);
DevReportRaylibUi_SetFont(&ui, my_font, 22, 18, 14);

// Each frame, before handling game input:
bool consumed = DevReportRaylibUi_HandleInput(&ui, &service);
if (!consumed) {
    // handle normal game input
}

// Draw the overlay last, inside the same frame:
if (DevReportService_HasPendingSubmit(&service))
    DevReportService_CompletePendingSubmit(&service);
DevReportRaylibUi_Draw(&ui, &service.session, GetTime());
```

`RequestSubmit` hides the modal immediately and marks a pending submit. The caller finishes drawing one clean frame, then calls `CompletePendingSubmit` so the screenshot artifact captures the clean frame without the modal.

## Text editing

The note field supports:

- Click to place the cursor, drag to select.
- `Ctrl+Left` / `Ctrl+Right` word navigation.
- `Ctrl+Backspace` / `Ctrl+Delete` word deletion.
- `Shift+Left/Right/Home/End` selection.
- `Ctrl+A` select all.
- `Home` / `End` line start/end, `Ctrl+Home` / `Ctrl+End` buffer start/end.
- `Backspace`, `Delete`, `Enter` for newline, `Escape` to discard.
- UTF-8 aware cursor movement and insertion.

## Output layout

```text
dev_reports/
  bugs/<timestamp>_bug_<sequence>/
    report.toml
    ui_path.txt
    ui_state.toml
    game_state.toml
    logs.txt
    screenshot.png
  work/<timestamp>_work_<sequence>/
    ...
```

`report.toml` carries `category = "bug" | "work"`, the user note, UI path, timestamp, app metadata, and file list. Agent tooling can ingest `bugs/` or `work/` as one cohesive batch.

### Finished protocol

Keep the open queue in `bugs/` and `work/`. After an item is fixed, move its whole report folder into `finished/` without deleting it, preserving category: `finished/bugs/<report-id>/` and `finished/work/<report-id>/`. Humans review the finished folder and may delete items or move them back into the open queue. Never delete or edit `finished/` items from agent tooling.

## Replacing the Raylib UI

`DevReportSession` and `DevReportService` contain no drawing code. To use another renderer (SDL, console, web, tests), drive the same `DevReportSession_*` and `DevReportService_*` calls and draw your own badge/modal. `DevReportStyle` exposes the font and colors so a host can plug in its own pixel fonts without changing the core.
