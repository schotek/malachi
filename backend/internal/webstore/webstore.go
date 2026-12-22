// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

// Package webstore reads and writes files of a web storage account
// (api.AccountStorage, docs/api.md §4.24, docs/plans/web-storage.md):
// Nextcloud and other WebDAV servers, over the hardened WebDAV client of
// internal/caldav. A Store works only inside one folder, its root: every
// path a caller gives is relative to it and checked (ValidPath), every
// segment is escaped here, every path a server names (a multistatus
// href, a redirect) must stay under the root or is dropped. That
// confinement is the security core of a storage account: a Nextcloud app
// password is not limited to a folder, the daemon is (docs/security.md).
//
// Besides the Store the package has the Nextcloud helpers the account
// needs before it exists: Detect (status.php, else a WebDAV answer),
// UserID (OCS cloud/user), Login Flow v2 (StartLogin, PollLogin) and
// RevokeAppPassword. Errors are *api.Error with the codes of the
// contract (ToAPIError); messages never carry a password, an app
// password, a poll token or a login URL.
package webstore

import (
	"context"
	"errors"
	"io"
	"net/http"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/internal/caldav"
	"github.com/schotek/malachi/backend/pkg/api"
)

// Limits of the package.
const (
	// MaxListEntries caps the entries List returns.
	MaxListEntries = 10_000
	// NextcloudFilesPath is the WebDAV tree of a Nextcloud user under the
	// server URL: <server>/remote.php/dav/files/<user id>/.
	NextcloudFilesPath = "/remote.php/dav/files/"
)

// Entry is a file or folder of a Store.
type Entry struct {
	// Name is the last segment (a valid segment, ValidSegment); "" for
	// the root. Untrusted display text.
	Name string
	// Path is relative to the Store's root, as the caller passes paths.
	Path     string
	Dir      bool
	Size     int64 // -1 when the server did not say (folders)
	Modified time.Time
	ETag     string
}

// Store is one folder of a web storage. Paths are relative to its root,
// segments separated by "/" (ValidPath); "" is the root itself (Stat,
// List and MakeDirAll take it, Put, Get and Delete do not).
type Store interface {
	// Stat describes path; a missing one is remoteFolderNotFound.
	Stat(ctx context.Context, path string) (Entry, error)
	// List returns what is directly in the folder path, sorted by name,
	// at most max (≤ MaxListEntries); truncated reports more.
	List(ctx context.Context, path string, max int) (entries []Entry, truncated bool, err error)
	// MakeDir creates the folder path; its parent must exist
	// (remoteFolderNotFound), an existing folder is no error.
	MakeDir(ctx context.Context, path string) error
	// MakeDirAll creates path and its missing parents under the root;
	// the root must exist.
	MakeDirAll(ctx context.Context, path string) error
	// Put stores size bytes of r as the file path (replacing one).
	Put(ctx context.Context, path string, r io.Reader, size int64) error
	// Get writes the file path into w, at most limit bytes (more is
	// serverError; w may then hold a part of it).
	Get(ctx context.Context, path string, w io.Writer, limit int64) (int64, error)
	// Delete removes the file or folder path.
	Delete(ctx context.Context, path string) error
}

// --- paths ------------------------------------------------------------------

// ValidSegment reports one segment of a path: not empty, not "." or "..",
// valid UTF-8 without "/", "\", NUL or control characters, at most
// api.MaxStorageSegmentBytes.
func ValidSegment(s string) bool {
	if s == "" || s == "." || s == ".." || len(s) > api.MaxStorageSegmentBytes || !utf8.ValidString(s) {
		return false
	}
	for _, r := range s {
		if r == '/' || r == '\\' || unicode.IsControl(r) {
			return false
		}
	}
	return true
}

// ValidPath checks a relative path: "" (the root, only when allowRoot),
// or valid segments joined by "/", no leading or trailing slash, at most
// api.MaxStoragePathBytes. Errors are invalidArgument.
func ValidPath(p string, allowRoot bool) error {
	if p == "" {
		if allowRoot {
			return nil
		}
		return api.NewError(api.CodeInvalidArgument, "webstore: a path is required")
	}
	if len(p) > api.MaxStoragePathBytes {
		return api.NewError(api.CodeInvalidArgument, "webstore: path longer than %d bytes", api.MaxStoragePathBytes)
	}
	for _, seg := range strings.Split(p, "/") {
		if !ValidSegment(seg) {
			return api.NewError(api.CodeInvalidArgument, "webstore: path has an unusable segment")
		}
	}
	return nil
}

// Join joins two relative paths ("" is the root).
func Join(a, b string) string {
	switch {
	case a == "":
		return b
	case b == "":
		return a
	}
	return a + "/" + b
}

// --- errors -----------------------------------------------------------------

// ToAPIError maps a failure to the contract: *api.Error passes through
// (tlsError keeps its TLSErrorData); an HTTP status becomes authFailed
// (401), remoteAccessDenied (403), remoteFolderNotFound (404, 409, 410),
// remoteQuotaExceeded (507), serverTimeout (408, 429, 504) or serverError
// (the rest); everything else as caldav.ToAPIError (networkError,
// cancelled, serverTimeout, serverError). Nil for nil.
func ToAPIError(err error) error {
	if err == nil {
		return nil
	}
	var ae *api.Error
	if errors.As(err, &ae) {
		return ae
	}
	var se *caldav.StatusError
	if errors.As(err, &se) {
		msg := "webstore: " + se.Method + ": HTTP " + http.StatusText(se.Status)
		switch se.Status {
		case http.StatusUnauthorized:
			return api.NewError(api.CodeAuthFailed, "%s", msg)
		case http.StatusForbidden:
			return api.NewError(api.CodeRemoteAccessDenied, "%s", msg)
		case http.StatusNotFound, http.StatusConflict, http.StatusGone:
			return api.NewError(api.CodeRemoteFolderNotFound, "%s", msg)
		case http.StatusInsufficientStorage:
			return api.NewError(api.CodeRemoteQuotaExceeded, "%s", msg)
		case http.StatusRequestTimeout, http.StatusTooManyRequests, http.StatusGatewayTimeout:
			return api.NewError(api.CodeServerTimeout, "%s", msg)
		}
		return api.NewError(api.CodeServerError, "%s (%d)", msg, se.Status)
	}
	return caldav.ToAPIError(err)
}

// IsNotFound reports remoteFolderNotFound (a missing file or folder).
func IsNotFound(err error) bool { return code(err) == api.CodeRemoteFolderNotFound }

func code(err error) api.ErrorCode {
	var ae *api.Error
	if errors.As(err, &ae) {
		return ae.Code
	}
	return 0
}

func notFound(what string) error {
	return api.NewError(api.CodeRemoteFolderNotFound, "webstore: %s not found", what)
}
