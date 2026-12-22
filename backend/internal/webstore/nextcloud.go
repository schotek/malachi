// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package webstore

import (
	"bytes"
	"context"
	"encoding/json"
	"log/slog"
	"net/http"
	"net/url"
	"strings"
	"unicode"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/internal/caldav"
	"github.com/schotek/malachi/backend/pkg/api"
)

// DefaultUserAgent names the daemon to the server; Nextcloud shows it as
// the name of an app password the login flow creates.
const DefaultUserAgent = "Malachi Mail"

// Caps of what the server says.
const (
	maxJSONBytes        = 64 << 10
	maxDisplayBytes     = 128
	maxLoginNameBytes   = 256
	maxAppPasswordBytes = 512
	maxPollTokenBytes   = 1024
	maxLoginURLBytes    = 4096
)

// ServerOptions name a server for the helpers of this file.
type ServerOptions struct {
	ServerURL         string
	CertificateSHA256 string
	// Username and Password authenticate UserID and RevokeAppPassword.
	Username  string
	Password  string
	HTTP      *http.Client
	Log       *slog.Logger
	UserAgent string
}

// server is a client of the whole server (not confined to a folder) and
// its normalised URL.
func server(o ServerOptions) (*caldav.Client, *url.URL, error) {
	s, err := caldav.NormaliseServerURL(o.ServerURL)
	if err != nil {
		return nil, nil, err
	}
	u, _ := url.Parse(s)
	var pw func(context.Context) (string, error)
	if o.Password != "" {
		p := o.Password
		pw = func(context.Context) (string, error) { return p, nil }
	}
	ua := o.UserAgent
	if ua == "" {
		ua = DefaultUserAgent
	}
	c, err := caldav.NewClient(caldav.Options{
		ServerURL: s, Username: o.Username, Password: pw, CertificateSHA256: o.CertificateSHA256,
		HTTP: o.HTTP, Log: o.Log, UserAgent: ua,
	})
	if err != nil {
		return nil, nil, err
	}
	return c, u, nil
}

// endpoint is the server URL with path appended (and a query).
func endpoint(base *url.URL, path, query string) *url.URL {
	u := *base
	u.Path = strings.TrimRight(base.Path, "/") + path
	u.RawPath = ""
	u.RawQuery = query
	return &u
}

// cleanDisplay is untrusted display text: valid UTF-8, no control, format
// (bidi) or line-break characters, trimmed, at most max bytes on a rune
// boundary.
func cleanDisplay(s string, max int) string {
	s = strings.ToValidUTF8(s, "")
	s = strings.Map(func(r rune) rune {
		if unicode.IsControl(r) || unicode.Is(unicode.Cf, r) || r == ' ' || r == ' ' {
			return -1
		}
		return r
	}, s)
	s = strings.TrimSpace(s)
	for len(s) > max {
		_, n := utf8.DecodeLastRuneInString(s)
		s = s[:len(s)-n]
	}
	return s
}

// decodeJSON reads one JSON value strictly (one value, nothing after it).
func decodeJSON(data []byte, v any) error {
	d := json.NewDecoder(bytes.NewReader(data))
	if err := d.Decode(v); err != nil {
		return api.NewError(api.CodeServerError, "webstore: the server's answer is not the expected JSON")
	}
	if d.More() {
		return api.NewError(api.CodeServerError, "webstore: the server's answer has more than one JSON value")
	}
	return nil
}

// Detect is storage.detect: a Nextcloud (or ownCloud) server by its
// status.php, else a WebDAV collection at the server URL (OPTIONS with a
// DAV header, or a PROPFIND answered 207 or 401). Anonymous. TLS and
// network failures are returned as they are (tlsError with TLSErrorData);
// a server that is neither is invalidArgument.
func Detect(ctx context.Context, o ServerOptions) (api.StorageDetectResult, error) {
	o.Password = ""
	c, base, err := server(o)
	if err != nil {
		return api.StorageDetectResult{}, err
	}
	res := api.StorageDetectResult{ServerURL: base.String()}
	a, err := c.Raw(ctx, caldav.RawRequest{
		Method: http.MethodGet, URL: endpoint(base, "/status.php", ""), Accept: "application/json",
		Limit: maxJSONBytes, Anonymous: true,
	})
	switch {
	case err == nil:
		var st struct {
			Installed     bool   `json:"installed"`
			ProductName   string `json:"productname"`
			VersionString string `json:"versionstring"`
		}
		if decodeJSON(a.Body, &st) == nil && st.Installed && st.VersionString != "" {
			res.Provider = api.StorageNextcloud
			res.LoginFlow = true
			res.ProductName = cleanDisplay(st.ProductName, maxDisplayBytes)
			res.Version = cleanDisplay(st.VersionString, maxDisplayBytes)
			return res, nil
		}
	case fatal(err):
		return api.StorageDetectResult{}, ToAPIError(err)
	}
	caps, err := c.Options(ctx, "")
	switch {
	case err == nil && hasDAVClass(caps.DAV):
		res.Provider = api.StorageWebDAV
		return res, nil
	case err != nil && fatal(err):
		return api.StorageDetectResult{}, ToAPIError(err)
	}
	_, err = c.Raw(ctx, caldav.RawRequest{
		Method: "PROPFIND", URL: endpoint(base, "/", ""), Headers: map[string]string{"Depth": "0"},
		Body:        []byte(`<?xml version="1.0" encoding="utf-8"?><d:propfind xmlns:d="DAV:"><d:prop><d:resourcetype/></d:prop></d:propfind>`),
		ContentType: `application/xml; charset="utf-8"`, Anonymous: true, Limit: caldav.MaxMultistatusBytes,
	})
	switch {
	case err == nil, caldav.Status(err) == http.StatusUnauthorized, caldav.Status(err) == http.StatusMultiStatus:
		res.Provider = api.StorageWebDAV
		return res, nil
	case fatal(err):
		return api.StorageDetectResult{}, ToAPIError(err)
	}
	return api.StorageDetectResult{}, api.NewError(api.CodeInvalidArgument, "webstore: the server is neither Nextcloud nor WebDAV")
}

// hasDAVClass reports WebDAV class 1 in a DAV header.
func hasDAVClass(classes []string) bool {
	for _, c := range classes {
		if c == "1" {
			return true
		}
	}
	return false
}

// ocsHeaders are the headers of an OCS request.
var ocsHeaders = map[string]string{"OCS-APIRequest": "true"}

// UserID is the Nextcloud user id of o's credentials (OCS cloud/user):
// the segment of the files' path, which may differ from the login name.
func UserID(ctx context.Context, o ServerOptions) (string, error) {
	if o.Password == "" {
		return "", api.NewError(api.CodeAuthRequired, "webstore: no password")
	}
	c, base, err := server(o)
	if err != nil {
		return "", err
	}
	a, err := c.Raw(ctx, caldav.RawRequest{
		Method: http.MethodGet, URL: endpoint(base, "/ocs/v1.php/cloud/user", "format=json"),
		Accept: "application/json", Headers: ocsHeaders, Limit: maxJSONBytes,
	})
	if err != nil {
		return "", ToAPIError(err)
	}
	var ans struct {
		OCS struct {
			Meta struct {
				StatusCode int `json:"statuscode"`
			} `json:"meta"`
			// Data is an object when the call succeeded, [] otherwise.
			Data json.RawMessage `json:"data"`
		} `json:"ocs"`
	}
	if err := decodeJSON(a.Body, &ans); err != nil {
		return "", err
	}
	switch ans.OCS.Meta.StatusCode {
	case 100, 200:
	case 997:
		return "", api.NewError(api.CodeAuthFailed, "webstore: the server refused the credentials")
	default:
		return "", api.NewError(api.CodeServerError, "webstore: cloud/user answered status %d", ans.OCS.Meta.StatusCode)
	}
	var data struct {
		ID string `json:"id"`
	}
	if err := decodeJSON(ans.OCS.Data, &data); err != nil {
		return "", err
	}
	if !ValidSegment(data.ID) {
		return "", api.NewError(api.CodeServerError, "webstore: the server named no usable user id")
	}
	return data.ID, nil
}

// LoginFlow is a started Nextcloud Login Flow v2. Token and LoginURL are
// secrets of the session: never logged.
type LoginFlow struct {
	LoginURL string   // for the browser, on the server's origin
	PollURL  *url.URL // on the server's origin
	Token    string
}

// LoginResult is a granted login flow.
type LoginResult struct {
	LoginName   string
	AppPassword string
}

// sameOriginURL parses raw (absolute, http(s), no user info) and reports
// whether it is on base's origin.
func sameOriginURL(raw string, base *url.URL) (*url.URL, bool) {
	if raw == "" || len(raw) > maxLoginURLBytes || !utf8.ValidString(raw) {
		return nil, false
	}
	for _, r := range raw {
		if r < 0x21 || r == 0x7f {
			return nil, false
		}
	}
	u, err := url.Parse(raw)
	if err != nil || u.User != nil || u.Opaque != "" || (u.Scheme != "https" && u.Scheme != "http") || u.Host == "" {
		return nil, false
	}
	return u, sameOrigin(u, base)
}

func sameOrigin(a, b *url.URL) bool {
	return strings.EqualFold(a.Scheme, b.Scheme) && strings.EqualFold(a.Hostname(), b.Hostname()) && port(a) == port(b)
}

func port(u *url.URL) string {
	if p := u.Port(); p != "" {
		return p
	}
	if strings.EqualFold(u.Scheme, "http") {
		return "80"
	}
	return "443"
}

// StartLogin starts Login Flow v2 (anonymous POST index.php/login/v2).
// The login URL and the poll endpoint must be on the server's origin.
func StartLogin(ctx context.Context, o ServerOptions) (LoginFlow, error) {
	o.Password = ""
	c, base, err := server(o)
	if err != nil {
		return LoginFlow{}, err
	}
	a, err := c.Raw(ctx, caldav.RawRequest{
		Method: http.MethodPost, URL: endpoint(base, "/index.php/login/v2", ""), Accept: "application/json",
		Limit: maxJSONBytes, Anonymous: true,
	})
	if err != nil {
		return LoginFlow{}, ToAPIError(err)
	}
	var ans struct {
		Poll struct {
			Token    string `json:"token"`
			Endpoint string `json:"endpoint"`
		} `json:"poll"`
		Login string `json:"login"`
	}
	if err := decodeJSON(a.Body, &ans); err != nil {
		return LoginFlow{}, err
	}
	login, ok := sameOriginURL(ans.Login, base)
	if !ok {
		return LoginFlow{}, api.NewError(api.CodeServerError, "webstore: the login URL is not on the server")
	}
	poll, ok := sameOriginURL(ans.Poll.Endpoint, base)
	if !ok || poll.Fragment != "" {
		return LoginFlow{}, api.NewError(api.CodeServerError, "webstore: the poll endpoint is not on the server")
	}
	tok := ans.Poll.Token
	if !printableASCII(tok, maxPollTokenBytes) {
		return LoginFlow{}, api.NewError(api.CodeServerError, "webstore: the server named no usable poll token")
	}
	return LoginFlow{LoginURL: login.String(), PollURL: poll, Token: tok}, nil
}

// printableASCII: 1..max bytes of printable ASCII without spaces.
func printableASCII(s string, max int) bool {
	if s == "" || len(s) > max {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < 0x21 || s[i] > 0x7e {
			return false
		}
	}
	return true
}

// PollLogin asks once whether the login was granted: done false while the
// server answers 404. The granted answer must name the server's origin.
func PollLogin(ctx context.Context, o ServerOptions, f LoginFlow) (LoginResult, bool, error) {
	o.Password = ""
	c, base, err := server(o)
	if err != nil {
		return LoginResult{}, false, err
	}
	if f.PollURL == nil || !sameOrigin(f.PollURL, base) {
		return LoginResult{}, false, api.NewError(api.CodeServerError, "webstore: the poll endpoint is not on the server")
	}
	a, err := c.Raw(ctx, caldav.RawRequest{
		Method: http.MethodPost, URL: f.PollURL, Body: []byte(url.Values{"token": {f.Token}}.Encode()),
		ContentType: "application/x-www-form-urlencoded", Accept: "application/json",
		Limit: maxJSONBytes, Anonymous: true, NoRedirect: true,
	})
	switch {
	case caldav.Status(err) == http.StatusNotFound:
		return LoginResult{}, false, nil
	case err != nil:
		return LoginResult{}, false, ToAPIError(err)
	case a.Status != http.StatusOK:
		return LoginResult{}, false, api.NewError(api.CodeServerError, "webstore: the poll answered %d", a.Status)
	}
	var ans struct {
		Server      string `json:"server"`
		LoginName   string `json:"loginName"`
		AppPassword string `json:"appPassword"`
	}
	if err := decodeJSON(a.Body, &ans); err != nil {
		return LoginResult{}, false, err
	}
	srv, ok := sameOriginURL(ans.Server, base)
	if !ok || srv == nil {
		return LoginResult{}, false, api.NewError(api.CodeServerError, "webstore: the login names another server")
	}
	name := strings.TrimSpace(ans.LoginName)
	if name == "" || len(name) > maxLoginNameBytes || !utf8.ValidString(name) || strings.ContainsFunc(name, unicode.IsControl) {
		return LoginResult{}, false, api.NewError(api.CodeServerError, "webstore: the login names no usable user")
	}
	if !printableASCII(ans.AppPassword, maxAppPasswordBytes) {
		return LoginResult{}, false, api.NewError(api.CodeServerError, "webstore: the login gave no usable app password")
	}
	return LoginResult{LoginName: name, AppPassword: ans.AppPassword}, true, nil
}

// RevokeAppPassword deletes the app password o authenticates with
// (DELETE ocs/v2.php/core/apppassword). The server answers 403 for a
// real password, which stays valid: harmless.
func RevokeAppPassword(ctx context.Context, o ServerOptions) error {
	if o.Password == "" {
		return api.NewError(api.CodeAuthRequired, "webstore: no password")
	}
	c, base, err := server(o)
	if err != nil {
		return err
	}
	_, err = c.Raw(ctx, caldav.RawRequest{
		Method: http.MethodDelete, URL: endpoint(base, "/ocs/v2.php/core/apppassword", ""),
		Accept: "application/json", Headers: ocsHeaders, Limit: maxJSONBytes,
	})
	return ToAPIError(err)
}

// fatal reports a failure that is no answer of the server: TLS, network,
// a timeout, cancellation. Detect stops on it instead of trying the next
// way of asking.
func fatal(err error) bool {
	switch code(ToAPIError(err)) {
	case api.CodeTLSError, api.CodeNetworkError, api.CodeServerTimeout, api.CodeCancelled:
		return true
	}
	return false
}
