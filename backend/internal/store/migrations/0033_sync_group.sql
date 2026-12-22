-- SPDX-FileCopyrightText: 2026 Vladislav Janeček
-- SPDX-License-Identifier: AGPL-3.0-only

-- 0033_sync_group: the sync of instances (docs/plans/instance-sync.md,
-- docs/api.md §4.25). This instance's membership of a sync group, what it
-- knows of the others, the changes it still has to publish, the stamps of
-- what it published or applied, other instances' changes that wait for
-- their case, and the conflicts the user decides.
--
-- Tables and indexes only: no column of an existing table and no
-- trigger. Nothing here is mail or a board decision itself: leaving the
-- group deletes every row (the board keeps its state). No table is
-- written with INSERT OR REPLACE.
--
-- Every TEXT time is RFC 3339 UTC with milliseconds or '' for none.
-- JSON columns hold internal/syncgroup's types (Op, Entry, HLC).
--
-- Never edit this file after commit.

-- The group this instance is in: at most one row (id 1). storage_account_id
-- is the storage account whose folder holds the group; device_id this
-- instance's id in it (32 hex), device_name its name. clock is the last
-- HLC this instance stamped or saw (JSON); initial the join's choice
-- ('group', 'merge', 'local') until the first round after joining ended;
-- key_expires when the key remembered in the keyring runs out ('' none).
CREATE TABLE sync_group (
    id                 INTEGER PRIMARY KEY CHECK (id = 1),
    group_id           TEXT NOT NULL,
    storage_account_id TEXT NOT NULL,
    device_id          TEXT NOT NULL,
    device_name        TEXT NOT NULL,
    clock              TEXT NOT NULL DEFAULT '',
    initial            TEXT NOT NULL DEFAULT '',
    key_expires        TEXT NOT NULL DEFAULT '',
    last_sync          TEXT NOT NULL DEFAULT '',
    last_error         TEXT NOT NULL DEFAULT '',
    created_at         TEXT NOT NULL
);

-- The other instances: what their head said last (head JSON, for
-- CheckProgress) and how many of their ops this instance applied.
CREATE TABLE sync_peers (
    device_id  TEXT PRIMARY KEY,
    name       TEXT NOT NULL DEFAULT '',
    platform   TEXT NOT NULL DEFAULT '',
    head       TEXT NOT NULL DEFAULT '',
    applied    INTEGER NOT NULL DEFAULT 0,
    last_seen  TEXT NOT NULL DEFAULT ''
);

-- Records this instance changed and has not published yet: kind and
-- grp name the field group of entity (a board case id). rev goes up with
-- every change, so the worker deletes only a row it published.
CREATE TABLE sync_dirty (
    kind    TEXT NOT NULL,
    entity  TEXT NOT NULL,
    grp     TEXT NOT NULL,
    rev     INTEGER NOT NULL DEFAULT 1,
    PRIMARY KEY (kind, entity, grp)
);

-- The stamps of a record (syncgroup.Entry: current stamp, history, value)
-- and the op this instance wrote for it last (its journal's snapshot is
-- made of these). entity is this instance's id (a board case id).
CREATE TABLE sync_records (
    kind    TEXT NOT NULL,
    entity  TEXT NOT NULL,
    grp     TEXT NOT NULL,
    entry   TEXT NOT NULL,
    own_op  TEXT NOT NULL DEFAULT '',
    PRIMARY KEY (kind, entity, grp)
);

-- Other instances' ops that wait: their case is not here yet (no mail of
-- it), an annotation of members this instance does not have all of, or
-- the record changed here meanwhile. Retried every round; dropped after
-- a while (the worker's limit).
CREATE TABLE sync_pending (
    device_id   TEXT NOT NULL,
    seq         INTEGER NOT NULL,
    op          TEXT NOT NULL,
    received_at TEXT NOT NULL,
    PRIMARY KEY (device_id, seq)
);

-- Concurrent decisions for the user: the other instance's op against the
-- record of this instance. id is 'sc_' + hex; choice '' until the user
-- decided ('local', 'remote'), then the worker publishes the resolution
-- and deletes the row.
CREATE TABLE sync_conflicts (
    id         TEXT PRIMARY KEY,
    kind       TEXT NOT NULL,
    entity     TEXT NOT NULL,
    grp        TEXT NOT NULL,
    op         TEXT NOT NULL,
    choice     TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL,
    UNIQUE (kind, entity, grp)
);
