// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package rpc

import (
	"context"

	"github.com/schotek/malachi/backend/pkg/api"
)

// The task methods (docs/api.md §4.23), board.linkTask and the task
// proposals of the assistant answer notImplemented until internal/core
// implements them.

func (b *StubBackend) Tasks() api.TaskService { return stubTasks{} }

type stubTasks struct{}

func (stubTasks) ListLists(context.Context, api.TaskListListParams) (*api.TaskListListResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubTasks) SetList(context.Context, api.TaskListSetParams) (*api.TaskListSetResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubTasks) ListTasks(context.Context, api.TaskListParams) (*api.TaskListResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubTasks) GetTask(context.Context, api.TaskGetParams) (*api.TaskGetResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubTasks) CreateTask(context.Context, api.TaskCreateParams) (*api.TaskCreateResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubTasks) UpdateTask(context.Context, api.TaskUpdateParams) (*api.TaskUpdateResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubTasks) CompleteTask(context.Context, api.TaskCompleteParams) (*api.TaskCompleteResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubTasks) DeleteTask(context.Context, api.TaskDeleteParams) (*api.TaskDeleteResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubTasks) SearchTasks(context.Context, api.TaskSearchParams) (*api.TaskSearchResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubTasks) SnoozeAlert(context.Context, api.TaskSnoozeAlertParams) (*api.TaskSnoozeAlertResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubTasks) DismissAlert(context.Context, api.TaskDismissAlertParams) (*api.TaskDismissAlertResult, error) {
	return nil, api.ErrNotImplemented
}

func (stubBoard) LinkTask(context.Context, api.BoardLinkTaskParams) (*api.BoardLinkTaskResult, error) {
	return nil, api.ErrNotImplemented
}

func (stubAssistant) TaskPropose(context.Context, api.AssistantTaskProposeParams) (*api.AssistantTaskProposeResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubAssistant) TaskProposalGet(context.Context, api.AssistantTaskProposalGetParams) (*api.AssistantTaskProposalGetResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubAssistant) TaskProposalResolve(context.Context, api.AssistantTaskProposalResolveParams) (*api.AssistantTaskProposalResolveResult, error) {
	return nil, api.ErrNotImplemented
}
