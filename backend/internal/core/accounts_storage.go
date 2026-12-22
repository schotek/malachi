// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"context"
	"errors"
	"net/http"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/internal/caldav"
	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/internal/webstore"
	"github.com/schotek/malachi/backend/pkg/api"
)

// Web storage accounts (docs/api.md §4.24, docs/plans/web-storage.md):
// validation of the kind and its part of account.add, account.update,
// account.remove and account.test. A storage account is passive: no
// supervisor, no sync; its state is what the last test said. The
// password (for Nextcloud usually an app password of the login flow) is
// Credentials.Password in the keyring and goes only to the origin of
// StorageConfig.ServerURL; the daemon works only inside
// StorageConfig.Folder (internal/webstore).

// storageCallTimeout bounds one storage call of the daemon (a check, a
// listing, a test); storageRevokeTimeout the revocation of an app
// password when the account is removed.
const (
	storageCallTimeout   = 45 * time.Second
	storageRevokeTimeout = 10 * time.Second
)

// validateStorage checks an account of kind storage: the storage block
// and nothing of other kinds. The server URL is normalised in place.
// Every failure is invalidArgument.
func validateStorage(c *api.AccountConfig) error {
	if err := storageOnly(c); err != nil {
		return err
	}
	return validateStorageConfig(c.Storage)
}

// storageOnly: the storage block and no block of another kind.
func storageOnly(c *api.AccountConfig) error {
	if c.IMAP != nil || c.SMTP != nil || c.OAuth2 != nil || c.Graph != nil || c.Jira != nil || c.CalDAV != nil ||
		c.Eway != nil || c.AI != nil || c.Calendar != nil || c.Tasks != nil {
		return api.NewError(api.CodeInvalidArgument, "only storage settings apply to a storage account")
	}
	if c.Storage == nil {
		return api.NewError(api.CodeInvalidArgument, "storage settings are required")
	}
	return nil
}

// validateStorageConfig normalises and checks a storage configuration
// (account.add, account.update, a storage.* target).
func validateStorageConfig(s *api.StorageConfig) error {
	bad := func(format string, args ...any) error {
		return api.NewError(api.CodeInvalidArgument, format, args...)
	}
	switch s.Provider {
	case api.StorageNextcloud, api.StorageWebDAV:
	default:
		return bad("storage: provider must be nextcloud or webdav")
	}
	u, err := caldav.NormaliseServerURL(s.ServerURL)
	if err != nil {
		return bad("storage: %s", strings.TrimPrefix(err.Error(), "caldav: "))
	}
	s.ServerURL = u
	s.Username = strings.TrimSpace(s.Username)
	switch {
	case s.Username == "":
		return bad("storage: username is required")
	case len(s.Username) > maxUsernameBytes || !utf8.ValidString(s.Username) || hasControl(s.Username):
		return bad("storage: username must be valid UTF-8 without control characters (limit %d bytes)", maxUsernameBytes)
	}
	switch {
	case s.Provider == api.StorageWebDAV && s.UserID != "":
		return bad("storage: userId applies to nextcloud only")
	case s.UserID != "" && !webstore.ValidSegment(s.UserID):
		return bad("storage: userId is not usable")
	}
	if err := webstore.ValidPath(s.Folder, true); err != nil {
		return bad("storage: folder must be a relative path without empty, \".\" or \"..\" segments (limit %d bytes)", api.MaxStoragePathBytes)
	}
	if s.CertificateSHA256 != "" {
		pin, ok := api.NormalizeCertificateSHA256(s.CertificateSHA256)
		if !ok {
			return bad("storage: certificateSha256 is not a SHA-256 fingerprint")
		}
		if !strings.HasPrefix(s.ServerURL, "https://") {
			return bad("storage: a certificate pin needs an https server")
		}
		s.CertificateSHA256 = pin
	}
	return nil
}

// isStorageAccount: an account of kind storage.
func isStorageAccount(a store.Account) bool { return a.Config.Protocol() == api.AccountStorage }

// sameStorageLogin: the same provider, server, user name and
// certificate pin (the folder may differ: the password is the same
// user's).
func sameStorageLogin(a, b api.AccountConfig) bool {
	return a.Storage != nil && b.Storage != nil && sameStorageServerLogin(*a.Storage, *b.Storage)
}

func sameStorageServerLogin(a, b api.StorageConfig) bool {
	return a.Provider == b.Provider && a.ServerURL == b.ServerURL && a.Username == b.Username &&
		a.CertificateSHA256 == b.CertificateSHA256
}

// storageSecretMoves reports an update after which the stored password
// would go to another server or user, or leave the storage kind.
func storageSecretMoves(old, next api.AccountConfig) bool {
	switch {
	case next.Protocol() == api.AccountStorage:
		return old.Protocol() != api.AccountStorage || !sameStorageLogin(old, next)
	case old.Protocol() == api.AccountStorage:
		return true
	}
	return false
}

// storageTransport carries web storage requests through
// Backend.StorageHTTP when a test set one; read per request.
type storageTransport struct{ b *Backend }

func (t storageTransport) RoundTrip(r *http.Request) (*http.Response, error) {
	return t.b.StorageHTTP.Transport.RoundTrip(r)
}

// storageHTTP is the HTTP client of webstore: nil in production (the
// client's own transport with the TLS policy and the account's pin).
func (b *Backend) storageHTTP() *http.Client {
	if b.StorageHTTP == nil || b.StorageHTTP.Transport == nil {
		return nil
	}
	return &http.Client{Transport: storageTransport{b}}
}

// storageServer is the options of the server-wide helpers.
func (b *Backend) storageServer(serverURL, pin, username, password string) webstore.ServerOptions {
	return webstore.ServerOptions{ServerURL: serverURL, CertificateSHA256: pin, Username: username, Password: password,
		HTTP: b.storageHTTP(), Log: b.log.With("component", "webstore"), UserAgent: webstore.DefaultUserAgent}
}

// openStorage is the Store of cfg (its Folder as the root).
func (b *Backend) openStorage(cfg api.StorageConfig, password string) (webstore.Store, error) {
	return webstore.Open(webstore.Options{Config: cfg, Password: password, HTTP: b.storageHTTP(),
		Log: b.log.With("component", "webstore"), UserAgent: webstore.DefaultUserAgent})
}

// completeStorage fills what the daemon owns of a configuration with the
// password: the Nextcloud user id (cloud/user, which also checks the
// password); a webdav server checks it with the folder.
func (b *Backend) completeStorage(ctx context.Context, cfg *api.StorageConfig, password string) error {
	if cfg.Provider != api.StorageNextcloud {
		cfg.UserID = ""
		return nil
	}
	id, err := webstore.UserID(ctx, b.storageServer(cfg.ServerURL, cfg.CertificateSHA256, cfg.Username, password))
	if err != nil {
		return err
	}
	cfg.UserID = id
	return nil
}

// checkStorageFolder: the configured folder exists and is a folder
// (remoteFolderNotFound otherwise; authFailed for a refused password).
func (b *Backend) checkStorageFolder(ctx context.Context, cfg api.StorageConfig, password string) error {
	st, err := b.openStorage(cfg, password)
	if err != nil {
		return err
	}
	e, err := st.Stat(ctx, "")
	if err != nil {
		return err
	}
	if !e.Dir {
		return api.NewError(api.CodeRemoteFolderNotFound, "storage: the folder is a file")
	}
	return nil
}

// prepareStorage completes a storage configuration before account.add or
// account.update stores it: the password comes from a completed login
// session (cr.StorageSession: its login name becomes the user name and
// the account is marked AppPassword; cr.Password is set to the app
// password for the keyring), from cr.Password, or — for an update of the
// same login — from the keyring. Then the user id is asked for and the
// folder must exist. The session is consumed by the caller after the
// account is stored (consumeStorageSession).
func (b *Backend) prepareStorage(ctx context.Context, cfg *api.AccountConfig, cr *api.Credentials, existing *store.Account) error {
	if err := storageOnly(cfg); err != nil {
		return err
	}
	s := cfg.Storage
	password := ""
	if cr.StorageSession != "" {
		// The session's login name is the user name: filled before the
		// configuration is checked.
		if cr.Password != "" {
			return api.NewError(api.CodeInvalidArgument, "credentials: give a password or a storageSession, not both")
		}
		u, err := caldav.NormaliseServerURL(s.ServerURL)
		if err != nil {
			return api.NewError(api.CodeInvalidArgument, "storage: %s", strings.TrimPrefix(err.Error(), "caldav: "))
		}
		res, err := b.storage.result(cr.StorageSession, u)
		if err != nil {
			return err
		}
		s.Username = res.LoginName
	}
	if err := validateStorageConfig(s); err != nil {
		return err
	}
	switch {
	case cr.StorageSession != "":
		res, err := b.storage.result(cr.StorageSession, s.ServerURL)
		if err != nil {
			return err
		}
		s.AppPassword = true
		password = res.AppPassword
		cr.Password = res.AppPassword
	case cr.Password != "":
		s.AppPassword = false
		password = cr.Password
	case existing != nil && existing.Config.Protocol() == api.AccountStorage && sameStorageLogin(existing.Config, *cfg):
		pw, err := b.PasswordFor(ctx, existing.ID)
		if err != nil {
			return err
		}
		s.AppPassword = existing.Config.Storage.AppPassword
		password = pw
	default:
		return api.NewError(api.CodeInvalidArgument, "credentials.password or credentials.storageSession is required for a storage account")
	}
	ctx, cancel := context.WithTimeout(ctx, storageCallTimeout)
	defer cancel()
	if err := b.completeStorage(ctx, s, password); err != nil {
		return err
	}
	return b.checkStorageFolder(ctx, *s, password)
}

// revokeStorage revokes the app password of a removed Nextcloud account,
// best effort and in the background: removal never waits for it.
func (b *Backend) revokeStorage(cfg api.StorageConfig, password string) {
	if cfg.Provider != api.StorageNextcloud || !cfg.AppPassword || password == "" {
		return
	}
	o := b.storageServer(cfg.ServerURL, cfg.CertificateSHA256, cfg.Username, password)
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), storageRevokeTimeout)
		defer cancel()
		err := webstore.RevokeAppPassword(ctx, o)
		code := ""
		var ae *api.Error
		if errors.As(err, &ae) {
			code = ae.Code.String()
		}
		b.log.Info("storage app password revoked", "ok", err == nil, "code", code)
		if b.storageRevoked != nil {
			b.storageRevoked(err)
		}
	}()
}

// testStorage is account.test for a storage account: the folder test of
// storage.test with the password given, a login session, or with
// accountId the stored one (same login only).
func (s *accountService) testStorage(ctx context.Context, p api.AccountTestParams) (*api.AccountTestResult, error) {
	cfg := *p.Config.Storage
	t := api.StorageTarget{AccountID: string(p.AccountID), Config: &cfg}
	record := p.AccountID // the stored password: the outcome is the account's state
	if p.Credentials.Password != "" || p.Credentials.StorageSession != "" {
		t.Credentials = &p.Credentials
		record = ""
	}
	start := time.Now()
	err := s.b.storageTest(ctx, t, record)
	var ae *api.Error
	if err != nil && !errors.As(err, &ae) {
		return nil, err
	}
	res := endpointResult(nil, time.Since(start), err)
	code := ""
	if res.Error != nil {
		code = res.Error.Code.String()
	}
	s.b.log.Info("account test", "kind", "storage", "ok", res.OK, "code", code)
	return &api.AccountTestResult{Storage: res}, nil
}
