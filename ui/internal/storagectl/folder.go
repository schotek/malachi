// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package storagectl

import (
	"net"
	"net/url"
	"strings"
	"unicode"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
)

// Folder is a folder of the list: its name as shown (cleaned: no control,
// format or bidi characters, capped) and its path relative to the file
// root, as the daemon gave it, which goes back in the calls.
type Folder struct {
	Name string
	Path string
}

// Crumb is a part of the path shown above the list: the root (Strings.Root)
// and each folder down to the one shown, each with the path that opens it.
type Crumb struct {
	Name string
	Path string
}

// CleanName is a name from the server as the assistant shows it: one line
// of plain text without control, format or bidi characters, at most
// api.MaxStorageNameBytes. The daemon cleans it already; the client does
// it again because the text is the server's. A name left empty shows as
// "…".
func CleanName(s string) string {
	if c := board.CleanLine(s, api.MaxStorageNameBytes); c != "" {
		return c
	}
	return "…"
}

// Crumbs are the parts of path: the root first.
func Crumbs(path, root string) []Crumb {
	out := []Crumb{{Name: root, Path: ""}}
	if path == "" {
		return out
	}
	segs := strings.Split(path, "/")
	for i, s := range segs {
		out = append(out, Crumb{Name: CleanName(s), Path: strings.Join(segs[:i+1], "/")})
	}
	return out
}

// Parent is the path of the folder above path ("" for a folder in the
// root, and for the root itself).
func Parent(path string) string {
	if i := strings.LastIndexByte(path, '/'); i >= 0 {
		return path[:i]
	}
	return ""
}

// Join is the path of the folder name in parent.
func Join(parent, name string) string {
	if parent == "" {
		return name
	}
	return parent + "/" + name
}

// DisplayPath is a folder path as shown on its own ("/" for the root,
// otherwise the path with its names cleaned).
func DisplayPath(path string) string {
	if path == "" {
		return "/"
	}
	segs := strings.Split(path, "/")
	for i, s := range segs {
		segs[i] = CleanName(s)
	}
	return strings.Join(segs, "/")
}

// CheckFolderName checks a new folder's name typed in parent by the
// daemon's rules of a path segment (docs/plans/web-storage.md §1.3): the
// name is trimmed; empty is not ok without a problem (the Create button
// is just off); ".", "..", a NUL, control or format characters and
// invalid UTF-8 are refused, as are "/" and "\", a name over
// api.MaxStorageSegmentBytes and a path over api.MaxStoragePathBytes.
// It returns the path of the new folder when ok.
func CheckFolderName(parent, name string, tr Translator) (path string, ok bool, problem string) {
	invalid, slash, long := nameTexts(tr)
	name = strings.TrimSpace(name)
	switch {
	case name == "":
		return "", false, ""
	case name == "." || name == "..":
		return "", false, invalid
	case strings.ContainsAny(name, `/\`):
		return "", false, slash
	case !utf8.ValidString(name):
		return "", false, invalid
	}
	for _, r := range name {
		if unicode.IsControl(r) || unicode.Is(unicode.Cf, r) {
			return "", false, invalid
		}
	}
	if len(name) > api.MaxStorageSegmentBytes {
		return "", false, long
	}
	path = Join(parent, name)
	if len(path) > api.MaxStoragePathBytes {
		return "", false, long
	}
	return path, true, ""
}

// CheckServer checks the server field: ok once something is typed; an
// http address outside this computer is refused with Strings.ServerHTTPS
// (the daemon refuses it too: a password never goes unencrypted over the
// network).
func CheckServer(raw string, tr Translator) (ok bool, problem string) {
	s := strings.TrimSpace(raw)
	if s == "" {
		return false, ""
	}
	if len(s) >= 7 && strings.EqualFold(s[:7], "http://") {
		u, err := url.Parse(s)
		if err != nil || !loopback(u.Hostname()) {
			return false, Texts(tr).ServerHTTPS
		}
	}
	return true, ""
}

// loopback reports a host of this computer.
func loopback(host string) bool {
	if strings.EqualFold(host, "localhost") {
		return true
	}
	ip := net.ParseIP(host)
	return ip != nil && ip.IsLoopback()
}

// hostOf is the host of a server address, typed or normalised; "" when it
// is none.
func hostOf(s string) string {
	s = strings.TrimSpace(s)
	if !strings.Contains(s, "://") {
		s = "https://" + s
	}
	u, err := url.Parse(s)
	if err != nil {
		return ""
	}
	return strings.ToLower(u.Hostname())
}
