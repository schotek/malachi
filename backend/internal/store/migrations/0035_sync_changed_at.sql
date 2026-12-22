-- SPDX-FileCopyrightText: 2026 Vladislav Janeček
-- SPDX-License-Identifier: AGPL-3.0-only

-- 0035_sync_changed_at: when a record of the sync group was last changed
-- here (docs/plans/instance-sync.md §12). The round stamps an op when it
-- publishes it, which on an instance that was offline is long after the
-- user's change; the local task list goes by the newest change, so its
-- ops carry the time of the change itself. RFC 3339 UTC with
-- milliseconds; '' for a row marked before this migration (the round
-- then takes its publish time).
--
-- Never edit this file after commit.

ALTER TABLE sync_dirty ADD COLUMN changed_at TEXT NOT NULL DEFAULT '';
