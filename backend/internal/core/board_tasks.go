// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"context"
	"errors"

	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/pkg/api"
)

// board.linkTask (docs/api.md §4.13): the user made a task of a case's
// deadline or of one of its to-dos. The link is the daemon's
// (board_case_tasks, migration 0032); it goes when the task leaves the
// store (store.TouchBoardTasks, after every task write and pass).

func (s *boardService) LinkTask(ctx context.Context, p api.BoardLinkTaskParams) (*api.BoardLinkTaskResult, error) {
	if _, err := s.requireBoard(ctx); err != nil {
		return nil, err
	}
	if p.TaskID == "" {
		return nil, boardInvalid("taskId is required")
	}
	switch p.Source {
	case api.BoardTaskFromDue, api.BoardTaskFromTask:
	default:
		return nil, boardInvalid("unknown source")
	}
	c, err := s.caseOf(ctx, p.CaseID)
	if err != nil {
		return nil, err
	}
	if _, err := s.b.store.GetTask(ctx, string(p.TaskID)); err != nil {
		if errors.Is(err, store.ErrNotFound) {
			return nil, taskNotFound()
		}
		return nil, boardErr(err)
	}
	stored, err := s.b.store.LinkBoardTask(ctx, c.ID, string(p.TaskID), p.Source, p.Item)
	switch {
	case errors.Is(err, store.ErrBoardNoAnnotation):
		return nil, boardInvalid("the case has no current annotation")
	case errors.Is(err, store.ErrBoardNoDeadline):
		return nil, boardInvalid("the case has no current deadline")
	case errors.Is(err, store.ErrBoardNoItem):
		return nil, boardInvalid("the annotation has no such to-do")
	case err != nil:
		return nil, boardErr(err)
	}
	if stored.Version != c.Version {
		s.b.notifyBoard(false, c.AccountID)
		s.b.syncGroupChanged()
	}
	return &api.BoardLinkTaskResult{Case: toAPIBoardCase(stored, s.b.boardNow())}, nil
}
