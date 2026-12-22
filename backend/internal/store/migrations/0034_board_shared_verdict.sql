-- SPDX-FileCopyrightText: 2026 Vladislav Janeček
-- SPDX-License-Identifier: AGPL-3.0-only

-- 0034_board_shared_verdict: the board is the same on every instance of a
-- sync group (docs/plans/instance-sync.md §2.4, §2.7).
--
-- An annotation remembers the Message-IDs it was made over (inputs, bare,
-- one per line, sorted) and the Date of the newest of them
-- (inputs_newest): it stays in force while the case counts no member
-- that is outside inputs and newer than inputs_newest, whatever the
-- case's input_key becomes (an older message another instance does not
-- hold, a row stored anew). '' is an annotation of before this
-- migration: valid by input_key alone, as it was.
--
-- A case remembers what this instance's own rules say (local_state,
-- local_reason) beside the verdict in force (rule_state, rule_reason),
-- which may be another instance's: verdict_inputs and verdict_newest are
-- then what that verdict was made over, as for an annotation; '' means
-- the verdict in force is this instance's own.
--
-- An instance in a group publishes its verdicts once.
--
-- Never edit this file after commit.

ALTER TABLE board_annotations ADD COLUMN inputs TEXT NOT NULL DEFAULT '';
ALTER TABLE board_annotations ADD COLUMN inputs_newest TEXT NOT NULL DEFAULT '';

ALTER TABLE board_cases ADD COLUMN local_state TEXT NOT NULL DEFAULT '';
ALTER TABLE board_cases ADD COLUMN local_reason TEXT NOT NULL DEFAULT '';
ALTER TABLE board_cases ADD COLUMN verdict_inputs TEXT NOT NULL DEFAULT '';
ALTER TABLE board_cases ADD COLUMN verdict_newest TEXT NOT NULL DEFAULT '';

UPDATE board_cases SET local_state = rule_state, local_reason = rule_reason WHERE rule_reason != 'kept';

INSERT INTO sync_dirty (kind, entity, grp)
SELECT 'board.verdict', id, 'verdict' FROM board_cases
WHERE orphaned_at = '' AND rule_reason != 'kept' AND EXISTS (SELECT 1 FROM sync_group);
