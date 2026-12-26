#pragma once
/*
 * dev_report_raylib.h - default Raylib renderer/input adapter for DevReport.
 *
 * Pure C, C++ compatible. The core in dev_report.h has no Raylib dependency,
 * so this file can be replaced with another renderer without touching the
 * session/service/writer code.
 */
#ifndef DEV_REPORT_RAYLIB_H
#define DEV_REPORT_RAYLIB_H

#include "dev_report.h"
#include "raylib.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DEV_REPORT_UI_MAX_LINES 2048

typedef struct {
    float button_x;
    float button_y;
    float button_size;

    Color button_background;
    Color button_border;
    Color button_text;
    Color button_hover_border;

    Color overlay;
    Color panel;
    Color panel_border;
    Color panel_header;
    Color field;
    Color field_border;
    Color field_focus_border;
    Color title_color;
    Color text_color;
    Color muted_color;
    Color danger_color;
    Color success_color;
    Color dialog_button;
    Color dialog_button_hover;
    Color selection_color;

    int title_size;
    int body_size;
    int small_size;
    float text_spacing;

    Font font; /* texture.id == 0 -> GetFontDefault() */
    float modal_width;
    float modal_height;
} DevReportStyle;

typedef struct {
    int start;
    int end;
} DevReportWrappedLine;

typedef struct {
    DevReportStyle style;

    bool mouse_selecting;
    int repeat_key;
    float repeat_timer;
    bool consumed_input;
    int scroll_line;

    char layout_text[DEV_REPORT_MAX_NOTE + 1];
    int layout_length;
    int layout_width;
    int layout_font_size;
    int layout_line_count;
    DevReportWrappedLine layout_lines[DEV_REPORT_UI_MAX_LINES];
} DevReportRaylibUi;

void DevReportStyle_Init(DevReportStyle* style);
void DevReportRaylibUi_Init(DevReportRaylibUi* ui, const DevReportStyle* style);
void DevReportRaylibUi_SetFont(DevReportRaylibUi* ui, Font font,
                               int title_size, int body_size, int small_size);

Rectangle DevReportRaylibUi_BadgeRect(const DevReportRaylibUi* ui);
Rectangle DevReportRaylibUi_ModalRect(const DevReportRaylibUi* ui);
Rectangle DevReportRaylibUi_NoteBoxRect(const DevReportRaylibUi* ui);
Rectangle DevReportRaylibUi_DialogButtonRect(const DevReportRaylibUi* ui, int index);

bool DevReportRaylibUi_HandleInput(DevReportRaylibUi* ui, DevReportService* service);
void DevReportRaylibUi_Draw(DevReportRaylibUi* ui, const DevReportSession* session,
                            double time);
bool DevReportRaylibUi_ConsumedInput(const DevReportRaylibUi* ui);

#ifdef __cplusplus
}
#endif

#endif /* DEV_REPORT_RAYLIB_H */
