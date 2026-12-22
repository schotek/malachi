// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"bytes"
	"context"
	"crypto/rand"
	"encoding/hex"
	"errors"
	"sort"
	"strings"
	"sync"
	"time"
	"unicode"

	"github.com/schotek/malachi/backend/internal/caldav"
	"github.com/schotek/malachi/backend/internal/webstore"
	"github.com/schotek/malachi/backend/pkg/api"
)

// The storage.* methods (docs/api.md §4.24) and the login sessions of
// Nextcloud Login Flow v2. A session lives in memory only: the daemon
// polls the server every storageLoginPoll until the user granted the
// login in the browser, the 20 minutes of the token ran out or the
// client cancelled. The app password of a granted session stays in the
// daemon; Credentials.StorageSession names it.

// Defaults of the login sessions.
const (
	storageLoginTTL       = 20 * time.Minute
	storageLoginPoll      = 2 * time.Second
	storageLoginWaitMax   = 60 * time.Second
	storageMaxLogins      = 4
	storageTestFilePrefix = ".malachi-test-"
)

// storageLogin is one login session.
type storageLogin struct {
	id        string
	serverURL string
	pin       string
	flow      webstore.LoginFlow
	started   time.Time
	cancel    context.CancelFunc
	done      chan struct{} // closed when the session ended (granted or failed)

	// Set before done is closed.
	result webstore.LoginResult
	err    error
}

// storageState is the in-memory state of the storage kind.
type storageState struct {
	mu     sync.Mutex
	logins map[string]*storageLogin
	status map[api.AccountID]api.SyncStatus

	// Timing (tests shorten it).
	ttl, poll, waitMax time.Duration
}

func newStorageState() *storageState {
	return &storageState{logins: map[string]*storageLogin{}, status: map[api.AccountID]api.SyncStatus{},
		ttl: storageLoginTTL, poll: storageLoginPoll, waitMax: storageLoginWaitMax}
}

// sweep drops sessions past their lifetime (with the lock held).
func (st *storageState) sweep(now time.Time) {
	for id, l := range st.logins {
		if now.Sub(l.started) > st.ttl+time.Minute {
			l.cancel()
			delete(st.logins, id)
		}
	}
}

// get is a session by id (nil when unknown, cancelled or expired).
func (st *storageState) get(id string) *storageLogin {
	st.mu.Lock()
	defer st.mu.Unlock()
	st.sweep(time.Now())
	return st.logins[id]
}

// result is the granted login of a session for serverURL, not consumed.
func (st *storageState) result(id, serverURL string) (webstore.LoginResult, error) {
	l := st.get(id)
	if l == nil {
		return webstore.LoginResult{}, api.NewError(api.CodeInvalidArgument, "unknown or expired storageSession")
	}
	select {
	case <-l.done:
	default:
		return webstore.LoginResult{}, api.NewError(api.CodeInvalidArgument, "the storageSession is not complete yet")
	}
	if l.err != nil {
		return webstore.LoginResult{}, api.NewError(api.CodeInvalidArgument, "the storageSession failed")
	}
	if l.serverURL != serverURL {
		return webstore.LoginResult{}, api.NewError(api.CodeInvalidArgument, "the storageSession belongs to another server")
	}
	return l.result, nil
}

// consume forgets a session (account.add and account.update used it).
func (st *storageState) consume(id string) {
	if id == "" {
		return
	}
	st.mu.Lock()
	defer st.mu.Unlock()
	if l := st.logins[id]; l != nil {
		l.cancel()
		delete(st.logins, id)
	}
}

// setStatus records what a test said about a stored account; changed
// reports a new value.
func (st *storageState) setStatus(id api.AccountID, s api.SyncStatus) (changed bool) {
	st.mu.Lock()
	defer st.mu.Unlock()
	if st.status[id] == s {
		return false
	}
	if s == "" {
		delete(st.status, id)
	} else {
		st.status[id] = s
	}
	return true
}

func (st *storageState) statusOf(id api.AccountID) api.SyncStatus {
	st.mu.Lock()
	defer st.mu.Unlock()
	return st.status[id]
}

type storageService struct{ b *Backend }

// Storage is the web storage service (docs/api.md §4.24).
func (b *Backend) Storage() api.StorageService { return &storageService{b} }

func storageErrCode(err error) string {
	var ae *api.Error
	if errors.As(err, &ae) {
		return ae.Code.String()
	}
	return ""
}

func (s *storageService) Detect(ctx context.Context, p api.StorageDetectParams) (*api.StorageDetectResult, error) {
	ctx, cancel := context.WithTimeout(ctx, 20*time.Second)
	defer cancel()
	res, err := webstore.Detect(ctx, s.b.storageServer(p.ServerURL, p.CertificateSHA256, "", ""))
	if err != nil {
		s.b.log.Info("storage detection", "ok", false, "code", storageErrCode(err))
		return nil, err
	}
	s.b.log.Info("storage detection", "ok", true, "provider", res.Provider)
	return &res, nil
}

func (s *storageService) LoginStart(ctx context.Context, p api.StorageLoginStartParams) (*api.StorageLoginStartResult, error) {
	serverURL, err := caldav.NormaliseServerURL(p.ServerURL)
	if err != nil {
		return nil, api.NewError(api.CodeInvalidArgument, "storage: %s", strings.TrimPrefix(err.Error(), "caldav: "))
	}
	pin := ""
	if p.CertificateSHA256 != "" {
		v, ok := api.NormalizeCertificateSHA256(p.CertificateSHA256)
		if !ok {
			return nil, api.NewError(api.CodeInvalidArgument, "storage: certificateSha256 is not a SHA-256 fingerprint")
		}
		pin = v
	}
	o := s.b.storageServer(serverURL, pin, "", "")
	sctx, cancel := context.WithTimeout(ctx, 20*time.Second)
	flow, err := webstore.StartLogin(sctx, o)
	cancel()
	if err != nil {
		s.b.log.Info("storage login start", "ok", false, "code", storageErrCode(err))
		return nil, err
	}
	var raw [16]byte
	_, _ = rand.Read(raw[:])
	pctx, pcancel := context.WithCancel(context.Background())
	l := &storageLogin{id: hex.EncodeToString(raw[:]), serverURL: serverURL, pin: pin, flow: flow, started: time.Now(),
		cancel: pcancel, done: make(chan struct{})}
	st := s.b.storage
	st.mu.Lock()
	st.sweep(time.Now())
	// The oldest session that is still waiting gives way to a new one.
	if len(st.logins) >= storageMaxLogins {
		ids := make([]string, 0, len(st.logins))
		for id := range st.logins {
			ids = append(ids, id)
		}
		sort.Slice(ids, func(i, j int) bool { return st.logins[ids[i]].started.Before(st.logins[ids[j]].started) })
		for _, id := range ids[:len(ids)-storageMaxLogins+1] {
			st.logins[id].cancel()
			delete(st.logins, id)
		}
	}
	st.logins[l.id] = l
	ttl, poll := st.ttl, st.poll
	st.mu.Unlock()
	go s.b.pollStorageLogin(pctx, l, o, ttl, poll)
	s.b.log.Info("storage login started")
	return &api.StorageLoginStartResult{SessionID: l.id, LoginURL: flow.LoginURL}, nil
}

// pollStorageLogin asks the server until the login is granted, fails,
// expires or the session is cancelled. A network failure is retried.
func (b *Backend) pollStorageLogin(ctx context.Context, l *storageLogin, o webstore.ServerOptions, ttl, poll time.Duration) {
	finish := func(res webstore.LoginResult, err error) {
		l.result, l.err = res, err
		close(l.done)
	}
	deadline := time.NewTimer(ttl)
	defer deadline.Stop()
	tick := time.NewTicker(poll)
	defer tick.Stop()
	for {
		select {
		case <-ctx.Done():
			finish(webstore.LoginResult{}, api.NewError(api.CodeInvalidArgument, "the login session was cancelled"))
			return
		case <-deadline.C:
			b.log.Info("storage login", "ok", false, "code", "expired")
			finish(webstore.LoginResult{}, api.NewError(api.CodeServerTimeout, "the login session expired"))
			return
		case <-tick.C:
		}
		pctx, cancel := context.WithTimeout(ctx, 20*time.Second)
		res, done, err := webstore.PollLogin(pctx, o, l.flow)
		cancel()
		switch {
		case err != nil && ctx.Err() != nil:
			continue // the next select ends the session
		case err != nil:
			c := storageErrCode(err)
			if c == api.CodeNetworkError.String() || c == api.CodeServerTimeout.String() {
				continue
			}
			b.log.Info("storage login", "ok", false, "code", c)
			finish(webstore.LoginResult{}, err)
			return
		case done:
			b.log.Info("storage login", "ok", true)
			finish(res, nil)
			return
		}
	}
}

func (s *storageService) LoginWait(ctx context.Context, p api.StorageLoginWaitParams) (*api.StorageLoginWaitResult, error) {
	l := s.b.storage.get(p.SessionID)
	if l == nil {
		return nil, api.NewError(api.CodeInvalidArgument, "unknown or cancelled storage login session")
	}
	s.b.storage.mu.Lock()
	wait := s.b.storage.waitMax
	s.b.storage.mu.Unlock()
	t := time.NewTimer(wait)
	defer t.Stop()
	select {
	case <-l.done:
	case <-t.C:
		return &api.StorageLoginWaitResult{Done: false}, nil
	case <-ctx.Done():
		return nil, api.NewError(api.CodeCancelled, "cancelled")
	}
	if l.err != nil {
		return nil, l.err
	}
	return &api.StorageLoginWaitResult{Done: true, Username: l.result.LoginName}, nil
}

func (s *storageService) LoginCancel(_ context.Context, p api.StorageLoginCancelParams) (*api.StorageLoginCancelResult, error) {
	s.b.storage.consume(p.SessionID)
	return &api.StorageLoginCancelResult{}, nil
}

// resolveStorage is a storage.* target as a configuration and its
// password (api.StorageTarget): a stored account alone; a configuration
// with a password or a completed login session (not consumed); or a
// stored account with an edited configuration, which uses the stored
// password only for the same login. A Nextcloud configuration without a
// user id gets it from the server.
func (b *Backend) resolveStorage(ctx context.Context, t api.StorageTarget) (api.StorageConfig, string, error) {
	var cr api.Credentials
	if t.Credentials != nil {
		cr = *t.Credentials
	}
	given := cr.Password != "" || cr.StorageSession != ""
	if cr.Password != "" && cr.StorageSession != "" {
		return api.StorageConfig{}, "", api.NewError(api.CodeInvalidArgument, "credentials: give a password or a storageSession, not both")
	}
	var stored *api.StorageConfig
	if t.AccountID != "" {
		a, err := b.requireAccount(ctx, t.AccountID)
		if err != nil {
			return api.StorageConfig{}, "", err
		}
		if !isStorageAccount(a) || a.Config.Storage == nil {
			return api.StorageConfig{}, "", api.NewError(api.CodeInvalidArgument, "account %q is not a storage account", t.AccountID)
		}
		stored = a.Config.Storage
		if t.Config == nil {
			if given {
				return api.StorageConfig{}, "", api.NewError(api.CodeInvalidArgument, "credentials apply to a config, not to an accountId alone")
			}
			pw, err := b.PasswordFor(ctx, a.ID)
			if err != nil {
				return api.StorageConfig{}, "", err
			}
			return *stored, pw, nil
		}
	}
	if t.Config == nil {
		return api.StorageConfig{}, "", api.NewError(api.CodeInvalidArgument, "give accountId, config, or both")
	}
	cfg := *t.Config
	if cr.StorageSession != "" {
		u, err := caldav.NormaliseServerURL(cfg.ServerURL)
		if err != nil {
			return api.StorageConfig{}, "", api.NewError(api.CodeInvalidArgument, "storage: %s", strings.TrimPrefix(err.Error(), "caldav: "))
		}
		res, err := b.storage.result(cr.StorageSession, u)
		if err != nil {
			return api.StorageConfig{}, "", err
		}
		cfg.Username = res.LoginName
		cr.Password = res.AppPassword
	}
	if err := validateStorageConfig(&cfg); err != nil {
		return api.StorageConfig{}, "", err
	}
	password := cr.Password
	if !given {
		if stored == nil {
			return api.StorageConfig{}, "", api.NewError(api.CodeInvalidArgument, "credentials.password or credentials.storageSession is required")
		}
		if !sameStorageServerLogin(*stored, cfg) {
			return api.StorageConfig{}, "", api.NewError(api.CodeInvalidArgument, "the stored password belongs to another server or user: credentials are required")
		}
		pw, err := b.PasswordFor(ctx, t.AccountID)
		if err != nil {
			return api.StorageConfig{}, "", err
		}
		password = pw
		if cfg.UserID == "" {
			cfg.UserID = stored.UserID
		}
	}
	if cfg.Provider == api.StorageNextcloud && cfg.UserID == "" {
		if err := b.completeStorage(ctx, &cfg, password); err != nil {
			return api.StorageConfig{}, "", err
		}
	}
	return cfg, password, nil
}

// cleanFolderName is a folder name as display text: no format (bidi)
// characters, line or paragraph separators; never empty.
func cleanFolderName(s string) string {
	out := strings.Map(func(r rune) rune {
		if unicode.Is(unicode.Cf, r) || r == ' ' || r == ' ' {
			return -1
		}
		return r
	}, s)
	if strings.TrimSpace(out) == "" {
		return s
	}
	return out
}

func (s *storageService) Browse(ctx context.Context, p api.StorageBrowseParams) (*api.StorageBrowseResult, error) {
	if err := webstore.ValidPath(p.Path, true); err != nil {
		return nil, err
	}
	ctx, cancel := context.WithTimeout(ctx, storageCallTimeout)
	defer cancel()
	cfg, pw, err := s.b.resolveStorage(ctx, p.StorageTarget)
	if err != nil {
		return nil, err
	}
	cfg.Folder = "" // the folder is being chosen: paths from the file root
	st, err := s.b.openStorage(cfg, pw)
	if err != nil {
		return nil, err
	}
	entries, truncated, err := st.List(ctx, p.Path, webstore.MaxListEntries)
	if err != nil {
		s.b.log.Info("storage browse", "ok", false, "code", storageErrCode(err))
		return nil, err
	}
	out := &api.StorageBrowseResult{Path: p.Path, Folders: []api.StorageFolder{}, Truncated: truncated}
	for _, e := range entries {
		if !e.Dir {
			continue
		}
		if len(out.Folders) >= api.MaxStorageFolders {
			out.Truncated = true
			break
		}
		out.Folders = append(out.Folders, api.StorageFolder{Name: cleanFolderName(e.Name), Path: e.Path})
	}
	return out, nil
}

func (s *storageService) CreateFolder(ctx context.Context, p api.StorageCreateFolderParams) (*api.StorageCreateFolderResult, error) {
	if err := webstore.ValidPath(p.Path, false); err != nil {
		return nil, err
	}
	ctx, cancel := context.WithTimeout(ctx, storageCallTimeout)
	defer cancel()
	cfg, pw, err := s.b.resolveStorage(ctx, p.StorageTarget)
	if err != nil {
		return nil, err
	}
	cfg.Folder = ""
	st, err := s.b.openStorage(cfg, pw)
	if err != nil {
		return nil, err
	}
	if err := st.MakeDirAll(ctx, p.Path); err != nil {
		s.b.log.Info("storage create folder", "ok", false, "code", storageErrCode(err))
		return nil, err
	}
	s.b.log.Info("storage create folder", "ok", true)
	return &api.StorageCreateFolderResult{Path: p.Path}, nil
}

func (s *storageService) Test(ctx context.Context, p api.StorageTestParams) (*api.StorageTestResult, error) {
	// Only a test of the stored configuration says something about the
	// stored account's state.
	record := api.AccountID("")
	if p.Config == nil {
		record = api.AccountID(p.AccountID)
	}
	err := s.b.storageTest(ctx, p.StorageTarget, record)
	s.b.log.Info("storage test", "ok", err == nil, "code", storageErrCode(err))
	if err != nil {
		return nil, err
	}
	return &api.StorageTestResult{}, nil
}

// storageTest writes a small file of random bytes into the folder of
// the target, reads it back, compares and deletes it. With accountID (a
// test of a stored account's own login) the outcome becomes its state: a refused password
// authRequired, a pass idle.
func (b *Backend) storageTest(ctx context.Context, t api.StorageTarget, accountID api.AccountID) error {
	ctx, cancel := context.WithTimeout(ctx, storageCallTimeout)
	defer cancel()
	err := func() error {
		cfg, pw, err := b.resolveStorage(ctx, t)
		if err != nil {
			return err
		}
		st, err := b.openStorage(cfg, pw)
		if err != nil {
			return err
		}
		var raw [8]byte
		_, _ = rand.Read(raw[:])
		name := storageTestFilePrefix + hex.EncodeToString(raw[:])
		content := make([]byte, 32)
		_, _ = rand.Read(content)
		if err := st.Put(ctx, name, bytes.NewReader(content), int64(len(content))); err != nil {
			return err
		}
		var got bytes.Buffer
		_, gerr := st.Get(ctx, name, &got, 1024)
		derr := st.Delete(ctx, name)
		switch {
		case gerr != nil:
			return gerr
		case !bytes.Equal(got.Bytes(), content):
			return api.NewError(api.CodeServerError, "storage: the file read back differs from the one written")
		case derr != nil:
			return derr
		}
		return nil
	}()
	if accountID != "" {
		status := api.SyncStatus("")
		switch {
		case err == nil:
		case storageErrCode(err) == api.CodeAuthFailed.String():
			status = api.SyncAuthRequired
		default:
			return err // says nothing about the password
		}
		if b.storage.setStatus(accountID, status) {
			b.accountsChanged()
		}
	}
	return err
}
