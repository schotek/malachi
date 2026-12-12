-- SPDX-FileCopyrightText: 2026 Vladislav Janeček
-- SPDX-License-Identifier: AGPL-3.0-only

-- 0029_board_due_calendar: a deadline of the board that names a day and
-- no time, and the calendar events the user made of deadlines
-- (docs/api.md §4.13 BoardDue, board.linkEvent;
-- docs/plans/board-deadline-calendar.md).
--
-- board_annotations.due_all_day: 1 when the assistant gave the deadline
-- as a bare date; due_at is then noon UTC of that day, as before. Rows
-- written before this migration keep 0; the daemon reads a due_at of
-- exactly noon UTC as a day.
--
-- board_case_events links a case to an event the user created from its
-- deadline in a client's New Event window. due_at is the deadline the
-- event was made of: the link shows only while the annotation still has
-- that deadline and the event is still in cal_events. A row goes with its
-- case (ON DELETE CASCADE); the daemon removes rows whose event left the
-- calendar cache. No trigger. Times are RFC 3339 UTC.
--
-- Never edit this file after commit.

ALTER TABLE board_annotations ADD COLUMN due_all_day INTEGER NOT NULL DEFAULT 0;

CREATE TABLE board_case_events (
    case_id    TEXT NOT NULL REFERENCES board_cases(id) ON DELETE CASCADE,
    event_id   TEXT NOT NULL,
    due_at     TEXT NOT NULL,
    created_at TEXT NOT NULL,
    PRIMARY KEY (case_id, event_id)
);

CREATE INDEX board_case_events_event ON board_case_events (event_id);
