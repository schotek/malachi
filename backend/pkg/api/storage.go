// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package api

// Web storage accounts (docs/api.md §4.24; the design is
// docs/plans/web-storage.md). A storage account (AccountStorage) is a
// connection to one folder of a web storage — Nextcloud or another WebDAV
// server — that the daemon reads and writes only inside that folder. It
// has no mail, like a caldav account: folder.list answers no folders,
// message methods invalidArgument, and clients never show it in Mail. Its
// only capability is CapabilityStorage. Nothing of the API reads or writes
// files yet; the daemon's own features (a later configuration backup) do,
// through internal/webstore.
//
// Every string of these types that comes from the server (folder names,
// product name, version) is untrusted display text: cleaned and capped by
// the daemon and shown as plain text.

// ---------------------------------------------------------------------------
// Limits. Exceeding an input limit is invalidArgument.
// ---------------------------------------------------------------------------

const (
	MaxStoragePathBytes    = 1024 // StorageConfig.Folder, StorageBrowseParams.Path
	MaxStorageSegmentBytes = 255  // one segment of a path
	MaxStorageFolders      = 1000 // StorageBrowseResult.Folders
	MaxStorageNameBytes    = 255  // StorageFolder.Name
)

// StorageProvider is the kind of web storage of a storage account.
type StorageProvider string

const (
	// StorageNextcloud: a Nextcloud (or ownCloud) server. ServerURL is the
	// instance ("https://cloud.example.com" or with its path), the files
	// are under <ServerURL>/remote.php/dav/files/<UserID>/.
	StorageNextcloud StorageProvider = "nextcloud"
	// StorageWebDAV: any WebDAV server. ServerURL is the collection the
	// account's paths are relative to.
	StorageWebDAV StorageProvider = "webdav"
)

// StorageConfig is present only when Kind == AccountStorage. The password
// (for Nextcloud an app password) is Credentials.Password in the keyring
// and goes only to the origin of ServerURL.
type StorageConfig struct {
	Provider StorageProvider `json:"provider"`
	// ServerURL, normalised by the daemon (storage.detect): https (http
	// only for a loopback host), no user info, query or fragment, no
	// trailing slash.
	ServerURL string `json:"serverUrl"`
	// Username is the login name the password belongs to (Nextcloud: the
	// login flow's loginName, which may be an e-mail address).
	Username string `json:"username"`
	// UserID is the Nextcloud user id of the files' path, set by the
	// daemon from the server (ocs cloud/user); clients leave it as they
	// got it. Empty for webdav.
	UserID string `json:"userId,omitempty"`
	// Folder is the one folder the daemon works in: a path relative to the
	// server's file root ("Backups/Malachi Mail"), segments separated by
	// "/", no leading or trailing slash, no "." or ".." segment; "" is the
	// file root itself.
	Folder string `json:"folder"`
	// AppPassword: the password is an app password this daemon obtained
	// through storage.loginStart; the daemon revokes it on the server
	// when the account is removed. Set by the daemon; clients leave it as
	// they got it.
	AppPassword bool `json:"appPassword,omitempty"`
	// CertificateSHA256 pins the server's leaf certificate (lower-case hex
	// SHA-256 of its DER), as ServerConfig.CertificateSHA256; only with
	// an https ServerURL.
	CertificateSHA256 string `json:"certificateSha256,omitempty"`
}

// StorageDetectParams asks about a server before an account exists.
// ServerURL is what the user typed or pasted. Nothing is stored and
// nothing is authenticated. An https server whose certificate is not
// trusted answers tlsError with TLSErrorData; with CertificateSHA256 that
// certificate is accepted.
type StorageDetectParams struct {
	ServerURL         string `json:"serverUrl"`
	CertificateSHA256 string `json:"certificateSha256,omitempty"`
}

// StorageDetectResult describes the server.
type StorageDetectResult struct {
	// Provider: nextcloud when the server says it is Nextcloud or
	// ownCloud (status.php), else webdav when ServerURL answers as a WebDAV
	// collection. A server that is neither answers invalidArgument.
	Provider  StorageProvider `json:"provider"`
	ServerURL string          `json:"serverUrl"` // normalised, as StorageConfig.ServerURL
	// LoginFlow: storage.loginStart can sign in in the browser (Nextcloud).
	LoginFlow   bool   `json:"loginFlow"`
	ProductName string `json:"productName,omitempty"` // untrusted display text
	Version     string `json:"version,omitempty"`     // untrusted display text
}

// StorageLoginStartParams starts a sign-in in the browser (Nextcloud Login
// Flow v2) to a server storage.detect reported with LoginFlow.
type StorageLoginStartParams struct {
	ServerURL         string `json:"serverUrl"`
	CertificateSHA256 string `json:"certificateSha256,omitempty"`
}

// StorageLoginStartResult: the client opens LoginURL in the browser and
// calls storage.loginWait. LoginURL is on the origin of ServerURL.
type StorageLoginStartResult struct {
	SessionID string `json:"sessionId"`
	LoginURL  string `json:"loginUrl"`
}

// StorageLoginWaitParams waits for a login session.
type StorageLoginWaitParams struct {
	SessionID string `json:"sessionId"`
}

// StorageLoginWaitResult: the session is complete. Its app password stays
// in the daemon: Credentials.StorageSession = SessionID makes account.add,
// account.update, storage.browse, storage.createFolder and storage.test
// use it (account.add and account.update consume it). Username is the
// login name to put into StorageConfig.Username. The wait answers
// authFailed when the server refused, serverTimeout when the session
// expired (20 minutes), and invalidArgument for an unknown or cancelled
// session; it returns at the latest after 60 seconds with Done false, and
// the client waits again.
type StorageLoginWaitResult struct {
	Done     bool   `json:"done"`
	Username string `json:"username,omitempty"`
}

// StorageLoginCancelParams ends a login session; an unknown session is no
// error.
type StorageLoginCancelParams struct {
	SessionID string `json:"sessionId"`
}

type StorageLoginCancelResult struct{}

// StorageTarget names the server of storage.browse, storage.createFolder
// and storage.test, in one of three forms:
//   - AccountID alone: the stored account, its configuration and password;
//   - Config with Credentials (a password or a StorageSession): a
//     configuration that is not stored yet;
//   - AccountID with Config: the edited configuration of a stored account,
//     before account.update. Without Credentials the stored password is
//     used, only when Config has the stored account's provider, serverUrl,
//     username and certificateSha256; otherwise Credentials are required,
//     as account.update would require them.
type StorageTarget struct {
	AccountID   string         `json:"accountId,omitempty"`
	Config      *StorageConfig `json:"config,omitempty"`
	Credentials *Credentials   `json:"credentials,omitempty"`
}

// StorageBrowseParams lists the folders in Path, relative to the server's
// file root (not to StorageConfig.Folder: the folder is being chosen).
type StorageBrowseParams struct {
	StorageTarget
	Path string `json:"path"`
}

// StorageFolder is a folder storage.browse found.
type StorageFolder struct {
	Name string `json:"name"` // untrusted display text
	Path string `json:"path"` // relative to the file root, as StorageConfig.Folder
}

// StorageBrowseResult: the folders directly in Path, sorted by name;
// Truncated when there were more than MaxStorageFolders. A Path that does
// not exist answers remoteFolderNotFound.
type StorageBrowseResult struct {
	Path      string          `json:"path"`
	Folders   []StorageFolder `json:"folders"`
	Truncated bool            `json:"truncated,omitempty"`
}

// StorageCreateFolderParams creates the folder Path (relative to the file
// root) and every missing parent. An existing folder is no error.
type StorageCreateFolderParams struct {
	StorageTarget
	Path string `json:"path"`
}

type StorageCreateFolderResult struct {
	Path string `json:"path"`
}

// StorageTestParams tests the connection: the daemon writes a small file
// into StorageConfig.Folder, reads it back and deletes it. Failures:
// authFailed, remoteFolderNotFound, remoteAccessDenied (no right to write),
// remoteQuotaExceeded, tlsError, networkError, serverError.
type StorageTestParams struct {
	StorageTarget
}

type StorageTestResult struct{}
