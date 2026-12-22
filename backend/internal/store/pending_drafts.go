// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package store

import (
	"context"
	"database/sql"
	"errors"
	"fmt"

	"github.com/schotek/malachi/backend/pkg/api"
)

// A draft reaches its Drafts folder late: it is uploaded once it has
// rested (core's draftSyncQuiet) and its copy is a row of the folder only
// after the syncer read it back. Until then the folder's listing carries
// the draft itself, so what a client or the MCP bridge saved shows at
// once. A draft is pending while no row of a Drafts folder of the account
// stands for its copy, by Message-ID or by server identity; a draft that
// was edited after its upload has such a row (the previous version) and
// is not pending. A local draft (a board case's suggested reply) never
// reaches the folder and is never pending.

// PendingDrafts lists the pending drafts of folderID with their
// attachments, newest updated first, at most limit (<= 0:
// api.MaxPendingDrafts). A draft without a copy belongs to the folder
// uploads go to (FolderByRole), one with a copy to the copy's folder.
// Empty (never ErrNotFound) when folderID is not a Drafts folder;
// ErrNotFound when the account has no such folder.
func (s *Store) PendingDrafts(ctx context.Context, accountID, folderID string, limit int) ([]Draft, error) {
	if limit <= 0 {
		limit = api.MaxPendingDrafts
	}
	var role string
	err := s.db.QueryRowContext(ctx, `SELECT role FROM folders WHERE id = ? AND account_id = ?`, folderID, accountID).Scan(&role)
	switch {
	case errors.Is(err, sql.ErrNoRows):
		return nil, ErrNotFound
	case err != nil:
		return nil, fmt.Errorf("folder role: %w", err)
	case api.FolderRole(role) != api.RoleDrafts:
		return nil, nil
	}
	first := 0
	if f, err := s.FolderByRole(ctx, accountID, api.RoleDrafts); err == nil && f.ID == folderID {
		first = 1
	} else if err != nil && !errors.Is(err, ErrNotFound) {
		return nil, err
	}
	rows, err := s.db.QueryContext(ctx, `SELECT `+draftColumns+` FROM drafts
		WHERE account_id = ? AND local = 0
		  AND (server_folder_id = ? OR (server_folder_id = '' AND ? = 1))
		  AND NOT EXISTS (
			SELECT 1 FROM messages m JOIN folders f ON f.id = m.folder_id
			WHERE m.account_id = drafts.account_id AND f.role = ? AND (
				(drafts.rfc_message_id != '' AND m.rfc_message_id = drafts.rfc_message_id)
				OR (m.folder_id = drafts.server_folder_id AND (
					(drafts.server_uid != 0 AND m.uid = drafts.server_uid AND f.uidvalidity = drafts.server_uidvalidity)
					OR (drafts.server_remote_id != '' AND m.remote_id = drafts.server_remote_id)))))
		ORDER BY updated_at DESC, id DESC LIMIT ?`,
		accountID, folderID, first, string(api.RoleDrafts), limit)
	if err != nil {
		return nil, fmt.Errorf("pending drafts: %w", err)
	}
	var out []Draft
	for rows.Next() {
		d, err := scanDraft(rows)
		if err != nil {
			rows.Close()
			return nil, fmt.Errorf("scan draft: %w", err)
		}
		out = append(out, d)
	}
	rows.Close()
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("pending drafts: %w", err)
	}
	for i := range out {
		if out[i].Attachments, err = attachmentsForDraft(ctx, s.db, out[i].ID); err != nil {
			return nil, err
		}
	}
	return out, nil
}
