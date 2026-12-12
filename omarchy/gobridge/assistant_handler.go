// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bufio"
	"os"
	"path/filepath"
	"strings"
)

// Whether an application handles the links of a URL scheme: the GTK
// client asks GIO (gio.AppInfoGetDefaultForURIScheme in
// window/assistant.go RefreshHandlers), which reads the desktop's MIME
// associations; this is the same lookup without GIO, after the XDG MIME
// Applications specification: an x-scheme-handler/<scheme> association in
// a mimeapps.list (the defaults and the added ones, a removed one left
// out) naming a desktop file that exists, else a desktop file that lists
// the type (mimeinfo.cache, or the file's own MimeType). Claude Code
// registers its claude-cli handler this way after its first interactive
// prompt; the handler chooses the terminal.

// xdgDirs are the directories of the lookup, from an environment.
type xdgDirs struct {
	// config are the mimeapps.list directories in their order of
	// precedence; apps the applications directories.
	config []string
	apps   []string
}

// xdgDirsOf are the directories of getenv's environment with home as the
// user's home.
func xdgDirsOf(getenv func(string) string, home string) xdgDirs {
	list := func(v, fallback string) []string {
		if v == "" {
			v = fallback
		}
		var out []string
		for _, d := range filepath.SplitList(v) {
			if filepath.IsAbs(d) {
				out = append(out, d)
			}
		}
		return out
	}
	one := func(v, fallback string) string {
		if v == "" || !filepath.IsAbs(v) {
			return fallback
		}
		return v
	}
	configHome := one(getenv("XDG_CONFIG_HOME"), filepath.Join(home, ".config"))
	dataHome := one(getenv("XDG_DATA_HOME"), filepath.Join(home, ".local", "share"))
	var d xdgDirs
	d.config = append(d.config, configHome)
	d.config = append(d.config, list(getenv("XDG_CONFIG_DIRS"), "/etc/xdg")...)
	d.apps = append(d.apps, filepath.Join(dataHome, "applications"))
	for _, dir := range list(getenv("XDG_DATA_DIRS"), "/usr/local/share:/usr/share") {
		d.apps = append(d.apps, filepath.Join(dir, "applications"))
	}
	// The applications directories hold a mimeapps.list of their own,
	// after the configuration's.
	d.config = append(d.config, d.apps...)
	return d
}

// schemeHandled says whether an application handles scheme's links in
// this process's environment.
func schemeHandled(scheme string) bool {
	home, err := os.UserHomeDir()
	if err != nil {
		home = ""
	}
	return schemeHandledIn(xdgDirsOf(os.Getenv, home), scheme)
}

// schemeHandledIn is schemeHandled over the directories d.
func schemeHandledIn(d xdgDirs, scheme string) bool {
	if scheme == "" {
		return false
	}
	mime := "x-scheme-handler/" + scheme
	removed := map[string]bool{}
	for _, dir := range d.config {
		groups := readIni(filepath.Join(dir, "mimeapps.list"))
		for _, id := range splitIDs(groups["Removed Associations"][mime]) {
			removed[id] = true
		}
		for _, group := range []string{"Default Applications", "Added Associations"} {
			for _, id := range splitIDs(groups[group][mime]) {
				if !removed[id] && desktopUsable(d, id) {
					return true
				}
			}
		}
	}
	for _, dir := range d.apps {
		for _, id := range splitIDs(readIni(filepath.Join(dir, "mimeinfo.cache"))["MIME Cache"][mime]) {
			if !removed[id] && desktopUsable(d, id) {
				return true
			}
		}
		entries, err := os.ReadDir(dir)
		if err != nil {
			continue
		}
		for _, e := range entries {
			id := e.Name()
			if e.IsDir() || !strings.HasSuffix(id, ".desktop") || removed[id] {
				continue
			}
			entry := readIni(filepath.Join(dir, id))["Desktop Entry"]
			if entry == nil || entry["Hidden"] == "true" {
				continue
			}
			for _, t := range splitIDs(entry["MimeType"]) {
				if t == mime {
					return true
				}
			}
		}
	}
	return false
}

// desktopUsable says whether the desktop file id is in an applications
// directory (the first one that has it counts) and is not hidden.
func desktopUsable(d xdgDirs, id string) bool {
	if !strings.HasSuffix(id, ".desktop") || strings.Contains(id, "/") {
		return false
	}
	for _, dir := range d.apps {
		path := filepath.Join(dir, id)
		if _, err := os.Stat(path); err != nil {
			continue
		}
		entry := readIni(path)["Desktop Entry"]
		return entry != nil && entry["Hidden"] != "true"
	}
	return false
}

// splitIDs are the entries of a ";"-separated list, without empty ones.
func splitIDs(v string) []string {
	var out []string
	for _, s := range strings.Split(v, ";") {
		if s = strings.TrimSpace(s); s != "" {
			out = append(out, s)
		}
	}
	return out
}

// readIni reads a desktop-style file as its groups' keys (the first value
// of a key counts); nil when it cannot be read.
func readIni(path string) map[string]map[string]string {
	f, err := os.Open(path)
	if err != nil {
		return nil
	}
	defer f.Close()
	out := map[string]map[string]string{}
	var group map[string]string
	sc := bufio.NewScanner(f)
	for sc.Scan() {
		line := strings.TrimSpace(sc.Text())
		switch {
		case line == "" || strings.HasPrefix(line, "#"):
		case strings.HasPrefix(line, "[") && strings.HasSuffix(line, "]"):
			name := line[1 : len(line)-1]
			if out[name] == nil {
				out[name] = map[string]string{}
			}
			group = out[name]
		case group != nil:
			k, v, ok := strings.Cut(line, "=")
			k = strings.TrimSpace(k)
			if _, seen := group[k]; ok && !seen {
				group[k] = strings.TrimSpace(v)
			}
		}
	}
	return out
}
