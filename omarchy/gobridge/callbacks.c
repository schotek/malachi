// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The callbacks of bridge.h. Go cannot call a C function pointer, so it
// calls these, and they call the application. The table is written before
// the Go side runs and again (emptied) as the application goes; a call in
// between reads either table whole, since the application only empties it
// once no Go code runs on its behalf.

#include "bridge.h"

#include <string.h>

static omgo_callbacks table;

void omgo_set_callbacks(const omgo_callbacks *callbacks) {
    if (callbacks)
        table = *callbacks;
    else
        memset(&table, 0, sizeof table);
}

void omgo_wake(void) {
    if (table.wake)
        table.wake();
}

void omgo_call(int64_t id, const char *method, const char *params, int64_t timeoutMs) {
    if (table.call)
        table.call(id, method, params, timeoutMs);
}

void omgo_emit(const char *kind, const char *json) {
    if (table.event)
        table.event(kind, json);
}

char *omgo_translate(int op, const char *a, const char *b, int64_t n) {
    return table.translate ? table.translate(op, a, b, n) : NULL;
}

char *omgo_strftime(int64_t unixSeconds, int32_t offsetSeconds, const char *format) {
    return table.strftime ? table.strftime(unixSeconds, offsetSeconds, format) : NULL;
}

char *omgo_rpc_text(const char *what, const char *failure) {
    return table.rpcText ? table.rpcText(what, failure) : NULL;
}

char *omgo_setting(const char *key, const char *value) {
    return table.setting ? table.setting(key, value) : NULL;
}
