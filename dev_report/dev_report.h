#pragma once
/*
 * dev_report.h - pure C developer bug/work report core.
 *
 * No UI or toolkit dependencies. A renderer/input adapter drives the same
 * DevReportSession and DevReportService. The default Raylib adapter lives in
 * dev_report_raylib.h / dev_report_raylib.c.
 */
#ifndef DEV_REPORT_H
#define DEV_REPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DEV_REPORT_PATH_MAX 1024
#define DEV_REPORT_MAX_NOTE 2000
#define DEV_REPORT_MAX_ARTIFACTS 32
#define DEV_REPORT_MAX_PROVIDERS 8
#define DEV_REPORT_MAX_FILES (DEV_REPORT_MAX_ARTIFACTS + 4)

typedef enum {
    DEV_REPORT_CATEGORY_BUG = 0,
    DEV_REPORT_CATEGORY_WORK = 1
} DevReportCategory;

typedef struct {
    char output_root[DEV_REPORT_PATH_MAX];
    char app_name[128];
    char app_version[64];
    int max_note_length;
} DevReportOptions;

void DevReportOptions_Init(DevReportOptions* options);
void DevReportOptions_SetOutputRoot(DevReportOptions* options, const char* root);
void DevReportOptions_SetAppName(DevReportOptions* options, const char* name);
void DevReportOptions_SetAppVersion(DevReportOptions* options, const char* version);

typedef struct {
    char file_name[256];
    unsigned char* bytes;
    size_t size;
    char content_type[64];
} DevReportArtifact;

typedef struct {
    DevReportArtifact items[DEV_REPORT_MAX_ARTIFACTS];
    int count;
} DevReportArtifactList;

void DevReportArtifactList_Init(DevReportArtifactList* list);
void DevReportArtifactList_Free(DevReportArtifactList* list);
bool DevReportArtifactList_AddText(DevReportArtifactList* list,
                                   const char* file_name, const char* text);
bool DevReportArtifactList_AddBinary(DevReportArtifactList* list,
                                     const char* file_name,
                                     const unsigned char* bytes, size_t size,
                                     const char* content_type);
bool DevReportArtifactList_AddCopy(DevReportArtifactList* list,
                                   const DevReportArtifact* artifact);
void DevReportArtifactList_MakeUniqueNames(DevReportArtifactList* list);

typedef struct {
    DevReportCategory category;
    char note[DEV_REPORT_MAX_NOTE + 1];
    char ui_path[DEV_REPORT_PATH_MAX];
    char created_local[64];
    char created_utc[64];
    char app_name[128];
    char app_version[64];
    DevReportArtifactList artifacts;
} DevReportSubmission;

typedef struct {
    bool success;
    char id[128];
    char directory[DEV_REPORT_PATH_MAX];
    char files[DEV_REPORT_MAX_FILES][256];
    int file_count;
    char error[512];
} DevReportWriteResult;

typedef struct {
    bool success;
    char message[512];
    char report_id[128];
    char report_directory[DEV_REPORT_PATH_MAX];
} DevReportSubmitResult;

/* ── Host provider hooks ─────────────────────────────────────────────── */

typedef struct {
    void* user;
    bool (*capture_ui_path)(void* user, char* out, size_t out_size);
} DevReportUiPathProvider;

typedef struct {
    void* user;
    bool (*capture_artifacts)(void* user, DevReportArtifactList* out);
} DevReportArtifactProvider;

typedef struct {
    void* user;
    bool (*capture_logs)(void* user, char* out, size_t out_size);
} DevReportLogProvider;

typedef struct {
    void* user;
    bool (*write)(void* user, const DevReportSubmission* submission,
                  DevReportWriteResult* out);
} DevReportWriter;

/* ── Default filesystem writer ───────────────────────────────────────── */

typedef struct {
    DevReportOptions options;
} DevReportFileWriter;

void DevReportFileWriter_Init(DevReportFileWriter* writer,
                              const DevReportOptions* options);
bool DevReportFileWriter_Write(void* user, const DevReportSubmission* submission,
                               DevReportWriteResult* out);

/* ── UI-independent session / text editor state ──────────────────────── */

typedef struct {
    bool is_open;
    char text[DEV_REPORT_MAX_NOTE + 1];
    int length;
    int cursor;
    int selection_anchor; /* -1 when there is no selection */
    char error_message[512];
    char notice[256];
    time_t notice_until;
    int max_length;
} DevReportSession;

void DevReportSession_Init(DevReportSession* session, int max_length);
void DevReportSession_Open(DevReportSession* session);
void DevReportSession_Close(DevReportSession* session);
void DevReportSession_Cancel(DevReportSession* session);
void DevReportSession_SuspendForSubmit(DevReportSession* session);

void DevReportSession_AppendChar(DevReportSession* session, uint32_t codepoint);
void DevReportSession_AppendText(DevReportSession* session, const char* text);
void DevReportSession_Backspace(DevReportSession* session);
void DevReportSession_Delete(DevReportSession* session);
void DevReportSession_BackspaceWord(DevReportSession* session);
void DevReportSession_DeleteWord(DevReportSession* session);
void DevReportSession_MoveLeft(DevReportSession* session, bool shift);
void DevReportSession_MoveRight(DevReportSession* session, bool shift);
void DevReportSession_MoveWordLeft(DevReportSession* session, bool shift);
void DevReportSession_MoveWordRight(DevReportSession* session, bool shift);
void DevReportSession_MoveHome(DevReportSession* session, bool shift);
void DevReportSession_MoveEnd(DevReportSession* session, bool shift);
void DevReportSession_SelectAll(DevReportSession* session);
void DevReportSession_SetCursor(DevReportSession* session, int pos, bool shift);
void DevReportSession_ClearSelection(DevReportSession* session);
bool DevReportSession_HasSelection(const DevReportSession* session);
void DevReportSession_GetSelection(const DevReportSession* session,
                                   int* start, int* end);
void DevReportSession_ClearText(DevReportSession* session);
void DevReportSession_SetError(DevReportSession* session, const char* message);
void DevReportSession_CompleteSuccess(DevReportSession* session,
                                      const char* notice, float visible_seconds);
bool DevReportSession_HasActiveNotice(const DevReportSession* session);

const char* DevReportSession_GetText(const DevReportSession* session);
const char* DevReportSession_GetError(const DevReportSession* session);
const char* DevReportSession_GetNotice(const DevReportSession* session);
int DevReportSession_GetCursor(const DevReportSession* session);
int DevReportSession_GetLength(const DevReportSession* session);
bool DevReportSession_IsOpen(const DevReportSession* session);

/* ── Capture / submit service ────────────────────────────────────────── */

typedef struct {
    DevReportOptions options;
    DevReportSession session;
    DevReportUiPathProvider ui_path_provider;
    DevReportArtifactProvider state_provider;
    DevReportLogProvider log_provider;
    DevReportArtifactProvider artifact_providers[DEV_REPORT_MAX_PROVIDERS];
    int artifact_provider_count;
    DevReportWriter writer;
    bool has_pending_submit;
    DevReportCategory pending_category;
    char pending_note[DEV_REPORT_MAX_NOTE + 1];
} DevReportService;

void DevReportService_Init(DevReportService* service,
                           const DevReportOptions* options,
                           DevReportUiPathProvider ui_path_provider,
                           DevReportArtifactProvider state_provider,
                           DevReportWriter writer);
void DevReportService_SetLogProvider(DevReportService* service,
                                     DevReportLogProvider provider);
bool DevReportService_AddArtifactProvider(DevReportService* service,
                                          DevReportArtifactProvider provider);

DevReportSession* DevReportService_Session(DevReportService* service);
const DevReportSession* DevReportService_ConstSession(const DevReportService* service);
bool DevReportService_IsOpen(const DevReportService* service);
bool DevReportService_HasPendingSubmit(const DevReportService* service);

DevReportSubmitResult DevReportService_RequestSubmit(DevReportService* service,
                                                     DevReportCategory category);
DevReportSubmitResult DevReportService_CompletePendingSubmit(DevReportService* service);
DevReportSubmitResult DevReportService_Submit(DevReportService* service,
                                              DevReportCategory category);

#ifdef __cplusplus
}
#endif

#endif /* DEV_REPORT_H */
