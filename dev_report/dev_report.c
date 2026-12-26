/*
 * dev_report.c - pure C developer bug/work report core implementation.
 */
#include "dev_report.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

/* ── Small helpers ───────────────────────────────────────────────────── */

static void dr_copy(char* dst, size_t dst_size, const char* src) {
    if (!dst || dst_size == 0) return;
    if (!src) src = "";
    size_t n = strlen(src);
    if (n >= dst_size) n = dst_size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void dr_append(char* dst, size_t dst_size, const char* src) {
    if (!dst || dst_size == 0 || !src) return;
    size_t len = strlen(dst);
    if (len + 1 >= dst_size) return;
    dr_copy(dst + len, dst_size - len, src);
}

static void dr_build_numbered_name(char* out, size_t out_size,
                                  const char* stem, int number, const char* ext) {
    if (!out || out_size == 0) return;
    char num[32];
    snprintf(num, sizeof(num), "_%d", number);
    size_t sl = stem ? strlen(stem) : 0;
    size_t nl = strlen(num);
    size_t el = ext ? strlen(ext) : 0;
    if (sl + nl + el >= out_size) {
        size_t max_stem = out_size > nl + el + 1 ? out_size - nl - el - 1 : 0;
        if (sl > max_stem) sl = max_stem;
    }
    size_t pos = 0;
    if (sl > 0) { memcpy(out + pos, stem, sl); pos += sl; }
    memcpy(out + pos, num, nl); pos += nl;
    if (el > 0) { memcpy(out + pos, ext, el); pos += el; }
    out[pos] = '\0';
}

static bool dr_is_space(char c) {
    return isspace((unsigned char)c) != 0;
}

static bool dr_is_whitespace_only(const char* s) {
    if (!s) return true;
    while (*s) {
        if (!dr_is_space(*s)) return false;
        s++;
    }
    return true;
}

static void dr_trim_copy(const char* src, char* dst, size_t dst_size) {
    if (!dst || dst_size == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    const char* start = src;
    while (*start && dr_is_space(*start)) start++;
    const char* end = start + strlen(start);
    while (end > start && dr_is_space(end[-1])) end--;
    size_t n = (size_t)(end - start);
    if (n >= dst_size) n = dst_size - 1;
    memcpy(dst, start, n);
    dst[n] = '\0';
}

static int dr_strcasecmp(const char* a, const char* b) {
    if (!a) a = "";
    if (!b) b = "";
    for (;;) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        if (ca == 0) return 0;
        a++;
        b++;
    }
}

static const char* dr_basename(const char* path) {
    if (!path) return "";
    const char* last = path;
    for (const char* p = path; *p; p++) {
        if (*p == '/' || *p == '\\') last = p + 1;
    }
    return last;
}

static void dr_split_ext(const char* name, char* stem, size_t stem_size,
                         char* ext, size_t ext_size) {
    const char* dot = strrchr(name, '.');
    if (dot && dot != name) {
        size_t sl = (size_t)(dot - name);
        if (sl >= stem_size) sl = stem_size - 1;
        memcpy(stem, name, sl);
        stem[sl] = '\0';
        dr_copy(ext, ext_size, dot);
    } else {
        dr_copy(stem, stem_size, name);
        ext[0] = '\0';
    }
}

/* ── UTF-8 helpers ───────────────────────────────────────────────────── */

static int dr_utf8_char_len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

static int dr_utf8_next(const char* s, int len, int pos) {
    if (pos >= len) return len;
    unsigned char c = (unsigned char)s[pos];
    int n = dr_utf8_char_len(c);
    if (pos + n > len) n = 1;
    for (int i = 1; i < n; i++) {
        if (((unsigned char)s[pos + i] & 0xC0) != 0x80) {
            n = 1;
            break;
        }
    }
    return pos + n;
}

static int dr_utf8_prev(const char* s, int pos) {
    if (pos <= 0) return 0;
    int i = pos - 1;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
    return i;
}

static int dr_utf8_encode(uint32_t cp, char out[4]) {
    if (cp <= 0x7F) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp <= 0x7FF) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp <= 0xFFFF) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    if (cp <= 0x10FFFF) {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    return 0;
}

static bool dr_is_word_byte(unsigned char c) {
    return isalnum(c) != 0 || c == '_' || c >= 0x80;
}

/* ── Options ─────────────────────────────────────────────────────────── */

void DevReportOptions_Init(DevReportOptions* options) {
    if (!options) return;
    memset(options, 0, sizeof(*options));
    dr_copy(options->output_root, sizeof(options->output_root), "dev_reports");
    options->max_note_length = DEV_REPORT_MAX_NOTE;
}

void DevReportOptions_SetOutputRoot(DevReportOptions* options, const char* root) {
    if (!options) return;
    dr_copy(options->output_root, sizeof(options->output_root),
            (root && root[0]) ? root : "dev_reports");
}

void DevReportOptions_SetAppName(DevReportOptions* options, const char* name) {
    if (!options) return;
    dr_copy(options->app_name, sizeof(options->app_name), name);
}

void DevReportOptions_SetAppVersion(DevReportOptions* options, const char* version) {
    if (!options) return;
    dr_copy(options->app_version, sizeof(options->app_version), version);
}

/* ── Artifact list ───────────────────────────────────────────────────── */

void DevReportArtifactList_Init(DevReportArtifactList* list) {
    if (!list) return;
    memset(list, 0, sizeof(*list));
}

void DevReportArtifactList_Free(DevReportArtifactList* list) {
    if (!list) return;
    for (int i = 0; i < list->count; i++) {
        free(list->items[i].bytes);
        list->items[i].bytes = NULL;
        list->items[i].size = 0;
    }
    list->count = 0;
}

bool DevReportArtifactList_AddBinary(DevReportArtifactList* list,
                                     const char* file_name,
                                     const unsigned char* bytes, size_t size,
                                     const char* content_type) {
    if (!list || list->count >= DEV_REPORT_MAX_ARTIFACTS) return false;
    if (!file_name || !file_name[0]) return false;
    DevReportArtifact* a = &list->items[list->count];
    memset(a, 0, sizeof(*a));
    dr_copy(a->file_name, sizeof(a->file_name), file_name);
    a->size = size;
    a->bytes = (unsigned char*)malloc(size > 0 ? size : 1);
    if (!a->bytes) return false;
    if (size > 0 && bytes) memcpy(a->bytes, bytes, size);
    dr_copy(a->content_type, sizeof(a->content_type),
            (content_type && content_type[0]) ? content_type : "application/octet-stream");
    list->count++;
    return true;
}

bool DevReportArtifactList_AddText(DevReportArtifactList* list,
                                   const char* file_name, const char* text) {
    if (!text) text = "";
    return DevReportArtifactList_AddBinary(list, file_name,
                                           (const unsigned char*)text,
                                           strlen(text), "text/plain");
}

bool DevReportArtifactList_AddCopy(DevReportArtifactList* list,
                                   const DevReportArtifact* artifact) {
    if (!artifact) return false;
    return DevReportArtifactList_AddBinary(list, artifact->file_name,
                                           artifact->bytes, artifact->size,
                                           artifact->content_type);
}

void DevReportArtifactList_MakeUniqueNames(DevReportArtifactList* list) {
    if (!list) return;
    char used[DEV_REPORT_MAX_ARTIFACTS + 2][256];
    int used_count = 0;
    dr_copy(used[used_count++], sizeof(used[0]), "report.toml");
    dr_copy(used[used_count++], sizeof(used[0]), "ui_path.txt");

    int write_index = 0;
    for (int i = 0; i < list->count; i++) {
        DevReportArtifact* a = &list->items[i];
        const char* base = dr_basename(a->file_name);
        if (!base || !base[0]) {
            free(a->bytes);
            a->bytes = NULL;
            continue;
        }
        char candidate[256];
        dr_copy(candidate, sizeof(candidate), base);
        int n = 2;
        for (;;) {
            bool found = false;
            for (int u = 0; u < used_count; u++) {
                if (dr_strcasecmp(used[u], candidate) == 0) {
                    found = true;
                    break;
                }
            }
            if (!found) break;
            char stem[256], ext[64];
            dr_split_ext(base, stem, sizeof(stem), ext, sizeof(ext));
            dr_build_numbered_name(candidate, sizeof(candidate), stem, n++, ext);
        }
        dr_copy(a->file_name, sizeof(a->file_name), candidate);
        if (used_count < (int)(sizeof(used) / sizeof(used[0]))) {
            dr_copy(used[used_count++], sizeof(used[0]), candidate);
        }
        if (write_index != i) {
            list->items[write_index] = *a;
            memset(a, 0, sizeof(*a));
        }
        write_index++;
    }
    list->count = write_index;
}

/* ── Session / text editor ───────────────────────────────────────────── */

static void dr_session_clear_error(DevReportSession* s) {
    if (s) s->error_message[0] = '\0';
}

static void dr_session_delete_range(DevReportSession* s, int start, int end) {
    if (!s) return;
    if (start < 0) start = 0;
    if (end > s->length) end = s->length;
    if (start >= end) return;
    int removed = end - start;
    memmove(s->text + start, s->text + end,
            (size_t)(s->length - end + 1));
    s->length -= removed;
    s->cursor = start;
    s->selection_anchor = -1;
    dr_session_clear_error(s);
}

static bool dr_session_delete_selection(DevReportSession* s) {
    if (!s || s->selection_anchor < 0 || s->selection_anchor == s->cursor)
        return false;
    int start = s->selection_anchor < s->cursor ? s->selection_anchor : s->cursor;
    int end = s->selection_anchor < s->cursor ? s->cursor : s->selection_anchor;
    dr_session_delete_range(s, start, end);
    return true;
}

static void dr_session_insert_bytes(DevReportSession* s, const char* data, int data_len) {
    if (!s || !s->is_open || !data || data_len <= 0) return;
    dr_session_delete_selection(s);
    int available = s->max_length - s->length;
    if (available <= 0) return;
    int take = 0;
    while (take < data_len) {
        int n = dr_utf8_char_len((unsigned char)data[take]);
        if (take + n > data_len) n = data_len - take;
        if (take + n > available) break;
        take += n;
    }
    if (take <= 0) return;
    memmove(s->text + s->cursor + take, s->text + s->cursor,
            (size_t)(s->length - s->cursor + 1));
    memcpy(s->text + s->cursor, data, (size_t)take);
    s->length += take;
    s->cursor += take;
    s->selection_anchor = -1;
    dr_session_clear_error(s);
}

static void dr_session_apply_cursor(DevReportSession* s, int new_cursor, bool shift) {
    if (!s) return;
    if (new_cursor < 0) new_cursor = 0;
    if (new_cursor > s->length) new_cursor = s->length;
    if (shift) {
        if (s->selection_anchor < 0) s->selection_anchor = s->cursor;
        s->cursor = new_cursor;
        if (s->selection_anchor == s->cursor) s->selection_anchor = -1;
    } else {
        s->selection_anchor = -1;
        s->cursor = new_cursor;
    }
}

static int dr_session_word_left(const DevReportSession* s, int cursor) {
    int i = cursor;
    while (i > 0) {
        int p = dr_utf8_prev(s->text, i);
        if (dr_is_word_byte((unsigned char)s->text[p])) break;
        i = p;
    }
    while (i > 0) {
        int p = dr_utf8_prev(s->text, i);
        if (!dr_is_word_byte((unsigned char)s->text[p])) break;
        i = p;
    }
    return i;
}

static int dr_session_word_right(const DevReportSession* s, int cursor) {
    int i = cursor;
    while (i < s->length) {
        if (dr_is_word_byte((unsigned char)s->text[i])) break;
        i = dr_utf8_next(s->text, s->length, i);
    }
    while (i < s->length) {
        if (!dr_is_word_byte((unsigned char)s->text[i])) break;
        i = dr_utf8_next(s->text, s->length, i);
    }
    return i;
}

void DevReportSession_Init(DevReportSession* session, int max_length) {
    if (!session) return;
    memset(session, 0, sizeof(*session));
    if (max_length < 1) max_length = 1;
    if (max_length > DEV_REPORT_MAX_NOTE) max_length = DEV_REPORT_MAX_NOTE;
    session->max_length = max_length;
    session->selection_anchor = -1;
}

void DevReportSession_Open(DevReportSession* session) {
    if (!session) return;
    session->is_open = true;
    session->text[0] = '\0';
    session->length = 0;
    session->cursor = 0;
    session->selection_anchor = -1;
    session->error_message[0] = '\0';
    session->notice[0] = '\0';
    session->notice_until = 0;
}

void DevReportSession_Close(DevReportSession* session) {
    if (!session) return;
    session->is_open = false;
    session->text[0] = '\0';
    session->length = 0;
    session->cursor = 0;
    session->selection_anchor = -1;
    session->error_message[0] = '\0';
}

void DevReportSession_Cancel(DevReportSession* session) {
    DevReportSession_Close(session);
}

void DevReportSession_SuspendForSubmit(DevReportSession* session) {
    if (!session) return;
    session->is_open = false;
    session->error_message[0] = '\0';
}

void DevReportSession_AppendChar(DevReportSession* session, uint32_t codepoint) {
    if (!session || !session->is_open) return;
    if (codepoint == '\r' || codepoint == 0) return;
    char buf[4];
    int n = dr_utf8_encode(codepoint, buf);
    if (n <= 0) return;
    dr_session_insert_bytes(session, buf, n);
}

void DevReportSession_AppendText(DevReportSession* session, const char* text) {
    if (!session || !session->is_open || !text || !text[0]) return;
    char filtered[DEV_REPORT_MAX_NOTE + 1];
    int out = 0;
    int len = (int)strlen(text);
    int i = 0;
    while (i < len && out < session->max_length) {
        int next = dr_utf8_next(text, len, i);
        int n = next - i;
        if (n == 1 && text[i] == '\r') {
            i = next;
            continue;
        }
        if (out + n > session->max_length) break;
        memcpy(filtered + out, text + i, (size_t)n);
        out += n;
        i = next;
    }
    filtered[out] = '\0';
    dr_session_insert_bytes(session, filtered, out);
}

void DevReportSession_Backspace(DevReportSession* session) {
    if (!session || !session->is_open) return;
    if (dr_session_delete_selection(session)) return;
    if (session->cursor <= 0) return;
    int prev = dr_utf8_prev(session->text, session->cursor);
    dr_session_delete_range(session, prev, session->cursor);
}

void DevReportSession_Delete(DevReportSession* session) {
    if (!session || !session->is_open) return;
    if (dr_session_delete_selection(session)) return;
    if (session->cursor >= session->length) return;
    int next = dr_utf8_next(session->text, session->length, session->cursor);
    dr_session_delete_range(session, session->cursor, next);
}

void DevReportSession_BackspaceWord(DevReportSession* session) {
    if (!session || !session->is_open) return;
    if (dr_session_delete_selection(session)) return;
    if (session->cursor <= 0) return;
    int target = dr_session_word_left(session, session->cursor);
    dr_session_delete_range(session, target, session->cursor);
}

void DevReportSession_DeleteWord(DevReportSession* session) {
    if (!session || !session->is_open) return;
    if (dr_session_delete_selection(session)) return;
    if (session->cursor >= session->length) return;
    int target = dr_session_word_right(session, session->cursor);
    dr_session_delete_range(session, session->cursor, target);
}

void DevReportSession_MoveLeft(DevReportSession* session, bool shift) {
    if (!session || !session->is_open) return;
    if (!shift && DevReportSession_HasSelection(session)) {
        int start = 0, end = 0;
        DevReportSession_GetSelection(session, &start, &end);
        dr_session_apply_cursor(session, start, false);
        return;
    }
    int next = dr_utf8_prev(session->text, session->cursor);
    dr_session_apply_cursor(session, next, shift);
}

void DevReportSession_MoveRight(DevReportSession* session, bool shift) {
    if (!session || !session->is_open) return;
    if (!shift && DevReportSession_HasSelection(session)) {
        int start = 0, end = 0;
        DevReportSession_GetSelection(session, &start, &end);
        dr_session_apply_cursor(session, end, false);
        return;
    }
    int next = dr_utf8_next(session->text, session->length, session->cursor);
    dr_session_apply_cursor(session, next, shift);
}

void DevReportSession_MoveWordLeft(DevReportSession* session, bool shift) {
    if (!session || !session->is_open) return;
    if (!shift && DevReportSession_HasSelection(session)) {
        int start = 0, end = 0;
        DevReportSession_GetSelection(session, &start, &end);
        dr_session_apply_cursor(session, start, false);
        return;
    }
    int next = dr_session_word_left(session, session->cursor);
    dr_session_apply_cursor(session, next, shift);
}

void DevReportSession_MoveWordRight(DevReportSession* session, bool shift) {
    if (!session || !session->is_open) return;
    if (!shift && DevReportSession_HasSelection(session)) {
        int start = 0, end = 0;
        DevReportSession_GetSelection(session, &start, &end);
        dr_session_apply_cursor(session, end, false);
        return;
    }
    int next = dr_session_word_right(session, session->cursor);
    dr_session_apply_cursor(session, next, shift);
}

void DevReportSession_MoveHome(DevReportSession* session, bool shift) {
    if (!session || !session->is_open) return;
    int i = session->cursor;
    while (i > 0 && session->text[i - 1] != '\n') i--;
    dr_session_apply_cursor(session, i, shift);
}

void DevReportSession_MoveEnd(DevReportSession* session, bool shift) {
    if (!session || !session->is_open) return;
    int i = session->cursor;
    while (i < session->length && session->text[i] != '\n') i++;
    dr_session_apply_cursor(session, i, shift);
}

void DevReportSession_SelectAll(DevReportSession* session) {
    if (!session || !session->is_open) return;
    session->selection_anchor = 0;
    session->cursor = session->length;
}

void DevReportSession_SetCursor(DevReportSession* session, int pos, bool shift) {
    if (!session || !session->is_open) return;
    if (pos < 0) pos = 0;
    if (pos > session->length) pos = session->length;
    if (pos > 0 && pos < session->length &&
        ((unsigned char)session->text[pos] & 0xC0) == 0x80) {
        pos = dr_utf8_prev(session->text, pos);
    }
    dr_session_apply_cursor(session, pos, shift);
}

void DevReportSession_ClearSelection(DevReportSession* session) {
    if (session) session->selection_anchor = -1;
}

bool DevReportSession_HasSelection(const DevReportSession* session) {
    return session && session->selection_anchor >= 0 &&
           session->selection_anchor != session->cursor;
}

void DevReportSession_GetSelection(const DevReportSession* session,
                                   int* start, int* end) {
    int s = session ? session->cursor : 0;
    int e = s;
    if (session && session->selection_anchor >= 0) {
        if (session->selection_anchor < session->cursor) {
            s = session->selection_anchor;
            e = session->cursor;
        } else {
            s = session->cursor;
            e = session->selection_anchor;
        }
    }
    if (start) *start = s;
    if (end) *end = e;
}

void DevReportSession_ClearText(DevReportSession* session) {
    if (!session || !session->is_open) return;
    session->text[0] = '\0';
    session->length = 0;
    session->cursor = 0;
    session->selection_anchor = -1;
    dr_session_clear_error(session);
}

void DevReportSession_SetError(DevReportSession* session, const char* message) {
    if (!session) return;
    dr_copy(session->error_message, sizeof(session->error_message), message);
}

void DevReportSession_CompleteSuccess(DevReportSession* session,
                                      const char* notice, float visible_seconds) {
    if (!session) return;
    session->is_open = false;
    session->text[0] = '\0';
    session->length = 0;
    session->cursor = 0;
    session->selection_anchor = -1;
    session->error_message[0] = '\0';
    dr_copy(session->notice, sizeof(session->notice), notice);
    int secs = (int)(visible_seconds + 0.5f);
    if (secs < 1) secs = 1;
    session->notice_until = time(NULL) + (time_t)secs;
}

bool DevReportSession_HasActiveNotice(const DevReportSession* session) {
    if (!session) return false;
    if (session->is_open) return false;
    if (!session->notice[0]) return false;
    return time(NULL) < session->notice_until;
}

const char* DevReportSession_GetText(const DevReportSession* session) {
    return session ? session->text : "";
}

const char* DevReportSession_GetError(const DevReportSession* session) {
    return session ? session->error_message : "";
}

const char* DevReportSession_GetNotice(const DevReportSession* session) {
    return session ? session->notice : "";
}

int DevReportSession_GetCursor(const DevReportSession* session) {
    return session ? session->cursor : 0;
}

int DevReportSession_GetLength(const DevReportSession* session) {
    return session ? session->length : 0;
}

bool DevReportSession_IsOpen(const DevReportSession* session) {
    return session && session->is_open;
}

/* ── Filesystem writer helpers ───────────────────────────────────────── */

static bool dr_path_is_absolute(const char* p) {
    if (!p || !p[0]) return false;
#if defined(_WIN32)
    if (p[0] == '/' || p[0] == '\\') return true;
    if (isalpha((unsigned char)p[0]) && p[1] == ':') return true;
    return false;
#else
    return p[0] == '/';
#endif
}

static bool dr_make_absolute(const char* path, char* out, size_t out_size) {
    if (!path || !path[0]) path = "dev_reports";
    if (dr_path_is_absolute(path)) {
        if (strlen(path) >= out_size) return false;
        dr_copy(out, out_size, path);
        return true;
    }
    char cwd[DEV_REPORT_PATH_MAX];
#if defined(_WIN32)
    if (!_getcwd(cwd, (int)sizeof(cwd))) return false;
#else
    if (!getcwd(cwd, sizeof(cwd))) return false;
#endif
    size_t cl = strlen(cwd);
    size_t pl = strlen(path);
    bool need_sep = cl > 0 && cwd[cl - 1] != '/' && cwd[cl - 1] != '\\';
    if (cl + (need_sep ? 1 : 0) + pl >= out_size) return false;
    memcpy(out, cwd, cl);
    size_t pos = cl;
    if (need_sep) out[pos++] = '/';
    memcpy(out + pos, path, pl + 1);
    return true;
}

static bool dr_is_directory(const char* path) {
    if (!path || !path[0]) return false;
#if defined(_WIN32)
    struct _stat st;
    if (_stat(path, &st) != 0) return false;
    return (st.st_mode & _S_IFDIR) != 0;
#else
    struct stat st;
    if (stat(path, &st) != 0) return false;
    return S_ISDIR(st.st_mode);
#endif
}

static bool dr_path_exists(const char* path) {
    if (!path || !path[0]) return false;
#if defined(_WIN32)
    struct _stat st;
    return _stat(path, &st) == 0;
#else
    struct stat st;
    return stat(path, &st) == 0;
#endif
}

static bool dr_mkdir_single(const char* path) {
    if (!path || !path[0]) return false;
    if (dr_is_directory(path)) return true;
#if defined(_WIN32)
    if (_mkdir(path) == 0) return true;
#else
    if (mkdir(path, 0755) == 0) return true;
#endif
    if (errno == EEXIST && dr_is_directory(path)) return true;
    return false;
}

static bool dr_mkdir_p(const char* path) {
    if (!path || !path[0]) return false;
    char tmp[DEV_REPORT_PATH_MAX];
    size_t len = strlen(path);
    if (len >= sizeof(tmp)) return false;
    memcpy(tmp, path, len + 1);
    for (size_t i = 1; i < len; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved = tmp[i];
            tmp[i] = '\0';
            size_t tl = strlen(tmp);
            bool drive_root = (tl == 2 && tmp[1] == ':');
            if (!drive_root && tl > 0) {
                if (!dr_mkdir_single(tmp)) {
                    tmp[i] = saved;
                    return false;
                }
            }
            tmp[i] = saved;
        }
    }
    return dr_mkdir_single(tmp);
}

static bool dr_write_file(const char* path, const unsigned char* data, size_t size) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    bool ok = true;
    if (size > 0) {
        if (!data || fwrite(data, 1, size, f) != size) ok = false;
    }
    if (fclose(f) != 0) ok = false;
    return ok;
}

static bool dr_write_text_file(const char* path, const char* text) {
    if (!text) text = "";
    return dr_write_file(path, (const unsigned char*)text, strlen(text));
}

static bool dr_name_used(char names[][256], int count, const char* candidate) {
    for (int i = 0; i < count; i++) {
        if (dr_strcasecmp(names[i], candidate) == 0) return true;
    }
    return false;
}

static int dr_next_sequence(const char* category_dir, const char* prefix) {
    int next = 1;
    size_t prefix_len = strlen(prefix);
#if defined(_WIN32)
    char pattern[DEV_REPORT_PATH_MAX + 8];
    snprintf(pattern, sizeof(pattern), "%s/*", category_dir);
    struct _finddata_t data;
    intptr_t handle = _findfirst(pattern, &data);
    if (handle == -1) return 1;
    do {
        if (!(data.attrib & _A_SUBDIR)) continue;
        const char* name = data.name;
        if (strncmp(name, prefix, prefix_len) != 0) continue;
        if (name[prefix_len] != '_') continue;
        const char* suffix = name + prefix_len + 1;
        if (!suffix[0]) continue;
        bool digits = true;
        for (const char* p = suffix; *p; p++) {
            if (!isdigit((unsigned char)*p)) { digits = false; break; }
        }
        if (!digits) continue;
        long value = strtol(suffix, NULL, 10);
        if (value >= next) next = (int)value + 1;
    } while (_findnext(handle, &data) == 0);
    _findclose(handle);
#else
    DIR* dir = opendir(category_dir);
    if (!dir) return 1;
    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        const char* name = entry->d_name;
        if (strncmp(name, prefix, prefix_len) != 0) continue;
        if (name[prefix_len] != '_') continue;
        const char* suffix = name + prefix_len + 1;
        if (!suffix[0]) continue;
        bool digits = true;
        for (const char* p = suffix; *p; p++) {
            if (!isdigit((unsigned char)*p)) { digits = false; break; }
        }
        if (!digits) continue;
        long value = strtol(suffix, NULL, 10);
        if (value >= next) next = (int)value + 1;
    }
    closedir(dir);
#endif
    return next;
}

static void dr_safe_file_name(const char* in, char* out, size_t out_size) {
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!in) return;
    const char* base = dr_basename(in);
    while (*base && dr_is_space(*base)) base++;
    char tmp[256];
    size_t n = strlen(base);
    while (n > 0 && dr_is_space(base[n - 1])) n--;
    if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
    memcpy(tmp, base, n);
    tmp[n] = '\0';
    if (!tmp[0] || strcmp(tmp, ".") == 0 || strcmp(tmp, "..") == 0) return;
    size_t j = 0;
    for (size_t i = 0; tmp[i] && j + 1 < out_size; i++) {
        unsigned char c = (unsigned char)tmp[i];
        bool invalid = c < 0x20 || c == '<' || c == '>' || c == ':' ||
                       c == '"' || c == '/' || c == '\\' || c == '|' ||
                       c == '?' || c == '*';
        out[j++] = invalid ? '_' : (char)c;
    }
    out[j] = '\0';
}

static void dr_toml_quote(FILE* f, const char* value) {
    if (!value) value = "";
    fputc('"', f);
    for (const unsigned char* p = (const unsigned char*)value; *p; p++) {
        unsigned char c = *p;
        switch (c) {
            case '\\': fputs("\\\\", f); break;
            case '"':  fputs("\\\"", f); break;
            case '\n': fputs("\\n", f); break;
            case '\r': fputs("\\r", f); break;
            case '\t': fputs("\\t", f); break;
            case '\b': fputs("\\b", f); break;
            case '\f': fputs("\\f", f); break;
            default:
                if (c < 0x20) fprintf(f, "\\u%04x", (unsigned)c);
                else fputc((int)c, f);
                break;
        }
    }
    fputc('"', f);
}

static void dr_format_time(time_t t, bool utc, char* out, size_t out_size) {
    struct tm* tm = utc ? gmtime(&t) : localtime(&t);
    if (!tm) {
        dr_copy(out, out_size, "");
        return;
    }
    char buf[64];
    if (strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", tm) == 0) {
        dr_copy(out, out_size, "");
        return;
    }
    if (utc) snprintf(out, out_size, "%sZ", buf);
    else dr_copy(out, out_size, buf);
}

static void dr_format_stamp(time_t t, char* out, size_t out_size) {
    struct tm* tm = localtime(&t);
    if (!tm) {
        dr_copy(out, out_size, "00000000_000000");
        return;
    }
    if (strftime(out, out_size, "%Y%m%d_%H%M%S", tm) == 0) {
        dr_copy(out, out_size, "00000000_000000");
    }
}

void DevReportFileWriter_Init(DevReportFileWriter* writer,
                              const DevReportOptions* options) {
    if (!writer) return;
    memset(writer, 0, sizeof(*writer));
    if (options) writer->options = *options;
    else DevReportOptions_Init(&writer->options);
}

bool DevReportFileWriter_Write(void* user, const DevReportSubmission* submission,
                               DevReportWriteResult* out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!user || !submission) {
        dr_copy(out->error, sizeof(out->error), "invalid writer arguments");
        return false;
    }
    DevReportFileWriter* writer = (DevReportFileWriter*)user;
    const char* root = writer->options.output_root[0]
        ? writer->options.output_root : "dev_reports";

    char root_abs[DEV_REPORT_PATH_MAX];
    if (!dr_make_absolute(root, root_abs, sizeof(root_abs))) {
        dr_copy(out->error, sizeof(out->error), "could not resolve output root");
        return false;
    }

    const char* slug = submission->category == DEV_REPORT_CATEGORY_BUG ? "bug" : "work";
    const char* folder = submission->category == DEV_REPORT_CATEGORY_BUG ? "bugs" : "work";
    char category_dir[DEV_REPORT_PATH_MAX];
    int n = snprintf(category_dir, sizeof(category_dir), "%s/%s", root_abs, folder);
    if (n < 0 || (size_t)n >= sizeof(category_dir)) {
        dr_copy(out->error, sizeof(out->error), "output path too long");
        return false;
    }
    if (!dr_mkdir_p(category_dir)) {
        dr_copy(out->error, sizeof(out->error), "could not create category directory");
        return false;
    }

    time_t now = time(NULL);
    char stamp[32];
    dr_format_stamp(now, stamp, sizeof(stamp));
    char prefix[64];
    snprintf(prefix, sizeof(prefix), "%s_%s", stamp, slug);
    int sequence = dr_next_sequence(category_dir, prefix);

    char id[128];
    char directory[DEV_REPORT_PATH_MAX];
    for (;;) {
        snprintf(id, sizeof(id), "%s_%04d", prefix, sequence);
        n = snprintf(directory, sizeof(directory), "%s/%s", category_dir, id);
        if (n < 0 || (size_t)n >= sizeof(directory)) {
            dr_copy(out->error, sizeof(out->error), "report directory path too long");
            return false;
        }
        if (!dr_path_exists(directory)) break;
        sequence++;
    }
    if (!dr_mkdir_single(directory)) {
        dr_copy(out->error, sizeof(out->error), "could not create report directory");
        return false;
    }

    char path_buf[DEV_REPORT_PATH_MAX + 300];
    snprintf(path_buf, sizeof(path_buf), "%s/ui_path.txt", directory);
    const char* ui_path_text = dr_is_whitespace_only(submission->ui_path)
        ? "(ui path not provided)" : submission->ui_path;
    if (!dr_write_text_file(path_buf, ui_path_text)) {
        dr_copy(out->error, sizeof(out->error), "could not write ui_path.txt");
        return false;
    }

    out->file_count = 0;
    dr_copy(out->files[out->file_count++], sizeof(out->files[0]), "report.toml");
    dr_copy(out->files[out->file_count++], sizeof(out->files[0]), "ui_path.txt");

    char written_names[DEV_REPORT_MAX_FILES][256];
    int written_count = 0;
    dr_copy(written_names[written_count++], sizeof(written_names[0]), "report.toml");
    dr_copy(written_names[written_count++], sizeof(written_names[0]), "ui_path.txt");

    for (int i = 0; i < submission->artifacts.count; i++) {
        const DevReportArtifact* a = &submission->artifacts.items[i];
        char safe[256];
        dr_safe_file_name(a->file_name, safe, sizeof(safe));
        if (!safe[0]) continue;
        char candidate[256];
        dr_copy(candidate, sizeof(candidate), safe);
        int suffix = 2;
        while (dr_name_used(written_names, written_count, candidate)) {
            char stem[256], ext[64];
            dr_split_ext(safe, stem, sizeof(stem), ext, sizeof(ext));
            dr_build_numbered_name(candidate, sizeof(candidate), stem, suffix++, ext);
        }
        if (written_count < DEV_REPORT_MAX_FILES) {
            dr_copy(written_names[written_count++], sizeof(written_names[0]), candidate);
        }
        snprintf(path_buf, sizeof(path_buf), "%s/%s", directory, candidate);
        if (!dr_write_file(path_buf, a->bytes, a->size)) {
            dr_copy(out->error, sizeof(out->error), "could not write artifact");
            return false;
        }
        if (out->file_count < DEV_REPORT_MAX_FILES) {
            dr_copy(out->files[out->file_count++], sizeof(out->files[0]), candidate);
        }
    }

    snprintf(path_buf, sizeof(path_buf), "%s/report.toml", directory);
    FILE* f = fopen(path_buf, "wb");
    if (!f) {
        dr_copy(out->error, sizeof(out->error), "could not create report.toml");
        return false;
    }
    fputs("format = 1\n", f);
    fputs("id = ", f); dr_toml_quote(f, id); fputc('\n', f);
    fputs("category = ", f); dr_toml_quote(f, slug); fputc('\n', f);
    fputs("created_local = ", f); dr_toml_quote(f, submission->created_local); fputc('\n', f);
    fputs("created_utc = ", f); dr_toml_quote(f, submission->created_utc); fputc('\n', f);
    fputs("app = ", f); dr_toml_quote(f, submission->app_name); fputc('\n', f);
    fputs("app_version = ", f); dr_toml_quote(f, submission->app_version); fputc('\n', f);
    fputs("ui_path = ", f); dr_toml_quote(f, submission->ui_path); fputc('\n', f);
    fputs("message = ", f); dr_toml_quote(f, submission->note); fputc('\n', f);
    fputs("directory = ", f); dr_toml_quote(f, directory); fputc('\n', f);
    fputs("files = [", f);
    for (int i = 0; i < out->file_count; i++) {
        if (i > 0) fputs(", ", f);
        dr_toml_quote(f, out->files[i]);
    }
    fputs("]\n", f);
    if (fclose(f) != 0) {
        dr_copy(out->error, sizeof(out->error), "could not finish report.toml");
        return false;
    }

    out->success = true;
    dr_copy(out->id, sizeof(out->id), id);
    dr_copy(out->directory, sizeof(out->directory), directory);
    return true;
}

/* ── Service ─────────────────────────────────────────────────────────── */

static void dr_append_error(char* errors, size_t errors_size, const char* text) {
    if (!errors || errors_size == 0 || !text) return;
    size_t len = strlen(errors);
    if (len + 1 >= errors_size) return;
    if (len > 0) {
        if (len + 2 >= errors_size) return;
        errors[len++] = '\n';
        errors[len] = '\0';
    }
    size_t tl = strlen(text);
    if (len + tl >= errors_size) tl = errors_size - len - 1;
    memcpy(errors + len, text, tl);
    errors[len + tl] = '\0';
}

void DevReportService_Init(DevReportService* service,
                           const DevReportOptions* options,
                           DevReportUiPathProvider ui_path_provider,
                           DevReportArtifactProvider state_provider,
                           DevReportWriter writer) {
    if (!service) return;
    memset(service, 0, sizeof(*service));
    if (options) service->options = *options;
    else DevReportOptions_Init(&service->options);
    if (service->options.max_note_length < 1)
        service->options.max_note_length = 1;
    if (service->options.max_note_length > DEV_REPORT_MAX_NOTE)
        service->options.max_note_length = DEV_REPORT_MAX_NOTE;
    DevReportSession_Init(&service->session, service->options.max_note_length);
    service->ui_path_provider = ui_path_provider;
    service->state_provider = state_provider;
    service->writer = writer;
}

void DevReportService_SetLogProvider(DevReportService* service,
                                     DevReportLogProvider provider) {
    if (service) service->log_provider = provider;
}

bool DevReportService_AddArtifactProvider(DevReportService* service,
                                          DevReportArtifactProvider provider) {
    if (!service || service->artifact_provider_count >= DEV_REPORT_MAX_PROVIDERS)
        return false;
    service->artifact_providers[service->artifact_provider_count++] = provider;
    return true;
}

DevReportSession* DevReportService_Session(DevReportService* service) {
    return service ? &service->session : NULL;
}

const DevReportSession* DevReportService_ConstSession(const DevReportService* service) {
    return service ? &service->session : NULL;
}

bool DevReportService_IsOpen(const DevReportService* service) {
    return service && service->session.is_open;
}

bool DevReportService_HasPendingSubmit(const DevReportService* service) {
    return service && service->has_pending_submit;
}

static DevReportSubmitResult dr_make_result(bool success, const char* message) {
    DevReportSubmitResult r;
    memset(&r, 0, sizeof(r));
    r.success = success;
    dr_copy(r.message, sizeof(r.message), message);
    return r;
}

static DevReportSubmitResult dr_write_report(DevReportService* service,
                                             DevReportCategory category,
                                             const char* note) {
    DevReportArtifactList artifacts;
    DevReportArtifactList_Init(&artifacts);
    char errors[2048];
    errors[0] = '\0';

    DevReportSubmission submission;
    memset(&submission, 0, sizeof(submission));
    submission.category = category;
    dr_copy(submission.note, sizeof(submission.note), note);
    dr_copy(submission.app_name, sizeof(submission.app_name), service->options.app_name);
    dr_copy(submission.app_version, sizeof(submission.app_version), service->options.app_version);

    if (service->ui_path_provider.capture_ui_path) {
        if (!service->ui_path_provider.capture_ui_path(
                service->ui_path_provider.user,
                submission.ui_path, sizeof(submission.ui_path))) {
            dr_append_error(errors, sizeof(errors), "ui_path: capture failed");
        }
    }

    if (service->state_provider.capture_artifacts) {
        if (!service->state_provider.capture_artifacts(
                service->state_provider.user, &artifacts)) {
            dr_append_error(errors, sizeof(errors), "app_state: capture failed");
        }
    }

    if (service->log_provider.capture_logs) {
        char log_buf[8192];
        log_buf[0] = '\0';
        if (!service->log_provider.capture_logs(
                service->log_provider.user, log_buf, sizeof(log_buf))) {
            dr_append_error(errors, sizeof(errors), "logs: capture failed");
        } else if (!dr_is_whitespace_only(log_buf)) {
            DevReportArtifactList_AddText(&artifacts, "logs.txt", log_buf);
        }
    }

    for (int i = 0; i < service->artifact_provider_count; i++) {
        DevReportArtifactProvider* p = &service->artifact_providers[i];
        if (p->capture_artifacts) {
            if (!p->capture_artifacts(p->user, &artifacts)) {
                dr_append_error(errors, sizeof(errors), "artifact: capture failed");
            }
        }
    }

    if (errors[0]) {
        char err_text[2304];
        snprintf(err_text, sizeof(err_text),
                 "Some capture providers failed:\n%s\n", errors);
        DevReportArtifactList_AddText(&artifacts, "capture_errors.txt", err_text);
    }

    DevReportArtifactList_MakeUniqueNames(&artifacts);

    time_t now = time(NULL);
    dr_format_time(now, false, submission.created_local, sizeof(submission.created_local));
    dr_format_time(now, true, submission.created_utc, sizeof(submission.created_utc));
    submission.artifacts = artifacts;

    DevReportWriteResult written;
    memset(&written, 0, sizeof(written));
    bool wrote = false;
    if (service->writer.write) {
        wrote = service->writer.write(service->writer.user, &submission, &written);
    }
    if (!wrote) {
        char message[512];
        if (written.error[0]) {
            dr_copy(message, sizeof(message), "Could not save report: ");
            dr_append(message, sizeof(message), written.error);
        } else {
            dr_copy(message, sizeof(message), "Could not save report.");
        }
        DevReportSession_SetError(&service->session, message);
        DevReportArtifactList_Free(&artifacts);
        return dr_make_result(false, message);
    }

    const char* slug = category == DEV_REPORT_CATEGORY_BUG ? "bug" : "work";
    char notice[256];
    snprintf(notice, sizeof(notice), "Saved %s %s", slug, written.id);
    DevReportSession_CompleteSuccess(&service->session, notice, 6.0f);

    DevReportSubmitResult result = dr_make_result(true, "");
    dr_copy(result.message, sizeof(result.message), "Saved ");
    dr_append(result.message, sizeof(result.message), slug);
    dr_append(result.message, sizeof(result.message), " report ");
    dr_append(result.message, sizeof(result.message), written.id);
    dr_append(result.message, sizeof(result.message), ": ");
    dr_append(result.message, sizeof(result.message), written.directory);
    dr_copy(result.report_id, sizeof(result.report_id), written.id);
    dr_copy(result.report_directory, sizeof(result.report_directory), written.directory);
    DevReportArtifactList_Free(&artifacts);
    return result;
}

DevReportSubmitResult DevReportService_RequestSubmit(DevReportService* service,
                                                     DevReportCategory category) {
    if (!service) return dr_make_result(false, "No report service.");
    char note[DEV_REPORT_MAX_NOTE + 1];
    dr_trim_copy(service->session.text, note, sizeof(note));
    if (!note[0]) {
        const char* message = "Enter a note before submitting.";
        DevReportSession_SetError(&service->session, message);
        return dr_make_result(false, message);
    }
    service->has_pending_submit = true;
    service->pending_category = category;
    dr_copy(service->pending_note, sizeof(service->pending_note), note);
    DevReportSession_SuspendForSubmit(&service->session);
    return dr_make_result(true, "Pending report capture.");
}

DevReportSubmitResult DevReportService_CompletePendingSubmit(DevReportService* service) {
    if (!service) return dr_make_result(false, "No report service.");
    if (!service->has_pending_submit)
        return dr_make_result(true, "No pending report.");
    DevReportCategory category = service->pending_category;
    char note[DEV_REPORT_MAX_NOTE + 1];
    dr_copy(note, sizeof(note), service->pending_note);
    service->has_pending_submit = false;
    service->pending_note[0] = '\0';
    DevReportSubmitResult result = dr_write_report(service, category, note);
    if (!result.success) {
        DevReportSession_Open(&service->session);
        DevReportSession_AppendText(&service->session, note);
        DevReportSession_SetError(&service->session, result.message);
    }
    return result;
}

DevReportSubmitResult DevReportService_Submit(DevReportService* service,
                                              DevReportCategory category) {
    if (!service) return dr_make_result(false, "No report service.");
    char note[DEV_REPORT_MAX_NOTE + 1];
    dr_trim_copy(service->session.text, note, sizeof(note));
    if (!note[0]) {
        const char* message = "Enter a note before submitting.";
        DevReportSession_SetError(&service->session, message);
        return dr_make_result(false, message);
    }
    return dr_write_report(service, category, note);
}
