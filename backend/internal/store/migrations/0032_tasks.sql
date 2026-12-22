-- SPDX-FileCopyrightText: 2026 Vladislav Janeček
-- SPDX-License-Identifier: AGPL-3.0-only

-- 0032_tasks: task lists and their tasks (docs/plans/tasks.md §4.1,
-- docs/api.md §4.23): Microsoft To Do lists of a graph account, VTODO
-- collections of a caldav account, and the one local list.
--
-- Two kinds of data live here. The server's lists (kind graph, caldav)
-- are a cache, as the calendar's (0020) and the address books' (0023):
-- switching tasks off, changing the server or user, or removing the
-- account deletes them. The local list (kind 'local', id 'local',
-- account_id NULL, created below) and its tasks are the user's own data
-- that no server can restore: no removal by account touches them
-- (account_id = ? never matches NULL) and every drop of a cache skips the
-- kind. A later migration must never rebuild these tables in a way that
-- loses a row of the local list.
--
-- Of a list only visible and is_default are the user's; of the links
-- (task_links, board_case_tasks) and the alerts' state all is the
-- daemon's own.
--
-- Tables and indexes only: no column of an existing table and no trigger
-- on one (the board's triggers of 0017/0018 stay the only ones on
-- messages). No foreign key to accounts (there are none in the store):
-- the rows go in the account's removal path. tasks, task_links and
-- task_alerts go with their list or task (ON DELETE CASCADE); the local
-- list is never deleted. None of these tables is written with INSERT OR
-- REPLACE (it would bypass the delete triggers and cascades): INSERT ...
-- ON CONFLICT DO UPDATE, UPDATE and DELETE only.
--
-- Every TEXT time is RFC 3339 UTC with milliseconds (as the strftime
-- defaults) or '' for none; dates are YYYY-MM-DD.
--
-- Never edit this file after commit.

-- One task list. id is 'local' or 'tl_' + hex. remote_id is the CalDAV
-- collection URL or the Graph list id ('' for local). name is the
-- server's, cleaned ('' for local: clients name it). color '#rrggbb' or
-- '' (a palette colour by id). well_known is a Graph built-in list
-- ('default', 'flaggedEmails'). sync_token and ctag (CalDAV) and
-- delta_link (Graph) are the engine's; version is the provider's data
-- version (a change lists the list again whole). Exactly one list has
-- is_default 1 (the partial unique index; the local list at first).
CREATE TABLE task_lists (
    id           TEXT PRIMARY KEY,
    account_id   TEXT,
    kind         TEXT NOT NULL,
    remote_id    TEXT NOT NULL DEFAULT '',
    name         TEXT NOT NULL DEFAULT '',
    color        TEXT NOT NULL DEFAULT '',
    read_only    INTEGER NOT NULL DEFAULT 0 CHECK (read_only IN (0, 1)),
    well_known   TEXT NOT NULL DEFAULT '',
    visible      INTEGER NOT NULL DEFAULT 1 CHECK (visible IN (0, 1)),
    is_default   INTEGER NOT NULL DEFAULT 0 CHECK (is_default IN (0, 1)),
    sync_token   TEXT NOT NULL DEFAULT '',
    ctag         TEXT NOT NULL DEFAULT '',
    delta_link   TEXT NOT NULL DEFAULT '',
    version      INTEGER NOT NULL DEFAULT 0,
    last_sync_at TEXT NOT NULL DEFAULT '',
    position     INTEGER NOT NULL DEFAULT 0,
    created_at   TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    updated_at   TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    CHECK ((kind = 'local') = (account_id IS NULL))
);
CREATE UNIQUE INDEX task_lists_remote ON task_lists (account_id, remote_id) WHERE account_id IS NOT NULL;
CREATE UNIQUE INDEX task_lists_default ON task_lists (is_default) WHERE is_default = 1;

INSERT INTO task_lists (id, account_id, kind, visible, is_default) VALUES ('local', NULL, 'local', 1, 1);

-- One task. id is 'tk_' + hex, the daemon's own: it stays when the source
-- changes its id (remote_id is updated in place). remote_id is the
-- CalDAV object URL or the Graph task id ('' for local); etag the CalDAV
-- ETag or the Graph @odata.etag; raw the VTODO object (raw_kind 'ics') or
-- the Graph JSON ('graph') as received, NULL for local. match_key finds a
-- task again after another client moved it (the Graph linkedResource's
-- externalId, a VTODO UID).
--
-- The other columns are derived (server) or authoritative (local),
-- cleaned: title, notes (plain text), status open|done|cancelled,
-- source_status (Graph's own of the five, restored when opened again),
-- completed_at, due_date with due_time 'HH:MM' and due_zone (IANA, ''
-- floating) where the source has a time, due_at the instant of a due time
-- in a zone ('' for a day or a floating time: the smart groups compare
-- due_date), remind_at, importance, recurrence (the api.Recurrence JSON,
-- '' none), subtask_count, read_only_reason ('' writable), version (the
-- local list's own counter, bumped by every write), created_at and
-- modified_at (the source's), updated_at (the row's).
CREATE TABLE tasks (
    id               TEXT PRIMARY KEY,
    list_id          TEXT NOT NULL REFERENCES task_lists(id) ON DELETE CASCADE,
    remote_id        TEXT NOT NULL DEFAULT '',
    etag             TEXT NOT NULL DEFAULT '',
    raw              BLOB,
    raw_kind         TEXT NOT NULL DEFAULT '' CHECK (raw_kind IN ('', 'ics', 'graph')),
    match_key        TEXT NOT NULL DEFAULT '',
    title            TEXT NOT NULL DEFAULT '',
    notes            TEXT NOT NULL DEFAULT '',
    status           TEXT NOT NULL DEFAULT 'open' CHECK (status IN ('open', 'done', 'cancelled')),
    source_status    TEXT NOT NULL DEFAULT '',
    completed_at     TEXT NOT NULL DEFAULT '',
    due_date         TEXT NOT NULL DEFAULT '',
    due_time         TEXT NOT NULL DEFAULT '',
    due_zone         TEXT NOT NULL DEFAULT '',
    due_at           TEXT NOT NULL DEFAULT '',
    remind_at        TEXT NOT NULL DEFAULT '',
    importance       TEXT NOT NULL DEFAULT 'normal' CHECK (importance IN ('low', 'normal', 'high')),
    recurrence       TEXT NOT NULL DEFAULT '',
    subtask_count    INTEGER NOT NULL DEFAULT 0,
    read_only_reason TEXT NOT NULL DEFAULT '',
    version          INTEGER NOT NULL DEFAULT 1,
    created_at       TEXT NOT NULL DEFAULT '',
    modified_at      TEXT NOT NULL DEFAULT '',
    updated_at       TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);
CREATE UNIQUE INDEX tasks_remote ON tasks (list_id, remote_id) WHERE remote_id != '';
CREATE INDEX tasks_list ON tasks (list_id, status);
CREATE INDEX tasks_due ON tasks (status, due_date);
CREATE INDEX tasks_match ON tasks (match_key) WHERE match_key != '';

-- The message a task was made from (task.create message): by the
-- message's key (its Message-ID as stored, else 'id:' and its id) and
-- account, so every copy carries it; subject and from_json (an
-- api.Address) as the message showed them, cleaned. One per task; it goes
-- with the task and with the message's account.
CREATE TABLE task_links (
    task_id    TEXT PRIMARY KEY REFERENCES tasks(id) ON DELETE CASCADE,
    account_id TEXT NOT NULL,
    msg_key    TEXT NOT NULL,
    subject    TEXT NOT NULL DEFAULT '',
    from_json  TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);
CREATE INDEX task_links_message ON task_links (account_id, msg_key);

-- A task the user made of a board case (board.linkTask): of its deadline
-- (source 'due', due_at the deadline it was made of: the link shows while
-- the annotation has that deadline) or of a to-do of its annotation
-- (source 'task', item_text the to-do's text: the link shows while an
-- item with that text is there). It goes with its case; the daemon
-- removes the rows whose task left the store (no foreign key to tasks,
-- so that it can tell the cases).
CREATE TABLE board_case_tasks (
    case_id    TEXT NOT NULL REFERENCES board_cases(id) ON DELETE CASCADE,
    task_id    TEXT NOT NULL,
    source     TEXT NOT NULL CHECK (source IN ('due', 'task')),
    due_at     TEXT NOT NULL DEFAULT '',
    item_text  TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL,
    PRIMARY KEY (case_id, task_id)
);
CREATE INDEX board_case_tasks_task ON board_case_tasks (task_id);

-- The reminder of a task (its remind_at) as the scheduler keeps it: one
-- row per task, with the user's state. A row whose due_at no longer is the
-- task's remind_at is replaced (a new reminder starts pending).
CREATE TABLE task_alerts (
    id            TEXT PRIMARY KEY,
    task_id       TEXT NOT NULL UNIQUE REFERENCES tasks(id) ON DELETE CASCADE,
    due_at        TEXT NOT NULL,
    state         TEXT NOT NULL DEFAULT 'pending' CHECK (state IN ('pending', 'fired', 'dismissed')),
    snoozed_until TEXT NOT NULL DEFAULT ''
);
CREATE INDEX task_alerts_due ON task_alerts (due_at) WHERE state = 'pending';

-- Task search: title and notes. Contentless with contentless_delete and a
-- docid table of its own, as ab_contacts_fts (0023) and for the same
-- reason.
CREATE TABLE tasks_fts_docs (
    docid   INTEGER PRIMARY KEY,
    task_id TEXT NOT NULL UNIQUE
);

CREATE VIRTUAL TABLE tasks_fts USING fts5(
    title, notes,
    content = '',
    contentless_delete = 1,
    prefix = '2 3',
    tokenize = 'unicode61 remove_diacritics 2'
);

CREATE TRIGGER tasks_fts_ai AFTER INSERT ON tasks BEGIN
    INSERT INTO tasks_fts_docs (task_id) VALUES (new.id);
    INSERT INTO tasks_fts (rowid, title, notes)
        SELECT d.docid, new.title, new.notes
          FROM tasks_fts_docs d
         WHERE d.task_id = new.id;
END;

CREATE TRIGGER tasks_fts_au
AFTER UPDATE OF title, notes ON tasks
WHEN old.title IS NOT new.title OR old.notes IS NOT new.notes
BEGIN
    DELETE FROM tasks_fts WHERE rowid = (SELECT docid FROM tasks_fts_docs WHERE task_id = new.id);
    INSERT INTO tasks_fts (rowid, title, notes)
        SELECT d.docid, new.title, new.notes
          FROM tasks_fts_docs d
         WHERE d.task_id = new.id;
END;

CREATE TRIGGER tasks_fts_ad AFTER DELETE ON tasks BEGIN
    DELETE FROM tasks_fts WHERE rowid = (SELECT docid FROM tasks_fts_docs WHERE task_id = old.id);
    DELETE FROM tasks_fts_docs WHERE task_id = old.id;
END;
