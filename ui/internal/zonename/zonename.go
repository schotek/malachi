// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package zonename names a time zone as the daemon takes it: by its IANA
// name (Europe/Prague), never Go's "Local" for the process's zone, which
// event.create and event.list refuse ("timeZone is not an IANA zone").
// A leaf: the calendar, its data and the Board all name zones with it.
package zonename

import (
	"os"
	"path/filepath"
	"strings"
	"time"
)

// Of is loc's IANA name, which the daemon requires (event.list
// refuses a zone that is not IANA). Go names the process's zone "Local";
// then TZ (":Europe/Prague", or a path into a zoneinfo tree) or the
// /etc/localtime link names it, else "UTC". A nil loc is time.Local.
func Of(loc *time.Location) string {
	if loc == nil {
		loc = time.Local
	}
	if n := loc.String(); n != "Local" && n != "" {
		return n
	}
	if tz, ok := os.LookupEnv("TZ"); ok {
		if n := zoneOfPath(strings.TrimPrefix(tz, ":")); n != "" {
			return n
		}
		if tz == "" {
			return "UTC"
		}
	}
	if p, err := filepath.EvalSymlinks("/etc/localtime"); err == nil {
		if n := zoneOfPath(p); n != "" {
			return n
		}
	}
	return "UTC"
}

// zoneOfPath is the zone named by a TZ value or a zoneinfo path: the part
// after "zoneinfo/", or the value itself when it is a name Go can load.
func zoneOfPath(p string) string {
	if i := strings.LastIndex(p, "zoneinfo/"); i >= 0 {
		p = p[i+len("zoneinfo/"):]
	} else if strings.HasPrefix(p, "/") {
		return ""
	}
	if p == "" || p == "Local" {
		return ""
	}
	if _, err := time.LoadLocation(p); err != nil {
		return ""
	}
	return p
}
