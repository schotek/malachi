// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package rpc

import (
	"context"

	"github.com/schotek/malachi/backend/pkg/api"
)

func (b *StubBackend) SyncGroup() api.SyncGroupService { return stubSyncGroup{} }

type stubSyncGroup struct{}

func (stubSyncGroup) Status(context.Context, api.SyncGroupStatusParams) (*api.SyncGroupStatus, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) Probe(context.Context, api.SyncGroupProbeParams) (*api.SyncGroupProbeResult, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) Create(context.Context, api.SyncGroupCreateParams) (*api.SyncGroupStatus, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) Join(context.Context, api.SyncGroupJoinParams) (*api.SyncGroupStatus, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) Unlock(context.Context, api.SyncGroupUnlockParams) (*api.SyncGroupStatus, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) Lock(context.Context, api.SyncGroupLockParams) (*api.SyncGroupStatus, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) Leave(context.Context, api.SyncGroupLeaveParams) (*api.SyncGroupLeaveResult, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) ChangePassword(context.Context, api.SyncGroupChangePasswordParams) (*api.SyncGroupStatus, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) Now(context.Context, api.SyncGroupNowParams) (*api.SyncGroupStatus, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) Conflicts(context.Context, api.SyncGroupConflictsParams) (*api.SyncGroupConflictsResult, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) Resolve(context.Context, api.SyncGroupResolveParams) (*api.SyncGroupStatus, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) RemoveDevice(context.Context, api.SyncGroupRemoveDeviceParams) (*api.SyncGroupStatus, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) SetScopes(context.Context, api.SyncGroupSetScopesParams) (*api.SyncGroupStatus, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) SettingsGet(context.Context, api.SyncGroupSettingsGetParams) (*api.SyncGroupSettingsGetResult, error) {
	return nil, api.ErrNotImplemented
}

func (stubSyncGroup) SettingsPut(context.Context, api.SyncGroupSettingsPutParams) (*api.SyncGroupSettingsPutResult, error) {
	return nil, api.ErrNotImplemented
}
