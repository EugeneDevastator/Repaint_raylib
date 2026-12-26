/*
 * dev_report_raylib.c - default Raylib UI for DevReport.
 */
#include "dev_report_raylib.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* ── Style defaults ──────────────────────────────────────────────────── */

void DevReportStyle_Init(DevReportStyle* style) {
    if (!style) return;
    memset(style, 0, sizeof(*style));
    style->button_x = 0.0f;
    style->button_y = 0.0f;
    style->button_size = 40.0f;

    /* Light theme */
    style->button_background = (Color){245, 246, 249, 255};
    style->button_border = (Color){145, 155, 170, 255};
    style->button_text = (Color){35, 55, 85, 255};
    style->button_hover_border = (Color){55, 105, 175, 255};

    style->overlay = (Color){20, 25, 35, 120};
    style->panel = (Color){248, 249, 251, 255};
    style->panel_border = (Color){150, 160, 175, 255};
    style->panel_header = (Color){224, 232, 242, 255};
    style->field = (Color){255, 255, 255, 255};
    style->field_border = (Color){180, 190, 205, 255};
    style->field_focus_border = (Color){55, 105, 175, 255};
    style->title_color = (Color){25, 45, 75, 255};
    style->text_color = (Color){25, 30, 40, 255};
    style->muted_color = (Color){105, 115, 130, 255};
    style->danger_color = (Color){190, 45, 45, 255};
    style->success_color = (Color){30, 130, 60, 255};
    style->dialog_button = (Color){230, 234, 240, 255};
    style->dialog_button_hover = (Color){208, 221, 238, 255};
    style->selection_color = (Color){120, 170, 230, 140};

    style->title_size = 44;
    style->body_size = 36;
    style->small_size = 28;
    style->text_spacing = 1.5f;
    style->font = (Font){0};
    style->modal_width = 1000.0f;
    style->modal_height = 700.0f;
}

void DevReportRaylibUi_Init(DevReportRaylibUi* ui, const DevReportStyle* style) {
    if (!ui) return;
    memset(ui, 0, sizeof(*ui));
    if (style) ui->style = *style;
    else DevReportStyle_Init(&ui->style);
    ui->layout_length = -1;
    ui->layout_width = -1;
    ui->layout_font_size = -1;
}

void DevReportRaylibUi_SetFont(DevReportRaylibUi* ui, Font font,
                               int title_size, int body_size, int small_size) {
    if (!ui) return;
    ui->style.font = font;
    if (title_size > 0) ui->style.title_size = title_size;
    if (body_size > 0) ui->style.body_size = body_size;
    if (small_size > 0) ui->style.small_size = small_size;
    ui->layout_length = -1;
}

/* ── Geometry ────────────────────────────────────────────────────────── */

static float ui_line_height(const DevReportRaylibUi* ui, int size);

static float ui_header_height(const DevReportRaylibUi* ui) {
    return (float)ui->style.title_size + 12.0f;
}

static float ui_button_height(const DevReportRaylibUi* ui) {
    return (float)ui->style.body_size + 20.0f;
}

Rectangle DevReportRaylibUi_BadgeRect(const DevReportRaylibUi* ui) {
    if (!ui) return (Rectangle){0, 0, 0, 0};
    return (Rectangle){ui->style.button_x, ui->style.button_y,
                       ui->style.button_size, ui->style.button_size};
}

Rectangle DevReportRaylibUi_ModalRect(const DevReportRaylibUi* ui) {
    if (!ui) return (Rectangle){0, 0, 0, 0};
    float w = ui->style.modal_width;
    float h = ui->style.modal_height;
    float max_w = (float)GetScreenWidth() - 40.0f;
    float max_h = (float)GetScreenHeight() - 40.0f;
    if (max_w > 0.0f && w > max_w) w = max_w;
    if (max_h > 0.0f && h > max_h) h = max_h;
    float x = roundf(((float)GetScreenWidth() - w) * 0.5f);
    float y = roundf(((float)GetScreenHeight() - h) * 0.5f);
    return (Rectangle){x, y, w, h};
}

Rectangle DevReportRaylibUi_NoteBoxRect(const DevReportRaylibUi* ui) {
    if (!ui) return (Rectangle){0, 0, 0, 0};
    Rectangle modal = DevReportRaylibUi_ModalRect(ui);
    float header_h = ui_header_height(ui);
    float prompt_h = 2.0f * ui_line_height(ui, ui->style.small_size);
    float note_y = modal.y + header_h + 8.0f + prompt_h + 8.0f;
    float button_h = ui_button_height(ui);
    float button_y = modal.y + modal.height - button_h - 24.0f;
    float error_h = 2.0f * ui_line_height(ui, ui->style.small_size);
    float h = button_y - note_y - error_h - 24.0f;
    if (h < 60.0f) h = 60.0f;
    return (Rectangle){modal.x + 28.0f, note_y, modal.width - 56.0f, h};
}

Rectangle DevReportRaylibUi_DialogButtonRect(const DevReportRaylibUi* ui, int index) {
    if (!ui) return (Rectangle){0, 0, 0, 0};
    Rectangle modal = DevReportRaylibUi_ModalRect(ui);
    float inner_x = modal.x + 28.0f;
    float inner_w = modal.width - 56.0f;
    float gap = 16.0f;
    float width = (inner_w - gap * 2.0f) / 3.0f;
    float height = ui_button_height(ui);
    float y = modal.y + modal.height - height - 24.0f;
    return (Rectangle){inner_x + (float)index * (width + gap), y, width, height};
}

/* ── Text / UTF-8 helpers ────────────────────────────────────────────── */

static Font ui_font(const DevReportRaylibUi* ui) {
    if (ui && ui->style.font.texture.id > 0) return ui->style.font;
    return GetFontDefault();
}

static float ui_measure(const DevReportRaylibUi* ui, const char* text, int size) {
    if (!text || !text[0]) return 0.0f;
    return MeasureTextEx(ui_font(ui), text, (float)size,
                         ui ? ui->style.text_spacing : 1.0f).x;
}

static float ui_line_height(const DevReportRaylibUi* ui, int size) {
    float h = MeasureTextEx(ui_font(ui), "Ag", (float)size,
                            ui ? ui->style.text_spacing : 1.0f).y;
    if (h <= 0.0f) h = (float)size + 4.0f;
    return h;
}

static void ui_draw_text(const DevReportRaylibUi* ui, const char* text,
                         float x, float y, int size, Color color) {
    if (!text || !text[0]) return;
    DrawTextEx(ui_font(ui), text, (Vector2){x, y}, (float)size,
               ui ? ui->style.text_spacing : 1.0f, color);
}

static void ui_draw_text_centered(const DevReportRaylibUi* ui, const char* text,
                                  Rectangle rect, int size, Color color) {
    if (!text) return;
    float w = ui_measure(ui, text, size);
    float h = ui_line_height(ui, size);
    float x = rect.x + (rect.width - w) * 0.5f;
    float y = rect.y + (rect.height - h) * 0.5f;
    ui_draw_text(ui, text, x, y, size, color);
}

static int ui_utf8_char_len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

static int ui_utf8_next(const char* s, int len, int pos) {
    if (pos >= len) return len;
    unsigned char c = (unsigned char)s[pos];
    int n = ui_utf8_char_len(c);
    if (pos + n > len) n = 1;
    for (int i = 1; i < n; i++) {
        if (((unsigned char)s[pos + i] & 0xC0) != 0x80) {
            n = 1;
            break;
        }
    }
    return pos + n;
}

static float ui_measure_substring(const DevReportRaylibUi* ui, const char* text,
                                  int start, int end, int size) {
    if (!text || end <= start) return 0.0f;
    int n = end - start;
    if (n > DEV_REPORT_MAX_NOTE) n = DEV_REPORT_MAX_NOTE;
    char tmp[DEV_REPORT_MAX_NOTE + 1];
    memcpy(tmp, text + start, (size_t)n);
    tmp[n] = '\0';
    return ui_measure(ui, tmp, size);
}

static bool ui_point_in(Vector2 p, Rectangle r) {
    return p.x >= r.x && p.y >= r.y &&
           p.x < r.x + r.width && p.y < r.y + r.height;
}

/* ── Wrapped line layout ─────────────────────────────────────────────── */

static int build_wrapped_lines(const DevReportRaylibUi* ui, const char* text,
                               int len, int size, float max_width,
                               DevReportWrappedLine* lines, int max_lines) {
    if (!lines || max_lines <= 0) return 0;
    if (!text || len <= 0) {
        lines[0].start = 0;
        lines[0].end = 0;
        return 1;
    }
    int line_count = 0;
    int pos = 0;
    while (pos <= len) {
        if (line_count >= max_lines) break;
        int para_end = pos;
        while (para_end < len && text[para_end] != '\n') para_end++;
        if (para_end == pos) {
            lines[line_count].start = pos;
            lines[line_count].end = pos;
            line_count++;
            if (para_end < len) {
                pos = para_end + 1;
                if (pos > len) pos = len;
                continue;
            }
            break;
        }
        int line_start = pos;
        while (line_start < para_end) {
            if (line_count >= max_lines) break;
            float width = 0.0f;
            int i = line_start;
            int line_end = line_start;
            int last_break = -1;
            while (i < para_end) {
                int next = ui_utf8_next(text, para_end, i);
                int n = next - i;
                if (n > 7) n = 7;
                char cp[8];
                memcpy(cp, text + i, (size_t)n);
                cp[n] = '\0';
                float cw = ui_measure(ui, cp, size);
                float add = (width > 0.0f ? ui->style.text_spacing : 0.0f) + cw;
                if (width + add > max_width && i > line_start) break;
                width += add;
                i = next;
                line_end = i;
                if (text[i - 1] == ' ' || text[i - 1] == '\t' || text[i - 1] == '-')
                    last_break = i;
            }
            if (i < para_end && last_break > line_start)
                line_end = last_break;
            if (line_end <= line_start)
                line_end = ui_utf8_next(text, para_end, line_start);
            lines[line_count].start = line_start;
            lines[line_count].end = line_end;
            line_count++;
            line_start = line_end;
        }
        if (para_end < len) {
            pos = para_end + 1;
            if (pos == len) {
                if (line_count < max_lines) {
                    lines[line_count].start = len;
                    lines[line_count].end = len;
                    line_count++;
                }
                break;
            }
        } else {
            break;
        }
    }
    if (line_count == 0) {
        lines[0].start = 0;
        lines[0].end = 0;
        line_count = 1;
    }
    return line_count;
}

static void ensure_layout(DevReportRaylibUi* ui, const DevReportSession* session) {
    if (!ui || !session) return;
    Rectangle note_box = DevReportRaylibUi_NoteBoxRect(ui);
    int text_width = (int)(note_box.width - 32.0f);
    if (text_width < 20) text_width = 20;
    int font_size = ui->style.body_size;
    bool changed = ui->layout_length != session->length ||
                   ui->layout_width != text_width ||
                   ui->layout_font_size != font_size ||
                   strcmp(ui->layout_text, session->text) != 0;
    if (!changed) return;
    ui->layout_length = session->length;
    ui->layout_width = text_width;
    ui->layout_font_size = font_size;
    memcpy(ui->layout_text, session->text, (size_t)session->length + 1);
    ui->layout_line_count = build_wrapped_lines(
        ui, session->text, session->length, font_size,
        (float)text_width, ui->layout_lines, DEV_REPORT_UI_MAX_LINES);
}

static int line_for_index(const DevReportRaylibUi* ui, int index) {
    int count = ui->layout_line_count;
    if (count <= 0) return 0;
    for (int i = 0; i < count; i++) {
        int s = ui->layout_lines[i].start;
        int e = ui->layout_lines[i].end;
        if (index >= s && index < e) return i;
        if (index == e) {
            if (i == count - 1) return i;
            if (ui->layout_lines[i + 1].start != e) return i;
        }
    }
    return count - 1;
}

static int visible_line_count(const DevReportRaylibUi* ui) {
    Rectangle note_box = DevReportRaylibUi_NoteBoxRect(ui);
    float line_h = ui_line_height(ui, ui->style.body_size);
    if (line_h <= 0.0f) line_h = 1.0f;
    int visible = (int)((note_box.height - 32.0f) / line_h);
    if (visible < 1) visible = 1;
    return visible;
}

static void ensure_cursor_visible(DevReportRaylibUi* ui, const DevReportSession* session) {
    if (!ui || !session) return;
    int visible = visible_line_count(ui);
    int max_scroll = ui->layout_line_count - visible;
    if (max_scroll < 0) max_scroll = 0;
    if (ui->scroll_line < 0) ui->scroll_line = 0;
    if (ui->scroll_line > max_scroll) ui->scroll_line = max_scroll;
    int cursor_line = line_for_index(ui, session->cursor);
    if (cursor_line < ui->scroll_line) ui->scroll_line = cursor_line;
    if (cursor_line >= ui->scroll_line + visible)
        ui->scroll_line = cursor_line - visible + 1;
    if (ui->scroll_line < 0) ui->scroll_line = 0;
    if (ui->scroll_line > max_scroll) ui->scroll_line = max_scroll;
}

static int index_for_mouse(const DevReportRaylibUi* ui, const DevReportSession* session,
                           Vector2 mouse) {
    Rectangle note_box = DevReportRaylibUi_NoteBoxRect(ui);
    float text_x = note_box.x + 16.0f;
    float text_y = note_box.y + 16.0f;
    float line_h = ui_line_height(ui, ui->style.body_size);
    if (line_h <= 0.0f) line_h = 1.0f;
    int visible = visible_line_count(ui);
    int line_idx = (int)((mouse.y - text_y) / line_h) + ui->scroll_line;
    if (mouse.y < text_y) line_idx = ui->scroll_line;
    if (line_idx < ui->scroll_line) line_idx = ui->scroll_line;
    if (line_idx >= ui->scroll_line + visible)
        line_idx = ui->scroll_line + visible - 1;
    if (line_idx < 0) line_idx = 0;
    if (line_idx >= ui->layout_line_count)
        line_idx = ui->layout_line_count - 1;
    if (line_idx < 0) return 0;
    DevReportWrappedLine line = ui->layout_lines[line_idx];
    if (line.start == line.end) return line.start;
    float local_x = mouse.x - text_x;
    if (local_x <= 0.0f) return line.start;
    int i = line.start;
    while (i < line.end) {
        int next = ui_utf8_next(session->text, line.end, i);
        float x0 = ui_measure_substring(ui, session->text, line.start, i,
                                        ui->style.body_size);
        float x1 = ui_measure_substring(ui, session->text, line.start, next,
                                        ui->style.body_size);
        if (local_x < (x0 + x1) * 0.5f) return i;
        i = next;
    }
    return line.end;
}

/* ── Input ───────────────────────────────────────────────────────────── */

static void ui_handle_edit_key(DevReportRaylibUi* ui, DevReportSession* session,
                               int key, bool ctrl, bool shift) {
    (void)ui;
    switch (key) {
        case KEY_BACKSPACE:
            if (ctrl) DevReportSession_BackspaceWord(session);
            else DevReportSession_Backspace(session);
            break;
        case KEY_DELETE:
            if (ctrl) DevReportSession_DeleteWord(session);
            else DevReportSession_Delete(session);
            break;
        case KEY_LEFT:
            if (ctrl) DevReportSession_MoveWordLeft(session, shift);
            else DevReportSession_MoveLeft(session, shift);
            break;
        case KEY_RIGHT:
            if (ctrl) DevReportSession_MoveWordRight(session, shift);
            else DevReportSession_MoveRight(session, shift);
            break;
        case KEY_HOME:
            if (ctrl) DevReportSession_SetCursor(session, 0, shift);
            else DevReportSession_MoveHome(session, shift);
            break;
        case KEY_END:
            if (ctrl) DevReportSession_SetCursor(session, session->length, shift);
            else DevReportSession_MoveEnd(session, shift);
            break;
        default:
            break;
    }
}

bool DevReportRaylibUi_HandleInput(DevReportRaylibUi* ui, DevReportService* service) {
    if (!ui) return false;
    ui->consumed_input = false;
    if (!service) return false;
    DevReportSession* session = &service->session;
    Vector2 mouse = GetMousePosition();
    bool left_pressed = IsMouseButtonPressed(MOUSE_LEFT_BUTTON);
    bool left_down = IsMouseButtonDown(MOUSE_LEFT_BUTTON);
    bool left_released = IsMouseButtonReleased(MOUSE_LEFT_BUTTON);

    if (session->is_open) {
        ui->consumed_input = true;
        bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
        bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        bool alt = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);

        int c;
        while ((c = GetCharPressed()) > 0) {
            if (c >= 32 && c != 127 && !(ctrl && !alt))
                DevReportSession_AppendChar(session, (uint32_t)c);
        }

        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))
            DevReportSession_AppendChar(session, '\n');

        if (IsKeyPressed(KEY_ESCAPE)) {
            DevReportSession_Cancel(session);
            ui->mouse_selecting = false;
            ui->repeat_key = 0;
            return true;
        }
        if (ctrl && IsKeyPressed(KEY_A))
            DevReportSession_SelectAll(session);

        static const int repeat_keys[] = {
            KEY_BACKSPACE, KEY_DELETE, KEY_LEFT, KEY_RIGHT
        };
        for (int i = 0; i < 4; i++) {
            if (IsKeyPressed(repeat_keys[i])) {
                ui_handle_edit_key(ui, session, repeat_keys[i], ctrl, shift);
                ui->repeat_key = repeat_keys[i];
                ui->repeat_timer = 0.5f;
            }
        }
        if (IsKeyPressed(KEY_HOME))
            ui_handle_edit_key(ui, session, KEY_HOME, ctrl, shift);
        if (IsKeyPressed(KEY_END))
            ui_handle_edit_key(ui, session, KEY_END, ctrl, shift);

        if (ui->repeat_key != 0 && IsKeyDown(ui->repeat_key)) {
            ui->repeat_timer -= GetFrameTime();
            if (ui->repeat_timer <= 0.0f) {
                ui_handle_edit_key(ui, session, ui->repeat_key, ctrl, shift);
                ui->repeat_timer = 0.05f;
            }
        } else {
            ui->repeat_key = 0;
        }

        if (left_pressed) {
            if (ui_point_in(mouse, DevReportRaylibUi_NoteBoxRect(ui))) {
                ensure_layout(ui, session);
                int pos = index_for_mouse(ui, session, mouse);
                DevReportSession_SetCursor(session, pos, shift);
                ui->mouse_selecting = true;
            } else if (ui_point_in(mouse, DevReportRaylibUi_DialogButtonRect(ui, 0))) {
                DevReportService_RequestSubmit(service, DEV_REPORT_CATEGORY_BUG);
                ui->mouse_selecting = false;
                ui->repeat_key = 0;
                return true;
            } else if (ui_point_in(mouse, DevReportRaylibUi_DialogButtonRect(ui, 1))) {
                DevReportService_RequestSubmit(service, DEV_REPORT_CATEGORY_WORK);
                ui->mouse_selecting = false;
                ui->repeat_key = 0;
                return true;
            } else if (ui_point_in(mouse, DevReportRaylibUi_DialogButtonRect(ui, 2))) {
                DevReportSession_Cancel(session);
                ui->mouse_selecting = false;
                ui->repeat_key = 0;
                return true;
            } else {
                ui->mouse_selecting = false;
            }
        } else if (left_down && ui->mouse_selecting) {
            ensure_layout(ui, session);
            int pos = index_for_mouse(ui, session, mouse);
            DevReportSession_SetCursor(session, pos, true);
        }
        if (left_released) ui->mouse_selecting = false;
        return true;
    }

    if (left_pressed && ui_point_in(mouse, DevReportRaylibUi_BadgeRect(ui))) {
        DevReportSession_Open(session);
        ui->mouse_selecting = false;
        ui->repeat_key = 0;
        ui->scroll_line = 0;
        ui->layout_length = -1;
        ui->consumed_input = true;
        return true;
    }
    return false;
}

bool DevReportRaylibUi_ConsumedInput(const DevReportRaylibUi* ui) {
    return ui && ui->consumed_input;
}

/* ── Drawing ─────────────────────────────────────────────────────────── */

static void ui_draw_panel(const DevReportRaylibUi* ui, Rectangle rect, const char* title) {
    DrawRectangleRec(rect, ui->style.panel);
    DrawRectangleLinesEx(rect, 1.0f, ui->style.panel_border);
    float header_h = ui_header_height(ui);
    DrawRectangle((int)rect.x + 1, (int)rect.y + 1,
                  (int)rect.width - 2, (int)header_h, ui->style.panel_header);
    ui_draw_text(ui, title, rect.x + 14.0f, rect.y + 6.0f,
                 ui->style.title_size, ui->style.title_color);
}

static void ui_draw_wrapped(const DevReportRaylibUi* ui, const char* text,
                            float x, float y, float width, int size,
                            Color color, int max_lines) {
    if (!text || !text[0] || max_lines <= 0) return;
    DevReportWrappedLine lines[8];
    if (max_lines > 8) max_lines = 8;
    int count = build_wrapped_lines(ui, text, (int)strlen(text), size, width,
                                    lines, max_lines);
    float line_h = ui_line_height(ui, size);
    for (int i = 0; i < count && i < max_lines; i++) {
        int n = lines[i].end - lines[i].start;
        if (n <= 0) continue;
        char tmp[DEV_REPORT_MAX_NOTE + 1];
        if (n > DEV_REPORT_MAX_NOTE) n = DEV_REPORT_MAX_NOTE;
        memcpy(tmp, text + lines[i].start, (size_t)n);
        tmp[n] = '\0';
        ui_draw_text(ui, tmp, x, y + (float)i * line_h, size, color);
    }
}

static void ui_draw_badge(const DevReportRaylibUi* ui) {
    Rectangle rect = DevReportRaylibUi_BadgeRect(ui);
    Vector2 mouse = GetMousePosition();
    bool hover = ui_point_in(mouse, rect);
    DrawRectangleRec(rect, ui->style.button_background);
    DrawRectangleLinesEx(rect, 1.0f,
                         hover ? ui->style.button_hover_border : ui->style.button_border);
    ui_draw_text_centered(ui, "B", rect, ui->style.small_size,
                          hover ? ui->style.button_hover_border : ui->style.button_text);
}

static void ui_draw_dialog_button(const DevReportRaylibUi* ui, int index,
                                  const char* label) {
    Rectangle rect = DevReportRaylibUi_DialogButtonRect(ui, index);
    Vector2 mouse = GetMousePosition();
    bool hover = ui_point_in(mouse, rect);
    DrawRectangleRec(rect, hover ? ui->style.dialog_button_hover : ui->style.dialog_button);
    DrawRectangleLinesEx(rect, 1.0f,
                         hover ? ui->style.button_hover_border : ui->style.panel_border);
    ui_draw_text_centered(ui, label, rect, ui->style.body_size,
                          hover ? ui->style.button_hover_border : ui->style.text_color);
}

static void ui_draw_notice(const DevReportRaylibUi* ui, const char* notice) {
    if (!notice || !notice[0]) return;
    int size = ui->style.small_size;
    float width = ui_measure(ui, notice, size) + 20.0f;
    if (width < 160.0f) width = 160.0f;
    float max_width = (float)GetScreenWidth() - 48.0f;
    if (max_width > 760.0f) max_width = 760.0f;
    if (width > max_width) width = max_width;
    Rectangle rect = {ui->style.button_x + ui->style.button_size + 8.0f,
                      ui->style.button_y, width, ui->style.button_size};
    DrawRectangleRec(rect, ui->style.panel);
    DrawRectangleLinesEx(rect, 1.0f, ui->style.panel_border);

    char fitted[256];
    if (ui_measure(ui, notice, size) <= rect.width - 16.0f) {
        snprintf(fitted, sizeof(fitted), "%s", notice);
    } else {
        size_t len = strlen(notice);
        if (len >= sizeof(fitted)) len = sizeof(fitted) - 1;
        memcpy(fitted, notice, len);
        fitted[len] = '\0';
        while (len > 0 && ui_measure(ui, fitted, size) > rect.width - 16.0f) {
            fitted[--len] = '\0';
        }
        if (len + 3 < sizeof(fitted)) {
            memcpy(fitted + len, "...", 4);
        }
    }
    float line_h = ui_line_height(ui, size);
    ui_draw_text(ui, fitted, rect.x + 8.0f,
                 rect.y + (rect.height - line_h) * 0.5f, size,
                 ui->style.success_color);
}

static void ui_draw_modal(DevReportRaylibUi* ui, const DevReportSession* session,
                          double time) {
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), ui->style.overlay);
    Rectangle modal = DevReportRaylibUi_ModalRect(ui);
    ui_draw_panel(ui, modal, "DEVELOPER BUG / WORK REPORT");

    const char* prompt =
        "Describe the bug or work item. UI path, app state, screenshot and recent logs are attached automatically.";
    ui_draw_wrapped(ui, prompt, modal.x + 28.0f,
                    modal.y + ui_header_height(ui) + 8.0f,
                    modal.width - 56.0f, ui->style.small_size,
                    ui->style.muted_color, 2);

    Rectangle note_box = DevReportRaylibUi_NoteBoxRect(ui);
    DrawRectangleRec(note_box, ui->style.field);
    DrawRectangleLinesEx(note_box, 1.0f, ui->style.field_focus_border);

    ensure_layout(ui, session);
    ensure_cursor_visible(ui, session);

    float text_x = note_box.x + 16.0f;
    float text_y = note_box.y + 16.0f;
    float line_h = ui_line_height(ui, ui->style.body_size);
    int visible = visible_line_count(ui);
    int max_scroll = ui->layout_line_count - visible;
    if (max_scroll < 0) max_scroll = 0;
    if (ui->scroll_line < 0) ui->scroll_line = 0;
    if (ui->scroll_line > max_scroll) ui->scroll_line = max_scroll;

    int sel_start = -1, sel_end = -1;
    if (DevReportSession_HasSelection(session))
        DevReportSession_GetSelection(session, &sel_start, &sel_end);

    if (session->length == 0) {
        ui_draw_text(ui, "Type your note here...", text_x, text_y,
                     ui->style.body_size, ui->style.muted_color);
    }

    for (int i = ui->scroll_line;
         i < ui->layout_line_count && i < ui->scroll_line + visible; i++) {
        DevReportWrappedLine line = ui->layout_lines[i];
        float y = text_y + (float)(i - ui->scroll_line) * line_h;

        if (sel_start >= 0 && sel_end > sel_start) {
            int s = line.start > sel_start ? line.start : sel_start;
            int e = line.end < sel_end ? line.end : sel_end;
            if (s < e) {
                float x0 = text_x + ui_measure_substring(ui, session->text,
                                                         line.start, s,
                                                         ui->style.body_size);
                float x1 = text_x + ui_measure_substring(ui, session->text,
                                                         line.start, e,
                                                         ui->style.body_size);
                DrawRectangleRec((Rectangle){x0, y, x1 - x0, line_h},
                                 ui->style.selection_color);
            } else if (line.start == line.end &&
                       sel_start <= line.start && sel_end > line.start) {
                float sw = ui_measure(ui, " ", ui->style.body_size);
                DrawRectangleRec((Rectangle){text_x, y, sw, line_h},
                                 ui->style.selection_color);
            }
        }

        int n = line.end - line.start;
        if (n > 0) {
            char tmp[DEV_REPORT_MAX_NOTE + 1];
            if (n > DEV_REPORT_MAX_NOTE) n = DEV_REPORT_MAX_NOTE;
            memcpy(tmp, session->text + line.start, (size_t)n);
            tmp[n] = '\0';
            ui_draw_text(ui, tmp, text_x, y, ui->style.body_size,
                         ui->style.text_color);
        }
    }

    if (((int)(time * 2.0) & 1) == 0) {
        int cursor_line = line_for_index(ui, session->cursor);
        if (cursor_line >= ui->scroll_line &&
            cursor_line < ui->scroll_line + visible) {
            DevReportWrappedLine line = ui->layout_lines[cursor_line];
            int c = session->cursor;
            if (c < line.start) c = line.start;
            if (c > line.end) c = line.end;
            float cx = text_x + ui_measure_substring(ui, session->text,
                                                     line.start, c,
                                                     ui->style.body_size);
            float cy = text_y + (float)(cursor_line - ui->scroll_line) * line_h;
            DrawRectangle((int)cx, (int)cy, 3, (int)line_h, ui->style.text_color);
        }
    }

    if (ui->layout_line_count > visible) {
        float track_x = note_box.x + note_box.width - 14.0f;
        float track_y = note_box.y + 8.0f;
        float track_h = note_box.height - 16.0f;
        float thumb_h = track_h * (float)visible / (float)ui->layout_line_count;
        if (thumb_h < 40.0f) thumb_h = 40.0f;
        float thumb_y = track_y;
        if (max_scroll > 0)
            thumb_y += (track_h - thumb_h) * (float)ui->scroll_line / (float)max_scroll;
        DrawRectangleRec((Rectangle){track_x, track_y, 8.0f, track_h},
                         ui->style.field_border);
        DrawRectangleRec((Rectangle){track_x, thumb_y, 8.0f, thumb_h},
                         ui->style.muted_color);
    }

    if (session->error_message[0]) {
        ui_draw_wrapped(ui, session->error_message,
                        modal.x + 28.0f, note_box.y + note_box.height + 12.0f,
                        modal.width - 56.0f, ui->style.small_size,
                        ui->style.danger_color, 2);
    }

    ui_draw_dialog_button(ui, 0, "SUBMIT BUG");
    ui_draw_dialog_button(ui, 1, "SUBMIT WORK");
    ui_draw_dialog_button(ui, 2, "DISCARD");
}

void DevReportRaylibUi_Draw(DevReportRaylibUi* ui, const DevReportSession* session,
                            double time) {
    if (!ui || !session) return;
    ui_draw_badge(ui);
    if (session->is_open) {
        ui_draw_modal(ui, session, time);
    } else if (DevReportSession_HasActiveNotice(session)) {
        ui_draw_notice(ui, DevReportSession_GetNotice(session));
    }
}
