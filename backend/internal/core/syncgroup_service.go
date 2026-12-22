// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"context"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"slices"
	"strings"
	"sync"
	"time"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/internal/auth"
	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/internal/syncgroup"
	"github.com/schotek/malachi/backend/internal/webstore"
	"github.com/schotek/malachi/backend/pkg/api"
)

// The sync of instances (docs/api.md §4.25, docs/plans/instance-sync.md):
// the syncGroup.* methods, the group key and the worker. The group lives
// in the folder of a storage account; this instance's membership is the
// row of sync_group. The key is in memory while the group is unlocked,
// and in the keyring under the storage account (syncGroupKeyItem) for
// syncGroupRemember when the user asked to remember it; the password is
// never stored.

const (
	syncGroupKeyItem    = "syncGroup.key"
	syncGroupRemember   = 30 * 24 * time.Hour
	syncGroupPushDelay  = 10 * time.Second    // after a local change
	syncGroupPull       = 60 * time.Second    // between rounds
	syncGroupBackoff    = 15 * time.Minute    // the longest wait after failures
	syncGroupCall       = 2 * time.Minute     // one round's storage calls
	syncGroupPendingTTL = 30 * 24 * time.Hour // a waiting op is dropped after
	// syncGroupTriageLease is how long a triage run keeps the others'
	// automatic triage off (a run's timeout is 15 minutes).
	syncGroupTriageLease = 16 * time.Minute
	// metaSyncGroupEnded records why the instance left its group without
	// syncGroup.leave (JSON syncGroupEndedMeta).
	metaSyncGroupEnded = "syncGroup.ended"
)

type syncGroupEndedMeta struct {
	Reason           api.SyncGroupEnded `json:"reason"`
	StorageAccountID string             `json:"storageAccountId"`
}

// syncGroupState is the in-memory state of the sync.
type syncGroupState struct {
	mu    sync.Mutex
	key   *syncgroup.Key
	w     *syncgroup.Writer
	wDev  string // the device the writer is for
	wake  chan struct{}
	kick  *time.Timer
	fails int
	sent  string // the status last notified, JSON
	// triaging is when this instance's triage lease ends (zero: none).
	triaging time.Time
	// repaired is when a round last turned the board's assistant
	// preference back on (keepAssistant).
	repaired time.Time

	round sync.Mutex // one round at a time
	// settings guards the settings document (metaSyncSettings)
	settings sync.Mutex
}

func (st *syncGroupState) getKey() *syncgroup.Key {
	st.mu.Lock()
	defer st.mu.Unlock()
	return st.key
}

func (st *syncGroupState) setKey(k *syncgroup.Key) {
	st.mu.Lock()
	st.key = k
	if k == nil {
		st.w, st.wDev = nil, ""
	}
	st.mu.Unlock()
}

// SyncGroup returns the syncGroup.* service.
func (b *Backend) SyncGroup() api.SyncGroupService { return &syncGroupService{b} }

type syncGroupService struct{ b *Backend }

func (b *Backend) syncGroupNow() time.Time {
	if b.SyncGroupClock != nil {
		return b.SyncGroupClock()
	}
	return time.Now()
}

func (b *Backend) syncGroupKDF() syncgroup.KDF {
	if b.SyncGroupKDF != nil {
		return *b.SyncGroupKDF
	}
	return syncgroup.DefaultKDF
}

// syncGroupErr maps the errors of internal/syncgroup to the contract.
func syncGroupErr(err error) error {
	var apiErr *api.Error
	switch {
	case err == nil:
		return nil
	case errors.As(err, &apiErr):
		return apiErr
	case errors.Is(err, syncgroup.ErrWrongPassword):
		return api.NewError(api.CodeSyncGroupWrongPassword, "the password does not open the sync group")
	case errors.Is(err, syncgroup.ErrFormat):
		return api.NewError(api.CodeSyncGroupFormatUnsupported, "%v", err)
	case errors.Is(err, syncgroup.ErrNoGroup):
		return api.NewError(api.CodeSyncGroupNotFound, "the folder holds no sync group")
	case errors.Is(err, syncgroup.ErrGroupExists):
		return api.NewError(api.CodeSyncGroupExists, "the folder holds a sync group already")
	case errors.Is(err, syncgroup.ErrCorrupt), errors.Is(err, syncgroup.ErrRollback), errors.Is(err, syncgroup.ErrTooLarge):
		return api.NewError(api.CodeSyncGroupCorrupt, "%v", err)
	case errors.Is(err, context.Canceled):
		return api.NewError(api.CodeCancelled, "cancelled")
	}
	if e := webstore.ToAPIError(err); e != nil {
		return e
	}
	return api.NewError(api.CodeServerError, "sync group: %v", err)
}

// syncGroupFiles opens the folder of the storage account.
func (b *Backend) syncGroupFiles(ctx context.Context, accountID string) (syncgroup.Files, error) {
	a, err := b.store.GetAccount(ctx, accountID)
	switch {
	case errors.Is(err, store.ErrNotFound):
		return nil, api.NewError(api.CodeAccountNotFound, "no storage account %q", accountID)
	case err != nil:
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	if a.Config.Kind != api.AccountStorage || a.Config.Storage == nil {
		return nil, api.NewError(api.CodeInvalidArgument, "account %q is not a storage account", accountID)
	}
	pw, err := b.PasswordFor(ctx, accountID)
	if err != nil {
		return nil, err
	}
	return b.openStorage(*a.Config.Storage, pw)
}

// rememberSyncGroupKey keeps the key in the keyring until the returned
// time (zero: not remembered, and a remembered one is forgotten).
func (b *Backend) rememberSyncGroupKey(ctx context.Context, accountID string, k *syncgroup.Key, remember bool) time.Time {
	if !remember {
		_ = b.Keyring.Delete(ctx, api.AccountID(accountID), syncGroupKeyItem)
		return time.Time{}
	}
	if err := b.Keyring.Set(ctx, api.AccountID(accountID), syncGroupKeyItem, k.GroupID()+":"+hex.EncodeToString(k.Bytes())); err != nil {
		b.log.Warn("sync group: remember the key", "err", err)
		return time.Time{}
	}
	return b.syncGroupNow().Add(syncGroupRemember)
}

// loadSyncGroupKey reads a remembered key of the group, forgetting one
// whose time ran out. Nil when there is none.
func (b *Backend) loadSyncGroupKey(ctx context.Context, g store.SyncGroup) *syncgroup.Key {
	if g.KeyExpires.IsZero() {
		return nil
	}
	if !b.syncGroupNow().Before(g.KeyExpires) {
		_ = b.Keyring.Delete(ctx, api.AccountID(g.StorageAccountID), syncGroupKeyItem)
		g.KeyExpires = time.Time{}
		_ = b.store.SaveSyncGroup(ctx, g)
		return nil
	}
	v, err := b.Keyring.Get(ctx, api.AccountID(g.StorageAccountID), syncGroupKeyItem)
	if err != nil {
		if !errors.Is(err, auth.ErrNoSecret) {
			b.log.Warn("sync group: read the key", "err", err)
		}
		return nil
	}
	id, raw, ok := strings.Cut(v, ":")
	bs, err := hex.DecodeString(raw)
	if !ok || err != nil || id != g.GroupID {
		return nil
	}
	k, err := syncgroup.KeyFromBytes(id, bs)
	if err != nil {
		return nil
	}
	return k
}

func checkSyncGroupPassword(pw string) error {
	if len(pw) > api.MaxSyncGroupPasswordBytes || !utf8.ValidString(pw) {
		return api.NewError(api.CodeInvalidArgument, "invalid password")
	}
	if utf8.RuneCountInString(pw) < api.MinSyncGroupPasswordRunes {
		return api.NewError(api.CodeInvalidArgument, "the password needs at least %d characters", api.MinSyncGroupPasswordRunes)
	}
	return nil
}

func cleanDeviceName(s string) (string, error) {
	s = strings.TrimSpace(s)
	if s == "" || len(s) > api.MaxSyncGroupDeviceName || !utf8.ValidString(s) || strings.ContainsFunc(s, func(r rune) bool { return r < ' ' || r == 0x7f }) {
		return "", api.NewError(api.CodeInvalidArgument, "invalid device name")
	}
	return s, nil
}

// --- status --------------------------------------------------------------------------

func (b *Backend) syncGroupStatus(ctx context.Context) (*api.SyncGroupStatus, error) {
	g, err := b.store.GetSyncGroup(ctx)
	if errors.Is(err, store.ErrNotFound) {
		st := &api.SyncGroupStatus{Phase: api.SyncGroupNone}
		if raw, ok, _ := b.store.GetMeta(ctx, metaSyncGroupEnded); ok {
			var m syncGroupEndedMeta
			if json.Unmarshal([]byte(raw), &m) == nil {
				st.Ended, st.StorageAccountID = m.Reason, api.AccountID(m.StorageAccountID)
			}
		}
		return st, nil
	}
	if err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	st := &api.SyncGroupStatus{StorageAccountID: api.AccountID(g.StorageAccountID), GroupID: g.GroupID,
		DeviceID: g.DeviceID, DeviceName: g.DeviceName, LastSync: g.LastSync, LastError: g.LastError,
		KeyRemembered: !g.KeyExpires.IsZero(), KeyExpires: g.KeyExpires}
	sc := b.syncScopes(ctx)
	st.Scopes = &sc
	switch {
	case b.sg.getKey() == nil:
		st.Phase = api.SyncGroupLocked
	case g.LastError != "":
		st.Phase = api.SyncGroupError
	default:
		st.Phase = api.SyncGroupRunning
	}
	st.Devices = append(st.Devices, api.SyncGroupDevice{ID: g.DeviceID, Name: g.DeviceName, Platform: syncGroupPlatform, This: true, LastSeen: g.LastSync})
	peers, err := b.store.SyncPeers(ctx)
	if err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	for _, p := range peers {
		st.Devices = append(st.Devices, api.SyncGroupDevice{ID: p.DeviceID, Name: p.Name, Platform: p.Platform, LastSeen: p.LastSeen})
	}
	cs, err := b.store.SyncConflicts(ctx)
	if err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	for _, c := range cs {
		if c.Choice == "" {
			st.Conflicts++
		}
	}
	pend, err := b.store.SyncPendingOps(ctx)
	if err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	st.Waiting = len(pend)
	return st, nil
}

// notifySyncGroup sends notify.syncGroupState when the status changed
// since the last one sent.
func (b *Backend) notifySyncGroup(ctx context.Context) {
	st, err := b.syncGroupStatus(ctx)
	if err != nil {
		return
	}
	raw, _ := json.Marshal(st)
	b.sg.mu.Lock()
	same := b.sg.sent == string(raw)
	b.sg.sent = string(raw)
	b.sg.mu.Unlock()
	if same {
		return
	}
	if n, ok := b.getNotifier().(api.SyncGroupNotifier); ok {
		n.SyncGroupState(api.SyncGroupStateNotification{Status: *st})
	}
}

func (s *syncGroupService) Status(ctx context.Context, _ api.SyncGroupStatusParams) (*api.SyncGroupStatus, error) {
	return s.b.syncGroupStatus(ctx)
}

func (s *syncGroupService) Probe(ctx context.Context, p api.SyncGroupProbeParams) (*api.SyncGroupProbeResult, error) {
	ctx, cancel := context.WithTimeout(ctx, storageCallTimeout)
	defer cancel()
	files, err := s.b.syncGroupFiles(ctx, string(p.StorageAccountID))
	if err != nil {
		return nil, err
	}
	_, err = syncgroup.LoadGroup(ctx, files)
	switch {
	case errors.Is(err, syncgroup.ErrNoGroup):
		return &api.SyncGroupProbeResult{}, nil
	case errors.Is(err, syncgroup.ErrFormat):
		return &api.SyncGroupProbeResult{HasGroup: true}, nil
	case err != nil:
		return nil, syncGroupErr(err)
	}
	ids, err := syncgroup.ListDevices(ctx, files)
	if err != nil && !syncgroup.IsMissing(err) {
		return nil, syncGroupErr(err)
	}
	return &api.SyncGroupProbeResult{HasGroup: true, Supported: true, Devices: len(ids)}, nil
}

// noSyncGroup refuses create and join while the instance is in a group.
func (b *Backend) noSyncGroup(ctx context.Context) error {
	_, err := b.store.GetSyncGroup(ctx)
	switch {
	case err == nil:
		return api.NewError(api.CodeInvalidArgument, "this instance is in a sync group already: leave it first")
	case !errors.Is(err, store.ErrNotFound):
		return api.NewError(api.CodeStorageError, "%v", err)
	}
	return nil
}

func (s *syncGroupService) Create(ctx context.Context, p api.SyncGroupCreateParams) (*api.SyncGroupStatus, error) {
	return s.b.syncGroupEnter(ctx, string(p.StorageAccountID), p.Password, p.DeviceName, p.Remember, "", p.Scopes)
}

func (s *syncGroupService) Join(ctx context.Context, p api.SyncGroupJoinParams) (*api.SyncGroupStatus, error) {
	if !p.Initial.Valid() {
		return nil, api.NewError(api.CodeInvalidArgument, "unknown initial %q", p.Initial)
	}
	return s.b.syncGroupEnter(ctx, string(p.StorageAccountID), p.Password, p.DeviceName, p.Remember, p.Initial, p.Scopes)
}

// syncGroupEnter creates a group (initial "") or joins one.
func (b *Backend) syncGroupEnter(ctx context.Context, accountID, password, name string, remember bool, initial api.SyncGroupInitial, scopes *api.SyncGroupScopes) (*api.SyncGroupStatus, error) {
	name, err := cleanDeviceName(name)
	if err != nil {
		return nil, err
	}
	if initial == "" {
		if err := checkSyncGroupPassword(password); err != nil {
			return nil, err
		}
	} else if password == "" || len(password) > api.MaxSyncGroupPasswordBytes {
		return nil, api.NewError(api.CodeInvalidArgument, "invalid password")
	}
	b.sg.round.Lock()
	defer b.sg.round.Unlock()
	if err := b.noSyncGroup(ctx); err != nil {
		return nil, err
	}
	cctx, cancel := context.WithTimeout(ctx, syncGroupCall)
	defer cancel()
	files, err := b.syncGroupFiles(cctx, accountID)
	if err != nil {
		return nil, err
	}
	var key *syncgroup.Key
	if initial == "" {
		_, key, err = syncgroup.CreateGroup(cctx, files, rand.Reader, password, b.syncGroupKDF(), b.syncGroupNow())
	} else {
		var gf syncgroup.GroupFile
		if gf, err = syncgroup.LoadGroup(cctx, files); err == nil {
			key, err = syncgroup.Unlock(gf, password)
		}
	}
	if err != nil {
		return nil, syncGroupErr(err)
	}
	dev, err := syncgroup.NewDeviceID(rand.Reader)
	if err != nil {
		return nil, api.NewError(api.CodeInternalError, "%v", err)
	}
	g := store.SyncGroup{GroupID: key.GroupID(), StorageAccountID: accountID, DeviceID: dev, DeviceName: name,
		Initial: string(initial), CreatedAt: b.syncGroupNow()}
	g.KeyExpires = b.rememberSyncGroupKey(ctx, accountID, key, remember)
	if err := b.store.SaveSyncGroup(ctx, g); err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	_ = b.store.DeleteMeta(ctx, metaSyncGroupEnded)
	b.syncGroupForget(ctx) // of an earlier group
	sc := api.SyncGroupScopes{Board: true, Settings: true}
	if scopes != nil {
		sc = *scopes
	}
	if err := b.setSyncScopes(ctx, sc); err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	if initial != api.SyncGroupTakeGroup {
		// publish what this instance has decided so far
		if err := b.syncGroupMarkAll(ctx, sc); err != nil {
			return nil, api.NewError(api.CodeStorageError, "%v", err)
		}
	}
	b.sg.setKey(key)
	// announce this instance to the others right away
	if _, err := b.syncGroupWriter(cctx, files, key, g); err != nil {
		b.log.Info("sync group: announce this instance", "err", err)
	}
	b.syncGroupWake()
	b.notifySyncGroup(ctx)
	return b.syncGroupStatus(ctx)
}

func (s *syncGroupService) Unlock(ctx context.Context, p api.SyncGroupUnlockParams) (*api.SyncGroupStatus, error) {
	b := s.b
	if p.Password == "" || len(p.Password) > api.MaxSyncGroupPasswordBytes {
		return nil, api.NewError(api.CodeInvalidArgument, "invalid password")
	}
	g, err := b.requireSyncGroup(ctx)
	if err != nil {
		return nil, err
	}
	cctx, cancel := context.WithTimeout(ctx, syncGroupCall)
	defer cancel()
	files, err := b.syncGroupFiles(cctx, g.StorageAccountID)
	if err != nil {
		return nil, err
	}
	gf, err := syncgroup.LoadGroup(cctx, files)
	if err != nil {
		return nil, syncGroupErr(err)
	}
	if gf.GroupID != g.GroupID {
		return nil, api.NewError(api.CodeSyncGroupNotFound, "the folder holds another sync group")
	}
	key, err := syncgroup.Unlock(gf, p.Password)
	if err != nil {
		return nil, syncGroupErr(err)
	}
	g.KeyExpires = b.rememberSyncGroupKey(ctx, g.StorageAccountID, key, p.Remember)
	if err := b.store.SaveSyncGroup(ctx, g); err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	b.sg.setKey(key)
	b.syncGroupWake()
	b.notifySyncGroup(ctx)
	return b.syncGroupStatus(ctx)
}

func (b *Backend) requireSyncGroup(ctx context.Context) (store.SyncGroup, error) {
	g, err := b.store.GetSyncGroup(ctx)
	switch {
	case errors.Is(err, store.ErrNotFound):
		return g, api.NewError(api.CodeSyncGroupNotFound, "this instance is in no sync group")
	case err != nil:
		return g, api.NewError(api.CodeStorageError, "%v", err)
	}
	return g, nil
}

func (s *syncGroupService) Lock(ctx context.Context, _ api.SyncGroupLockParams) (*api.SyncGroupStatus, error) {
	b := s.b
	g, err := b.requireSyncGroup(ctx)
	if err != nil {
		return nil, err
	}
	b.sg.round.Lock()
	defer b.sg.round.Unlock()
	b.sg.setKey(nil)
	_ = b.Keyring.Delete(ctx, api.AccountID(g.StorageAccountID), syncGroupKeyItem)
	g.KeyExpires = time.Time{}
	if err := b.store.SaveSyncGroup(ctx, g); err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	b.notifySyncGroup(ctx)
	return b.syncGroupStatus(ctx)
}

func (s *syncGroupService) Leave(ctx context.Context, p api.SyncGroupLeaveParams) (*api.SyncGroupLeaveResult, error) {
	b := s.b
	g, err := b.requireSyncGroup(ctx)
	if err != nil {
		return nil, err
	}
	b.sg.round.Lock()
	defer b.sg.round.Unlock()
	if p.DeleteMyFiles {
		if b.sg.getKey() == nil {
			return nil, api.NewError(api.CodeSyncGroupLocked, "unlock the sync group to delete this instance's files")
		}
		cctx, cancel := context.WithTimeout(ctx, syncGroupCall)
		defer cancel()
		files, err := b.syncGroupFiles(cctx, g.StorageAccountID)
		if err != nil {
			return nil, err
		}
		if err := syncgroup.RemoveDevice(cctx, files, g.DeviceID); err != nil && !syncgroup.IsMissing(err) {
			return nil, syncGroupErr(err)
		}
	}
	b.sg.setKey(nil)
	_ = b.Keyring.Delete(ctx, api.AccountID(g.StorageAccountID), syncGroupKeyItem)
	if err := b.store.LeaveSyncGroup(ctx); err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	_ = b.store.DeleteMeta(ctx, metaSyncGroupEnded)
	b.syncGroupForget(ctx)
	b.notifySyncGroup(ctx)
	return &api.SyncGroupLeaveResult{}, nil
}

func (s *syncGroupService) ChangePassword(ctx context.Context, p api.SyncGroupChangePasswordParams) (*api.SyncGroupStatus, error) {
	b := s.b
	if err := checkSyncGroupPassword(p.NewPassword); err != nil {
		return nil, err
	}
	g, err := b.requireSyncGroup(ctx)
	if err != nil {
		return nil, err
	}
	key := b.sg.getKey()
	if key == nil {
		return nil, api.NewError(api.CodeSyncGroupLocked, "the sync group is locked")
	}
	b.sg.round.Lock()
	defer b.sg.round.Unlock()
	cctx, cancel := context.WithTimeout(ctx, syncGroupCall)
	defer cancel()
	files, err := b.syncGroupFiles(cctx, g.StorageAccountID)
	if err != nil {
		return nil, err
	}
	gf, err := syncgroup.LoadGroup(cctx, files)
	if err != nil {
		return nil, syncGroupErr(err)
	}
	if _, err := syncgroup.Unlock(gf, p.OldPassword); err != nil {
		return nil, syncGroupErr(err)
	}
	if _, err := syncgroup.ChangePassword(cctx, files, rand.Reader, gf, key, p.NewPassword); err != nil {
		return nil, syncGroupErr(err)
	}
	return b.syncGroupStatus(ctx)
}

func (s *syncGroupService) Now(ctx context.Context, _ api.SyncGroupNowParams) (*api.SyncGroupStatus, error) {
	if _, err := s.b.requireSyncGroup(ctx); err != nil {
		return nil, err
	}
	if s.b.sg.getKey() == nil {
		return nil, api.NewError(api.CodeSyncGroupLocked, "the sync group is locked")
	}
	if err := s.b.syncGroupRound(ctx); err != nil {
		return nil, err
	}
	return s.b.syncGroupStatus(ctx)
}

// syncGroupEnd takes this instance out of a group that removed it or was
// replaced; the status says so until it joins again or leaves.
func (b *Backend) syncGroupEnd(ctx context.Context, g store.SyncGroup, why api.SyncGroupEnded) error {
	b.sg.setKey(nil)
	_ = b.Keyring.Delete(ctx, api.AccountID(g.StorageAccountID), syncGroupKeyItem)
	if err := b.store.LeaveSyncGroup(ctx); err != nil {
		return err
	}
	b.syncGroupForget(ctx)
	raw, _ := json.Marshal(syncGroupEndedMeta{Reason: why, StorageAccountID: g.StorageAccountID})
	b.log.Info("sync group: this instance is no longer in its group", "reason", why)
	return b.store.SetMeta(ctx, metaSyncGroupEnded, string(raw))
}

func (s *syncGroupService) RemoveDevice(ctx context.Context, p api.SyncGroupRemoveDeviceParams) (*api.SyncGroupStatus, error) {
	b := s.b
	g, err := b.requireSyncGroup(ctx)
	if err != nil {
		return nil, err
	}
	if p.DeviceID == g.DeviceID {
		return nil, api.NewError(api.CodeInvalidArgument, "this instance leaves with syncGroup.leave")
	}
	if len(p.DeviceID) != 32 || strings.Trim(p.DeviceID, "0123456789abcdef") != "" {
		return nil, api.NewError(api.CodeInvalidArgument, "invalid device id")
	}
	if p.NewPassword != "" {
		if err := checkSyncGroupPassword(p.NewPassword); err != nil {
			return nil, err
		}
		if p.Password == "" || len(p.Password) > api.MaxSyncGroupPasswordBytes {
			return nil, api.NewError(api.CodeInvalidArgument, "the current password is required for a new one")
		}
	}
	if b.sg.getKey() == nil {
		return nil, api.NewError(api.CodeSyncGroupLocked, "the sync group is locked")
	}
	b.sg.round.Lock()
	defer b.sg.round.Unlock()
	cctx, cancel := context.WithTimeout(ctx, syncGroupCall)
	defer cancel()
	files, err := b.syncGroupFiles(cctx, g.StorageAccountID)
	if err != nil {
		return nil, err
	}
	ids, err := syncgroup.ListDevices(cctx, files)
	if err != nil {
		return nil, syncGroupErr(err)
	}
	if !slices.Contains(ids, p.DeviceID) {
		return nil, api.NewError(api.CodeInvalidArgument, "no such instance in the group")
	}
	if p.NewPassword == "" {
		if err := syncgroup.RemoveDevice(cctx, files, p.DeviceID); err != nil && !syncgroup.IsMissing(err) {
			return nil, syncGroupErr(err)
		}
		_ = b.store.DeleteSyncPeer(ctx, p.DeviceID)
		b.notifySyncGroup(ctx)
		return b.syncGroupStatus(ctx)
	}
	gf, err := syncgroup.LoadGroup(cctx, files)
	if err != nil {
		return nil, syncGroupErr(err)
	}
	if _, err := syncgroup.Unlock(gf, p.Password); err != nil {
		return nil, syncGroupErr(err)
	}
	// take in what the others changed until now, then start the group over
	if err := b.syncGroupRoundLocked(ctx); err != nil {
		return nil, syncGroupErr(err)
	}
	_, key, err := syncgroup.ReplaceGroup(cctx, files, rand.Reader, p.NewPassword, b.syncGroupKDF(), b.syncGroupNow())
	if err != nil {
		return nil, syncGroupErr(err)
	}
	g.GroupID, g.Initial, g.LastError = key.GroupID(), "", ""
	g.KeyExpires = b.rememberSyncGroupKey(ctx, g.StorageAccountID, key, !g.KeyExpires.IsZero())
	if err := b.store.ResetSyncGroup(ctx, g); err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	_ = b.store.DeleteMeta(ctx, metaSyncSettingsForeign) // the old group's
	if err := b.syncGroupMarkAll(ctx, b.syncScopes(ctx)); err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	b.sg.setKey(nil) // drops the old writer
	b.sg.setKey(key)
	if _, err := b.syncGroupWriter(cctx, files, key, g); err != nil {
		b.log.Info("sync group: announce this instance", "err", err)
	}
	b.syncGroupWake()
	b.notifySyncGroup(ctx)
	return b.syncGroupStatus(ctx)
}

// --- triage across the group --------------------------------------------------------

// syncGroupTriagingUntil is this instance's lease, zero when none or
// past.
func (b *Backend) syncGroupTriagingUntil() time.Time {
	b.sg.mu.Lock()
	defer b.sg.mu.Unlock()
	if !b.sg.triaging.After(b.syncGroupNow()) {
		return time.Time{}
	}
	return b.sg.triaging
}

// syncGroupTriage takes (on) or gives back this instance's triage lease;
// the next round publishes it.
func (b *Backend) syncGroupTriage(on bool) {
	b.sg.mu.Lock()
	if on {
		b.sg.triaging = b.syncGroupNow().Add(syncGroupTriageLease)
	} else {
		b.sg.triaging = time.Time{}
	}
	b.sg.mu.Unlock()
	b.syncGroupWake()
}

// syncGroupElsewhere is another instance that triages the board now, as
// its head said at the last round.
func (b *Backend) syncGroupElsewhere(ctx context.Context) (string, time.Time) {
	if _, err := b.store.GetSyncGroup(ctx); err != nil {
		return "", time.Time{}
	}
	peers, err := b.store.SyncPeers(ctx)
	if err != nil {
		return "", time.Time{}
	}
	now := b.syncGroupNow()
	var name string
	var until time.Time
	for _, p := range peers {
		var h syncgroup.Head
		if json.Unmarshal([]byte(p.Head), &h) != nil || !h.TriagingUntil.After(now) {
			continue
		}
		t := h.TriagingUntil
		if t.After(now.Add(syncGroupTriageLease)) {
			t = now.Add(syncGroupTriageLease) // a lease is never longer
		}
		if t.After(until) {
			name, until = p.Name, t
		}
	}
	return name, until
}

// syncGroupRunFigures sums the other instances' runs: cases annotated by
// automatic runs started since dayStart, and the usage of runs ended
// since.
func (b *Backend) syncGroupRunFigures(ctx context.Context, dayStart, since time.Time) (int, api.BoardUsageTotal) {
	var annotated int
	var usage api.BoardUsageTotal
	recs, err := b.store.SyncRecordsOfKind(ctx, store.SyncKindBoardRun)
	if err != nil {
		return 0, usage
	}
	for _, r := range recs {
		if r.OwnOp != "" {
			continue // this instance's: counted from its own runs
		}
		var v syncRunValue
		if json.Unmarshal(readEntry(r).Value, &v) != nil {
			continue
		}
		if v.Trigger == api.TriggerAuto && !v.Started.Before(dayStart) {
			annotated += v.Annotated
		}
		if v.Usage != nil && !v.Ended.Before(since) {
			u := v.Usage.Clamped()
			usage.Runs++
			usage.InputTokens += u.InputTokens
			usage.OutputTokens += u.OutputTokens
			usage.CacheCreationInputTokens += u.CacheCreationInputTokens
			usage.CacheReadInputTokens += u.CacheReadInputTokens
			usage.LowerBound = usage.LowerBound || u.LowerBound
		}
	}
	return annotated, usage
}

// --- the worker ----------------------------------------------------------------------

// syncGroupWake asks the worker for a round now.
func (b *Backend) syncGroupWake() {
	b.sg.mu.Lock()
	w := b.sg.wake
	b.sg.mu.Unlock()
	if w == nil {
		return
	}
	select {
	case w <- struct{}{}:
	default:
	}
}

// syncGroupChanged is told of a change of the user's on the board, to
// the local tasks or to the shared settings: a round follows after
// syncGroupPushDelay (more changes meanwhile wait with it).
func (b *Backend) syncGroupChanged() {
	b.sg.mu.Lock()
	defer b.sg.mu.Unlock()
	if b.sg.wake == nil || b.sg.key == nil || b.sg.kick != nil {
		return
	}
	delay := syncGroupPushDelay
	if b.syncGroupOnDemand.Load() {
		delay = syncGroupOnDemandDelay
	}
	b.sg.kick = time.AfterFunc(delay, func() {
		b.sg.mu.Lock()
		b.sg.kick = nil
		b.sg.mu.Unlock()
		b.syncGroupWake()
	})
}

// SyncGroupRoundsEnv chooses when the sync group runs its rounds
// (docs/api.md §4.25): unset or "auto", the worker's own rounds; "on-demand"
// (SyncGroupRoundsOnDemand), only on syncGroup.now and a short while
// after a local change, for a host whose daemon must not use the network
// in the background on its own.
const (
	SyncGroupRoundsEnv      = "MALACHI_SYNC_GROUP_ROUNDS"
	SyncGroupRoundsOnDemand = "on-demand"
)

// SetSyncGroupRounds sets when the sync group runs its rounds: true, only
// on demand (SyncGroupRoundsEnv). Called before StartSync.
func (b *Backend) SetSyncGroupRounds(onDemand bool) { b.syncGroupOnDemand.Store(onDemand) }

// syncGroupOnDemandDelay is the wait after a local change when rounds run
// on demand (SyncGroupRoundsOnDemand): shorter, no other round follows. A
// variable for the tests.
var syncGroupOnDemandDelay = 5 * time.Second

// The computer's sleep: the worker reads the wall clock every
// syncGroupClockCheck; a tick that comes much later than that (the
// monotonic clock stops in a sleep on macOS and Linux, a missed tick
// fires at once on resume on Windows) is a resume. The failures are then
// forgotten and a round runs after syncGroupResumeDelay (the network may
// still be coming up); for syncGroupResumeWindow a failed round is tried
// again after syncGroupResumeRetry instead of the growing wait. Variables
// for the tests.
var (
	syncGroupClockCheck   = 20 * time.Second
	syncGroupResumeDelay  = 5 * time.Second
	syncGroupResumeRetry  = 15 * time.Second
	syncGroupResumeWindow = 2 * time.Minute
)

// syncGroupResumed tells whether a clock check whose last one read the
// wall clock at prev sees a sleep of the computer at now. A variable for
// the tests.
var syncGroupResumed = func(prev, now time.Time, every time.Duration) bool {
	return now.Round(0).Sub(prev.Round(0)) > every+30*time.Second
}

// startSyncGroup runs the worker until ctx ends: a round at start, every
// syncGroupPull, on a wake, soon after the computer wakes from sleep, and
// after failures with a growing wait. With rounds on demand only a wake
// (syncGroup.now, a local change) runs one.
func (b *Backend) startSyncGroup(ctx context.Context) <-chan struct{} {
	done := make(chan struct{})
	wake := make(chan struct{}, 1)
	b.sg.mu.Lock()
	b.sg.wake = wake
	b.sg.mu.Unlock()
	if g, err := b.store.GetSyncGroup(ctx); err == nil && b.sg.getKey() == nil {
		b.sg.setKey(b.loadSyncGroupKey(ctx, g))
	}
	go func() {
		defer close(done)
		defer func() {
			b.sg.mu.Lock()
			b.sg.wake = nil
			if b.sg.kick != nil {
				b.sg.kick.Stop()
				b.sg.kick = nil
			}
			b.sg.mu.Unlock()
		}()
		onDemand := b.syncGroupOnDemand.Load()
		var clock <-chan time.Time
		if !onDemand {
			c := time.NewTicker(syncGroupClockCheck)
			defer c.Stop()
			clock = c.C
		}
		checked := time.Now()
		var resumedUntil time.Time
		wait := time.Duration(0)
		for {
			var tick <-chan time.Time
			var t *time.Timer
			if !onDemand {
				t = time.NewTimer(wait)
				tick = t.C
			}
			due := time.Now().Add(wait)
			resumed := false
			select {
			case <-ctx.Done():
				if t != nil {
					t.Stop()
				}
				return
			case <-wake:
				if t != nil {
					t.Stop()
				}
			case <-tick:
			case now := <-clock:
				t.Stop()
				resumed = syncGroupResumed(checked, now, syncGroupClockCheck)
				checked = now
				if !resumed {
					wait = max(0, time.Until(due))
					continue
				}
			}
			if resumed {
				b.log.Info("sync group: the computer woke up", "round", syncGroupResumeDelay)
				b.sg.fails = 0
				resumedUntil = time.Now().Add(syncGroupResumeWindow)
				wait = syncGroupResumeDelay
				continue
			}
			if b.sg.getKey() == nil {
				wait = syncGroupPull
				continue
			}
			if err := b.syncGroupRound(ctx); err != nil && ctx.Err() == nil {
				if time.Now().Before(resumedUntil) {
					wait = syncGroupResumeRetry
					b.log.Info("sync group: round failed after a sleep", "err", err, "retry", wait)
					continue
				}
				b.sg.fails++
				wait = min(syncGroupPull<<min(b.sg.fails, 8), syncGroupBackoff)
				b.log.Info("sync group: round failed", "err", err, "retry", wait)
				continue
			}
			b.sg.fails = 0
			wait = syncGroupPull
		}
	}()
	return done
}
