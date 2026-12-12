// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The C side of the Go archive (libomarchygo.a): what the Qt application
// gives it to call back. One table serves the Calendar, the Board and the
// Assistant menu, as one Go runtime lives in the process (app/gohost.h
// installs it). The archive's own functions (omgoDrain, omcalInit,
// omboardInit, omassistantInit, …) are declared in the header the Go build
// writes next to it, libomarchygo.h, which includes this one.
//
// Strings the archive passes to a callback are the archive's and live only
// for the call. A string a callback returns is allocated with malloc (the
// archive frees it); NULL stands for "no answer", which the archive reads
// as the English text, or the C locale's date.
#ifndef OMARCHYGO_BRIDGE_H
#define OMARCHYGO_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The translator's three lookups (calendar.Translator, board.Translator):
// gettext of a, ngettext of a and b for n, pgettext of msgid b in context
// a.
enum { OMGO_T = 0, OMGO_N = 1, OMGO_C = 2 };

typedef struct {
    // Any thread: functions were queued for the main thread; the
    // application runs omgoDrain there, soon.
    void (*wake)(void);
    // Any thread: a call to the daemon. The application makes it on the
    // main thread and answers with omgoReply(id, …) exactly once.
    // timeoutMs 0 is the client's default.
    void (*call)(int64_t id, const char *method, const char *params, int64_t timeoutMs);
    // Main thread: something for the window with its JSON: the Calendar's
    // kinds ("state", "detailState", "question", …), the Board's, each
    // prefixed "board." ("board.state", "board.detail", "board.toast"),
    // and the Assistant menu's, prefixed "assistant." ("assistant.state",
    // "assistant.openLink", …).
    // The application queues it: the archive is never re-entered from
    // here.
    void (*event)(const char *kind, const char *json);
    // Main thread, answered at once: a text of the shared catalogs.
    char *(*translate)(int op, const char *a, const char *b, int64_t n);
    // Main thread: the wall clock of a time at an offset from UTC, written
    // with a strftime format in the user's language.
    char *(*strftime)(int64_t unixSeconds, int32_t offsetSeconds, const char *format);
    // Main thread: the sentence of a failed call (rpcErrorText), the action
    // "what" and the failure as omgoReply's error JSON.
    char *(*rpcText)(const char *what, const char *failure);
    // Main thread: a key of the settings (the gschema's name) as JSON;
    // value NULL reads it, else value is the JSON to write and the answer
    // is NULL.
    char *(*setting)(const char *key, const char *value);
} omgo_callbacks;

// Installs the callbacks (copied); before omcalInit or omboardInit, and
// again with NULL as the application goes, so that no call reaches it any
// more.
void omgo_set_callbacks(const omgo_callbacks *callbacks);

// The trampolines the Go side calls; each does nothing (or answers NULL)
// without its callback.
void omgo_wake(void);
void omgo_call(int64_t id, const char *method, const char *params, int64_t timeoutMs);
void omgo_emit(const char *kind, const char *json);
char *omgo_translate(int op, const char *a, const char *b, int64_t n);
char *omgo_strftime(int64_t unixSeconds, int32_t offsetSeconds, const char *format);
char *omgo_rpc_text(const char *what, const char *failure);
char *omgo_setting(const char *key, const char *value);

#ifdef __cplusplus
}
#endif

#endif
