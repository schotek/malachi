-- SPDX-FileCopyrightText: 2026 Vladislav Janeček
-- SPDX-License-Identifier: AGPL-3.0-only

-- 0030_board_due_starts: a deadline of the board that is the start of an
-- event the user attends (a meeting, a party), not a moment by which
-- something is due (docs/api.md §4.13 BoardDue).
--
-- board_annotations.due_starts: 1 when the assistant gave due_at as the
-- moment something begins; always 0 with due_all_day. Rows written before
-- this migration keep 0: a deadline. No trigger.
--
-- Never edit this file after commit.

ALTER TABLE board_annotations ADD COLUMN due_starts INTEGER NOT NULL DEFAULT 0;
