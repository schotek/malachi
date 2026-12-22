// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"context"
	"encoding/json"
	"errors"
	"slices"
	"sort"

	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/internal/syncgroup"
	"github.com/schotek/malachi/backend/pkg/api"
)

// The settings of the sync group (phase 2, docs/plans/instance-sync.md
// §4 and §11 Y4): the clients' shared settings, which the daemon keeps
// for them as a document of client values (syncGroup.settingsGet and
// settingsPut), the board's preferences (board.prefs), and the scopes of
// what an instance shares. The table of the shared keys and how their
// ids travel is internal/syncgroup/settings.go.

const (
	// metaSyncSettings is the document of the clients' values of the
	// shared keys (JSON object key → value). It stays when the instance
	// leaves its group: it is the clients' own copy.
	metaSyncSettings = "syncGroup.settings"
	// metaSyncSettingsForeign keeps, per key, the list items another
	// instance shared that name an account or a folder not here (JSON
	// object key → [item]); dropped with the group.
	metaSyncSettingsForeign = "syncGroup.settings.foreign"
	// metaSyncScopes is what this instance shares (api.SyncGroupScopes);
	// none: everything. Dropped with the group.
	metaSyncScopes = "syncGroup.scopes"
)

// --- scopes ---------------------------------------------------------------------------

func (b *Backend) syncScopes(ctx context.Context) api.SyncGroupScopes {
	sc := api.SyncGroupScopes{Board: true, Settings: true}
	if raw, ok, err := b.store.GetMeta(ctx, metaSyncScopes); err == nil && ok {
		_ = json.Unmarshal([]byte(raw), &sc)
	}
	on := sc.TasksOn() // stored before tasks were shared: on
	sc.Tasks = &on
	return sc
}

func (b *Backend) setSyncScopes(ctx context.Context, sc api.SyncGroupScopes) error {
	raw, _ := json.Marshal(sc)
	return b.store.SetMeta(ctx, metaSyncScopes, string(raw))
}

// syncScopeOn reports whether records of the kind are shared.
func syncScopeOn(sc api.SyncGroupScopes, kind string) bool {
	switch kind {
	case store.SyncKindSettings:
		return sc.Settings
	case store.SyncKindTask:
		return sc.TasksOn()
	case store.SyncKindBoardTask:
		// a case's link to a task needs both
		return sc.TasksOn() && sc.Board
	}
	return sc.Board
}

// syncGroupMarkAll marks everything of the scopes to publish.
func (b *Backend) syncGroupMarkAll(ctx context.Context, sc api.SyncGroupScopes) error {
	if sc.Board {
		if err := b.store.MarkBoardSyncAll(ctx); err != nil {
			return err
		}
	}
	if sc.TasksOn() {
		if err := b.store.MarkTaskSyncAll(ctx); err != nil {
			return err
		}
	}
	if sc.Settings {
		return b.markSyncSettingsAll(ctx)
	}
	return nil
}

// syncGroupForget drops what belongs to the group: the scopes and the
// foreign items (the settings document stays).
func (b *Backend) syncGroupForget(ctx context.Context) {
	_ = b.store.DeleteMeta(ctx, metaSyncScopes)
	_ = b.store.DeleteMeta(ctx, metaSyncSettingsForeign)
}

func (s *syncGroupService) SetScopes(ctx context.Context, p api.SyncGroupSetScopesParams) (*api.SyncGroupStatus, error) {
	b := s.b
	if _, err := b.requireSyncGroup(ctx); err != nil {
		return nil, err
	}
	next := api.SyncGroupScopes(p)
	b.sg.round.Lock()
	prev := b.syncScopes(ctx)
	if next.Tasks == nil {
		next.Tasks = prev.Tasks // a client of before: unchanged
	}
	err := b.setSyncScopes(ctx, next)
	tasksOn := next.TasksOn() && !prev.TasksOn()
	on := api.SyncGroupScopes{Board: next.Board && !prev.Board, Settings: next.Settings && !prev.Settings, Tasks: &tasksOn}
	if err == nil && (on.Board || on.Settings || tasksOn) {
		// What this instance has of the scope goes out, and the others'
		// journals are read again from their start: what they changed
		// while the scope was off arrives, and differences meet as
		// conflicts.
		if err = b.syncGroupMarkAll(ctx, on); err == nil {
			err = b.store.RereadSyncPeers(ctx)
		}
	}
	b.sg.round.Unlock()
	if err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	b.syncGroupWake()
	b.notifySyncGroup(ctx)
	return b.syncGroupStatus(ctx)
}

// --- the settings document --------------------------------------------------------------

func (b *Backend) syncSettingsDoc(ctx context.Context) (map[string]json.RawMessage, error) {
	doc := map[string]json.RawMessage{}
	raw, ok, err := b.store.GetMeta(ctx, metaSyncSettings)
	if err != nil {
		return nil, err
	}
	if ok && json.Unmarshal([]byte(raw), &doc) != nil {
		b.log.Warn("sync group: unreadable settings, starting over")
		doc = map[string]json.RawMessage{}
	}
	return doc, nil
}

func (b *Backend) saveSyncSettingsDoc(ctx context.Context, doc map[string]json.RawMessage) error {
	raw, err := json.Marshal(doc)
	if err != nil {
		return err
	}
	return b.store.SetMeta(ctx, metaSyncSettings, string(raw))
}

func (b *Backend) syncSettingsForeign(ctx context.Context) map[string][]json.RawMessage {
	out := map[string][]json.RawMessage{}
	if raw, ok, err := b.store.GetMeta(ctx, metaSyncSettingsForeign); err == nil && ok {
		_ = json.Unmarshal([]byte(raw), &out)
	}
	return out
}

func (b *Backend) setSyncSettingsForeign(ctx context.Context, key string, items []json.RawMessage) error {
	all := b.syncSettingsForeign(ctx)
	if len(items) == 0 {
		if _, ok := all[key]; !ok {
			return nil
		}
		delete(all, key)
	} else {
		all[key] = items
	}
	if len(all) == 0 {
		return b.store.DeleteMeta(ctx, metaSyncSettingsForeign)
	}
	raw, _ := json.Marshal(all)
	return b.store.SetMeta(ctx, metaSyncSettingsForeign, string(raw))
}

// markSyncSettingsAll marks every setting this instance holds to publish:
// the clients' stored values and the board's preferences when written.
func (b *Backend) markSyncSettingsAll(ctx context.Context) error {
	b.sg.settings.Lock()
	doc, err := b.syncSettingsDoc(ctx)
	b.sg.settings.Unlock()
	if err != nil {
		return err
	}
	keys := make([]string, 0, len(doc)+1)
	for k := range doc {
		if syncgroup.IsClientSetting(k) {
			keys = append(keys, k)
		}
	}
	if _, ok, err := b.store.GetMeta(ctx, metaBoardPrefs); err != nil {
		return err
	} else if ok {
		keys = append(keys, syncgroup.BoardPrefsKey)
	}
	for _, k := range keys {
		if err := b.store.MarkSyncDirty(ctx, store.SyncKindSettings, k, store.SyncSettingsGroup); err != nil {
			return err
		}
	}
	return nil
}

func (s *syncGroupService) SettingsGet(ctx context.Context, _ api.SyncGroupSettingsGetParams) (*api.SyncGroupSettingsGetResult, error) {
	b := s.b
	b.sg.settings.Lock()
	doc, err := b.syncSettingsDoc(ctx)
	b.sg.settings.Unlock()
	if err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	out := &api.SyncGroupSettingsGetResult{Values: map[string]json.RawMessage{}, Shared: syncgroup.ClientSettings()}
	for k, v := range doc {
		if syncgroup.IsClientSetting(k) {
			out.Values[k] = v
		}
	}
	return out, nil
}

func (s *syncGroupService) SettingsPut(ctx context.Context, p api.SyncGroupSettingsPutParams) (*api.SyncGroupSettingsPutResult, error) {
	b := s.b
	if len(p.Values) > api.MaxSyncGroupSettingsKeys {
		return nil, api.NewError(api.CodeInvalidArgument, "more than %d settings", api.MaxSyncGroupSettingsKeys)
	}
	out := &api.SyncGroupSettingsPutResult{Ignored: []string{}}
	b.sg.settings.Lock()
	doc, err := b.syncSettingsDoc(ctx)
	if err != nil {
		b.sg.settings.Unlock()
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	var changed []string
	for k, raw := range p.Values {
		v, ok := syncgroup.CleanClientValue(k, raw)
		if !ok {
			out.Ignored = append(out.Ignored, k)
			continue
		}
		if cur, has := doc[k]; has && sameJSON(cur, v) {
			continue
		}
		doc[k] = v
		changed = append(changed, k)
	}
	if len(changed) > 0 {
		err = b.saveSyncSettingsDoc(ctx, doc)
	}
	b.sg.settings.Unlock()
	if err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	for _, k := range changed {
		if err := b.store.MarkSyncDirty(ctx, store.SyncKindSettings, k, store.SyncSettingsGroup); err != nil {
			return nil, api.NewError(api.CodeStorageError, "%v", err)
		}
	}
	if len(changed) > 0 {
		b.syncGroupChanged()
	}
	sort.Strings(out.Ignored)
	return out, nil
}

func (b *Backend) notifySyncSettings(keys []string) {
	if len(keys) == 0 {
		return
	}
	sort.Strings(keys)
	if n, ok := b.getNotifier().(api.SyncSettingsNotifier); ok {
		n.SyncSettingsChanged(api.SyncSettingsChangedNotification{Keys: keys})
	}
}

// --- ids ------------------------------------------------------------------------------------

// syncAccountTags is every account's tag under the group key.
func (b *Backend) syncAccountTags(ctx context.Context, key *syncgroup.Key) (map[string]string, error) {
	accounts, err := b.store.ListAccounts(ctx)
	if err != nil {
		return nil, err
	}
	tags := map[string]string{}
	for _, a := range accounts {
		kind := a.Config.Kind
		if kind == "" {
			kind = api.AccountIMAP // the default kind, however a config spells it
		}
		tags[a.ID] = key.AccountTag(string(kind), a.Email, a.Realm)
	}
	return tags, nil
}

// syncSettingsMapper translates ids for syncgroup's settings.
type syncSettingsMapper struct {
	ctx     context.Context
	b       *Backend
	tags    map[string]string // account id → tag
	ids     map[string]string // tag → account id
	folders map[string][]store.Folder
}

func newSyncSettingsMapper(ctx context.Context, b *Backend, tags map[string]string) *syncSettingsMapper {
	m := &syncSettingsMapper{ctx: ctx, b: b, tags: tags, ids: map[string]string{}, folders: map[string][]store.Folder{}}
	for id, tag := range tags {
		m.ids[tag] = id
	}
	return m
}

func (m *syncSettingsMapper) AccountTag(id string) string { return m.tags[id] }
func (m *syncSettingsMapper) AccountOf(tag string) string { return m.ids[tag] }

func (m *syncSettingsMapper) list(accountID string) []store.Folder {
	if fs, ok := m.folders[accountID]; ok {
		return fs
	}
	fs, err := m.b.store.ListFolders(m.ctx, accountID)
	if err != nil {
		m.b.log.Warn("sync group: folders of a setting", "err", err)
	}
	m.folders[accountID] = fs
	return fs
}

func (m *syncSettingsMapper) FolderRef(accountID, folderID string) (string, string, bool) {
	if m.tags[accountID] == "" {
		return "", "", false
	}
	for _, f := range m.list(accountID) {
		if f.ID == folderID {
			role := string(f.Role)
			if f.Role == api.RoleNone {
				role = ""
			}
			return role, f.Path, true
		}
	}
	return "", "", false
}

func (m *syncSettingsMapper) FolderOf(accountID, role, path string) string {
	fs := m.list(accountID)
	if role != "" && role != string(api.RoleNone) {
		var hit []string
		for _, f := range fs {
			if string(f.Role) == role {
				hit = append(hit, f.ID)
			}
		}
		if len(hit) == 1 {
			return hit[0]
		}
	}
	if path != "" {
		for _, f := range fs {
			if f.Path == path {
				return f.ID
			}
		}
	}
	return ""
}

// mapper is the round's id translation.
func (x *syncRound) mapper(ctx context.Context) *syncSettingsMapper {
	if x.ids == nil {
		x.ids = newSyncSettingsMapper(ctx, x.b, x.tags)
	}
	return x.ids
}

// --- the round --------------------------------------------------------------------------

// localSetting is a setting's value here in the group's words.
func (x *syncRound) localSetting(ctx context.Context, key string) (json.RawMessage, bool, error) {
	if _, ok := syncgroup.Setting(key); !ok {
		return nil, false, nil
	}
	var value json.RawMessage
	if key == syncgroup.BoardPrefsKey {
		if _, ok, err := x.b.store.GetMeta(ctx, metaBoardPrefs); err != nil || !ok {
			return nil, false, err
		}
		p, err := x.b.boardPrefs(ctx)
		if err != nil {
			return nil, false, err
		}
		value, _ = json.Marshal(p)
	} else {
		x.b.sg.settings.Lock()
		doc, err := x.b.syncSettingsDoc(ctx)
		x.b.sg.settings.Unlock()
		if err != nil {
			return nil, false, err
		}
		if value = doc[key]; value == nil {
			return nil, false, nil
		}
	}
	w, ok := syncgroup.ToWire(key, value, x.b.syncSettingsForeign(ctx)[key], x.mapper(ctx))
	if !ok {
		x.b.log.Info("sync group: a setting is not published", "key", key)
	}
	return w, ok, nil
}

// applySetting writes another instance's value of a setting.
func (x *syncRound) applySetting(ctx context.Context, key string, op syncgroup.Op) (applyResult, error) {
	value, foreign, keep, ok := syncgroup.FromWire(key, op.Value, x.mapper(ctx))
	if !ok {
		return applyResult{}, nil
	}
	if err := x.b.setSyncSettingsForeign(ctx, key, foreign); err != nil {
		return applyResult{}, err
	}
	if keep {
		// it names an account not here: this instance's value stays
		return applyResult{}, nil
	}
	if key == syncgroup.BoardPrefsKey {
		var p api.BoardPreferences
		if json.Unmarshal(value, &p) != nil {
			return applyResult{}, nil
		}
		_, changed, err := x.b.putBoardPrefs(ctx, p, true)
		var apiErr *api.Error
		if errors.As(err, &apiErr) && apiErr.Code == api.CodeInvalidArgument {
			return applyResult{}, nil
		}
		return applyResult{done: changed}, err
	}
	x.b.sg.settings.Lock()
	defer x.b.sg.settings.Unlock()
	doc, err := x.b.syncSettingsDoc(ctx)
	if err != nil {
		return applyResult{}, err
	}
	if cur, has := doc[key]; has && sameJSON(cur, value) {
		return applyResult{}, nil
	}
	doc[key] = value
	if err := x.b.saveSyncSettingsDoc(ctx, doc); err != nil {
		return applyResult{}, err
	}
	if x.settings == nil {
		x.settings = map[string]bool{}
	}
	x.settings[key] = true
	return applyResult{done: true}, nil
}

// settingConflict is a conflict of a setting for syncGroup.conflicts.
func (b *Backend) settingConflict(ctx context.Context, x *syncRound, r store.SyncConflictRow, op syncgroup.Op) api.SyncConflict {
	var local json.RawMessage
	if r.Entity == syncgroup.BoardPrefsKey {
		if p, err := b.boardPrefs(ctx); err == nil {
			local, _ = json.Marshal(p)
		}
	} else {
		b.sg.settings.Lock()
		doc, _ := b.syncSettingsDoc(ctx)
		b.sg.settings.Unlock()
		local = doc[r.Entity]
	}
	c := api.SyncConflict{ID: r.ID, Kind: api.SyncConflictSetting, Key: r.Entity, Local: api.SyncConflictVersion{Value: local}}
	if x.key != nil {
		if v, _, keep, ok := syncgroup.FromWire(r.Entity, op.Value, x.mapper(ctx)); ok && !keep {
			c.Remote.Value = v
		}
	}
	return c
}

// sortedKeys lists a set.
func sortedKeys(m map[string]bool) []string {
	out := slices.Collect(mapKeys(m))
	sort.Strings(out)
	return out
}
