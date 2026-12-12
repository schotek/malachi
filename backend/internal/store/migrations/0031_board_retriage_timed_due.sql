-- SPDX-FileCopyrightText: 2026 Vladislav Janeček
-- SPDX-License-Identifier: AGPL-3.0-only

-- 0031_board_retriage_timed_due: the annotations written before 0030 with
-- a deadline that has a time go back to the triage queue, once, so that
-- the assistant says whether the time is when an event starts
-- (due_starts) or when something is due.
--
-- An annotation is stale when its input_key is not the case's current one
-- (board.queue offers the case again); '' is never a current key. Taken:
-- a deadline (due_at set) that is not a day (due_all_day 0, and not the
-- noon UTC the daemon reads as a day in rows older than 0029), of a case
-- with no event made of a deadline (board_case_events): an event the user
-- already made stays as it is. The rest of the board is left alone.
--
-- Never edit this file after commit.

UPDATE board_annotations SET input_key = ''
WHERE due_at != ''
  AND due_all_day = 0
  AND due_starts = 0
  AND strftime('%H:%M:%S', due_at) != '12:00:00'
  AND NOT EXISTS (SELECT 1 FROM board_case_events e WHERE e.case_id = board_annotations.case_id);
