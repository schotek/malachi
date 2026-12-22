// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package rpc

import (
	"context"

	"github.com/schotek/malachi/backend/pkg/api"
)

func (b *StubBackend) Storage() api.StorageService { return stubStorage{} }

type stubStorage struct{}

func (stubStorage) Detect(context.Context, api.StorageDetectParams) (*api.StorageDetectResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubStorage) LoginStart(context.Context, api.StorageLoginStartParams) (*api.StorageLoginStartResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubStorage) LoginWait(context.Context, api.StorageLoginWaitParams) (*api.StorageLoginWaitResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubStorage) LoginCancel(context.Context, api.StorageLoginCancelParams) (*api.StorageLoginCancelResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubStorage) Browse(context.Context, api.StorageBrowseParams) (*api.StorageBrowseResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubStorage) CreateFolder(context.Context, api.StorageCreateFolderParams) (*api.StorageCreateFolderResult, error) {
	return nil, api.ErrNotImplemented
}
func (stubStorage) Test(context.Context, api.StorageTestParams) (*api.StorageTestResult, error) {
	return nil, api.ErrNotImplemented
}
