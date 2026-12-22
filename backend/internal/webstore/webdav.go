// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package webstore

import (
	"context"
	"encoding/xml"
	"io"
	"log/slog"
	"net/http"
	"net/url"
	"slices"
	"strings"

	"github.com/schotek/malachi/backend/internal/caldav"
	"github.com/schotek/malachi/backend/pkg/api"
)

// Options opens a Store.
type Options struct {
	// Config is the account's storage configuration; the Store's root is
	// Config.Folder under the provider's file root (nextcloud:
	// <ServerURL>/remote.php/dav/files/<UserID>, webdav: ServerURL).
	Config api.StorageConfig
	// Password authenticates Config.Username (Basic) and goes only to
	// the origin of Config.ServerURL.
	Password string
	// HTTP carries the requests (tests: webstoretest); nil = a transport
	// of the client's own with the TLS policy and Config's pin.
	HTTP      *http.Client
	Log       *slog.Logger
	UserAgent string
}

// FileRoot is the decoded path of the provider's file root under the
// server URL (u is the normalised server URL).
func fileRoot(u *url.URL, cfg api.StorageConfig) (string, error) {
	base := strings.TrimRight(u.Path, "/")
	switch cfg.Provider {
	case api.StorageNextcloud:
		if !ValidSegment(cfg.UserID) {
			return "", api.NewError(api.CodeInvalidArgument, "webstore: a nextcloud account needs its user id")
		}
		return base + NextcloudFilesPath + cfg.UserID, nil
	case api.StorageWebDAV:
		return base, nil
	}
	return "", api.NewError(api.CodeInvalidArgument, "webstore: provider must be nextcloud or webdav")
}

// davStore is the Store of both providers.
type davStore struct {
	c    *caldav.Client
	base *url.URL // scheme and host
	// root is the decoded path of the Store's root without a trailing
	// slash ("" for the server's own root); rootSegs its segments.
	root     string
	rootSegs []string
	log      *slog.Logger
}

// Open makes the Store of a configuration. Nothing is sent; a root that
// does not exist shows in the first operation (remoteFolderNotFound).
func Open(o Options) (Store, error) {
	s, err := caldav.NormaliseServerURL(o.Config.ServerURL)
	if err != nil {
		return nil, err
	}
	u, _ := url.Parse(s)
	if err := ValidPath(o.Config.Folder, true); err != nil {
		return nil, err
	}
	fr, err := fileRoot(u, o.Config)
	if err != nil {
		return nil, err
	}
	root := fr
	if o.Config.Folder != "" {
		root = fr + "/" + o.Config.Folder
	}
	prefix := root
	if prefix == "" {
		prefix = "/"
	}
	log := o.Log
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	ua := o.UserAgent
	if ua == "" {
		ua = DefaultUserAgent
	}
	pw := o.Password
	c, err := caldav.NewClient(caldav.Options{
		ServerURL:         s,
		Username:          o.Config.Username,
		Password:          func(context.Context) (string, error) { return pw, nil },
		CertificateSHA256: o.Config.CertificateSHA256,
		PathPrefix:        prefix,
		HTTP:              o.HTTP,
		Log:               log,
		UserAgent:         ua,
	})
	if err != nil {
		return nil, err
	}
	st := &davStore{c: c, base: &url.URL{Scheme: u.Scheme, Host: u.Host}, root: root, log: log}
	if root != "" {
		st.rootSegs = strings.Split(strings.TrimPrefix(root, "/"), "/")
	}
	return st, nil
}

// url is the URL of a relative path (already valid); dir adds the
// trailing slash of a collection. Every segment is escaped here.
func (s *davStore) url(p string, dir bool) *url.URL {
	var raw strings.Builder
	for _, seg := range s.rootSegs {
		raw.WriteString("/" + url.PathEscape(seg))
	}
	if p != "" {
		for _, seg := range strings.Split(p, "/") {
			raw.WriteString("/" + url.PathEscape(seg))
		}
	}
	decoded := s.root
	if p != "" {
		decoded += "/" + p
	}
	if dir || decoded == "" {
		raw.WriteString("/")
		decoded += "/"
	}
	u := *s.base
	u.Path = decoded
	u.RawPath = raw.String()
	return &u
}

// relative maps a multistatus href (an escaped path on the server's
// origin) to a path relative to the root; ok false for anything not at
// or under the root or with an unusable segment.
func (s *davStore) relative(href string) (string, bool) {
	href = strings.TrimSuffix(href, "/")
	if !strings.HasPrefix(href, "/") && href != "" {
		return "", false
	}
	var segs []string
	if href != "" {
		for _, raw := range strings.Split(strings.TrimPrefix(href, "/"), "/") {
			seg, err := url.PathUnescape(raw)
			if err != nil {
				return "", false
			}
			segs = append(segs, seg)
		}
	}
	if len(segs) < len(s.rootSegs) || !slices.Equal(segs[:len(s.rootSegs)], s.rootSegs) {
		return "", false
	}
	rest := segs[len(s.rootSegs):]
	for _, seg := range rest {
		if !ValidSegment(seg) {
			return "", false
		}
	}
	p := strings.Join(rest, "/")
	if len(p) > api.MaxStoragePathBytes {
		return "", false
	}
	return p, true
}

var propfindProps = []xml.Name{caldav.PropResourceType, caldav.PropGetContentLength, caldav.PropGetLastModified, caldav.PropGetETag}

// entry makes an Entry of a response at relative path p.
func entry(p string, r caldav.Response) Entry {
	e := Entry{Path: p, Dir: r.Props.Is(caldav.TypeCollection), Size: -1, Modified: r.Props.LastModified, ETag: r.Props.ETag}
	if i := strings.LastIndexByte(p, '/'); i >= 0 {
		e.Name = p[i+1:]
	} else {
		e.Name = p
	}
	if !e.Dir && r.Props.ContentLengthSet {
		e.Size = r.Props.ContentLength
	}
	return e
}

// propfind lists path at depth 0 or 1: the responses mapped to relative
// paths, those outside the root dropped.
func (s *davStore) propfind(ctx context.Context, p string, depth int) (self *Entry, kids []Entry, err error) {
	rs, err := s.c.PropfindURL(ctx, s.url(p, depth == 1), depth, propfindProps...)
	if err != nil {
		return nil, nil, ToAPIError(err)
	}
	dropped := 0
	for _, r := range rs {
		if r.Status != 0 && r.Status != http.StatusOK {
			continue
		}
		rel, ok := s.relative(r.Href)
		if !ok {
			dropped++
			continue
		}
		switch {
		case rel == p:
			e := entry(rel, r)
			self = &e
		case depth == 1 && isChild(p, rel):
			kids = append(kids, entry(rel, r))
		default:
			dropped++
		}
	}
	if dropped > 0 {
		s.log.Debug("webstore listing dropped responses", "count", dropped)
	}
	return self, kids, nil
}

// isChild reports whether rel is directly in folder p.
func isChild(p, rel string) bool {
	if p == "" {
		return rel != "" && !strings.Contains(rel, "/")
	}
	rest, ok := strings.CutPrefix(rel, p+"/")
	return ok && rest != "" && !strings.Contains(rest, "/")
}

func (s *davStore) Stat(ctx context.Context, p string) (Entry, error) {
	if err := ValidPath(p, true); err != nil {
		return Entry{}, err
	}
	self, _, err := s.propfind(ctx, p, 0)
	if err != nil {
		return Entry{}, err
	}
	if self == nil {
		return Entry{}, notFound("path")
	}
	return *self, nil
}

func (s *davStore) List(ctx context.Context, p string, max int) ([]Entry, bool, error) {
	if err := ValidPath(p, true); err != nil {
		return nil, false, err
	}
	if max <= 0 || max > MaxListEntries {
		max = MaxListEntries
	}
	self, kids, err := s.propfind(ctx, p, 1)
	if err != nil {
		return nil, false, err
	}
	if self != nil && !self.Dir {
		return nil, false, notFound("folder")
	}
	slices.SortFunc(kids, func(a, b Entry) int { return strings.Compare(a.Name, b.Name) })
	kids = slices.CompactFunc(kids, func(a, b Entry) bool { return a.Path == b.Path })
	truncated := len(kids) > max
	if truncated {
		kids = kids[:max]
	}
	return kids, truncated, nil
}

func (s *davStore) MakeDir(ctx context.Context, p string) error {
	if err := ValidPath(p, false); err != nil {
		return err
	}
	err := s.c.Mkcol(ctx, s.url(p, true))
	if err == nil {
		return nil
	}
	if st := caldav.Status(err); st == http.StatusMethodNotAllowed {
		// Something is there already: fine when it is a folder.
		e, serr := s.Stat(ctx, p)
		if serr != nil {
			return serr
		}
		if !e.Dir {
			return api.NewError(api.CodeConflict, "webstore: a file of that name exists")
		}
		return nil
	}
	return ToAPIError(err)
}

func (s *davStore) MakeDirAll(ctx context.Context, p string) error {
	if err := ValidPath(p, true); err != nil {
		return err
	}
	if p == "" {
		return s.isDir(ctx, "")
	}
	segs := strings.Split(p, "/")
	for i := range segs {
		if err := s.MakeDir(ctx, strings.Join(segs[:i+1], "/")); err != nil {
			return err
		}
	}
	return nil
}

// isDir is nil when p is a folder, remoteFolderNotFound otherwise.
func (s *davStore) isDir(ctx context.Context, p string) error {
	e, err := s.Stat(ctx, p)
	if err != nil {
		return err
	}
	if !e.Dir {
		return notFound("folder")
	}
	return nil
}

func (s *davStore) Put(ctx context.Context, p string, r io.Reader, size int64) error {
	if err := ValidPath(p, false); err != nil {
		return err
	}
	_, err := s.c.PutFile(ctx, s.url(p, false), r, size, "")
	return ToAPIError(err)
}

func (s *davStore) Get(ctx context.Context, p string, w io.Writer, limit int64) (int64, error) {
	if err := ValidPath(p, false); err != nil {
		return 0, err
	}
	n, err := s.c.GetFile(ctx, s.url(p, false), w, limit)
	return n, ToAPIError(err)
}

func (s *davStore) Delete(ctx context.Context, p string) error {
	if err := ValidPath(p, false); err != nil {
		return err
	}
	return ToAPIError(s.c.DeleteURL(ctx, s.url(p, false)))
}
