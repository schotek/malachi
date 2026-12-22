// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package tasksync

import (
	"regexp"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/internal/calendar"
	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/pkg/api"
)

// What every task string goes through, whether a server, a client or an
// assistant wrote it (docs/api.md §4.23): NFC is not forced (CleanLine
// keeps the text as written), but control, format, bidi and invisible
// characters go and the caps hold.

// maxRemoteIDBytes caps a remote id (a URL or a Graph id) the engine
// stores.
const maxRemoteIDBytes = 2048

// maxMatchKeyBytes caps a match key (a UID).
const maxMatchKeyBytes = calendar.MaxUIDBytes

// CleanTitle is a task title as stored: one line, ≤ api.MaxTaskTitleBytes.
func CleanTitle(s string) string { return calendar.CleanLine(s, api.MaxTaskTitleBytes) }

// CleanNotes is a task's notes as stored: plain text, ≤
// api.MaxTaskNotesBytes.
func CleanNotes(s string) string { return calendar.CleanBlock(s, api.MaxTaskNotesBytes) }

// CleanListName is a list's name as stored.
func CleanListName(s string) string { return calendar.CleanLine(s, api.MaxTaskListNameBytes) }

// CleanSubject is a linked message's subject as shown.
func CleanSubject(s string) string { return calendar.CleanLine(s, api.MaxTaskLinkSubjectBytes) }

var hexColor = regexp.MustCompile(`^#[0-9a-f]{6}$`)

// CleanColor is a server's colour as stored: "#rrggbb" lower case, else
// "".
func CleanColor(s string) string {
	s = strings.ToLower(strings.TrimSpace(s))
	if len(s) == 9 && strings.HasPrefix(s, "#") { // #rrggbbaa (Apple, Nextcloud)
		s = s[:7]
	}
	if hexColor.MatchString(s) {
		return s
	}
	return ""
}

// maxNoteLinks caps the links Links returns.
const maxNoteLinks = calendar.MaxLinks

// Links returns the http and https links of notes, in order and without
// duplicates, at most 50: a link starts at "http://" or "https://" (any
// case) not inside a word and ends at whitespace, a quote, an angle
// bracket or a backslash, without trailing punctuation. An https link is
// what calendar.SafeLink accepts, in its form; an http link passes the
// same checks under https and keeps its scheme. Nothing else
// (javascript:, data:, file:, mailto:) is ever a link.
func Links(notes string) []string {
	out := []string{}
	seen := map[string]bool{}
	lower := strings.ToLower(notes)
	for i := 0; i < len(notes) && len(out) < maxNoteLinks; {
		j := strings.Index(lower[i:], "http")
		if j < 0 {
			break
		}
		start := i + j
		i = start + 4
		plain := strings.HasPrefix(lower[start:], "http://")
		if !plain && !strings.HasPrefix(lower[start:], "https://") {
			continue
		}
		if start > 0 {
			if r, _ := utf8.DecodeLastRuneInString(notes[:start]); isWordRune(r) {
				continue
			}
		}
		end := start
		for end < len(notes) && !linkStop(notes[end]) {
			end++
		}
		i = end
		raw := trimLinkTail(notes[start:end])
		var link string
		if plain {
			n, ok := calendar.SafeLink("https://" + raw[len("http://"):])
			if !ok {
				continue
			}
			link = "http://" + n[len("https://"):]
		} else {
			n, ok := calendar.SafeLink(raw)
			if !ok {
				continue
			}
			link = n
		}
		if !seen[link] {
			seen[link] = true
			out = append(out, link)
		}
	}
	return out
}

func isWordRune(r rune) bool {
	return r == '_' || r == '-' || r == '.' || r == '/' || r == ':' || r == '@' ||
		('a' <= r && r <= 'z') || ('A' <= r && r <= 'Z') || ('0' <= r && r <= '9') || r >= 0x80
}

func linkStop(c byte) bool {
	return c <= ' ' || c == '"' || c == '\'' || c == '<' || c == '>' || c == '\\' || c == '`' || c == 0x7f
}

// trimLinkTail drops trailing punctuation, and a closing parenthesis or
// bracket the link does not open.
func trimLinkTail(s string) string {
	for len(s) > 0 {
		c := s[len(s)-1]
		switch c {
		case '.', ',', ';', ':', '!', '?':
			s = s[:len(s)-1]
			continue
		case ')':
			if strings.Count(s, "(") < strings.Count(s, ")") {
				s = s[:len(s)-1]
				continue
			}
		case ']':
			if strings.Count(s, "[") < strings.Count(s, "]") {
				s = s[:len(s)-1]
				continue
			}
		}
		break
	}
	return s
}

// DueColumns are the stored columns of a due date: date, time "HH:MM"
// ("" a day), zone (IANA, "" floating) and, for a time in a zone, its
// instant. A time that does not read is dropped (the day stays); a zone
// that does not load makes the time floating. ok false: no due date (nil,
// or a date that does not read).
func DueColumns(d *api.TaskDue) (date, hm, zone string, at time.Time, ok bool) {
	if d == nil {
		return "", "", "", time.Time{}, false
	}
	day, err := time.Parse(time.DateOnly, string(d.Date))
	if err != nil {
		return "", "", "", time.Time{}, false
	}
	date = day.Format(time.DateOnly)
	if d.Time == "" {
		return date, "", "", time.Time{}, true
	}
	clock, err := time.Parse("15:04", d.Time)
	if err != nil || len(d.Time) != 5 {
		return date, "", "", time.Time{}, true
	}
	hm = clock.Format("15:04")
	if d.TimeZone == "" {
		return date, hm, "", time.Time{}, true
	}
	loc, err := time.LoadLocation(string(d.TimeZone))
	if err != nil || string(d.TimeZone) == "Local" {
		return date, hm, "", time.Time{}, true
	}
	at = time.Date(day.Year(), day.Month(), day.Day(), clock.Hour(), clock.Minute(), 0, 0, loc).UTC()
	return date, hm, loc.String(), at, true
}

// DueOf is the api.TaskDue of a stored task; nil when it has none.
func DueOf(t store.StoredTask) *api.TaskDue {
	if t.DueDate == "" {
		return nil
	}
	return &api.TaskDue{Date: api.Date(t.DueDate), Time: t.DueTime, TimeZone: api.TimeZone(t.DueZone)}
}

// Row is the stored form of a server's task (cleaned); ok false when the
// store cannot keep it (no remote id, one too long).
func Row(t RemoteTask) (store.StoredTask, bool) {
	if t.RemoteID == "" || len(t.RemoteID) > maxRemoteIDBytes || len(t.ETag) > maxRemoteIDBytes {
		return store.StoredTask{}, false
	}
	rawKind := t.RawKind
	if rawKind != "ics" && rawKind != "graph" {
		rawKind, t.Raw = "", nil
	}
	row := store.StoredTask{
		RemoteID: t.RemoteID, ETag: t.ETag, Raw: t.Raw, RawKind: rawKind,
		Title: CleanTitle(t.Title), Notes: CleanNotes(t.Notes),
		Status: t.Status, SourceStatus: calendar.CleanLine(t.SourceStatus, 64),
		RemindAt: t.RemindAt.UTC(), Importance: t.Importance, Recurrence: t.Recurrence,
		SubtaskCount: max(t.SubtaskCount, 0), ReadOnlyReason: t.ReadOnly,
		Created: t.Created.UTC(), Modified: t.Modified.UTC(),
	}
	if len(t.MatchKey) <= maxMatchKeyBytes {
		row.MatchKey = calendar.CleanLine(t.MatchKey, maxMatchKeyBytes)
	}
	switch t.Status {
	case api.TaskDone, api.TaskCancelled:
		row.CompletedAt = t.CompletedAt.UTC()
	default:
		row.Status = api.TaskOpen
	}
	if t.Status == api.TaskCancelled && row.ReadOnlyReason == "" {
		row.ReadOnlyReason = api.TaskReadOnlyCancelled
	}
	if t.Recurrence != nil && row.ReadOnlyReason == "" {
		row.ReadOnlyReason = api.TaskReadOnlyRecurring
	}
	if date, hm, zone, at, ok := DueColumns(t.Due); ok {
		row.DueDate, row.DueTime, row.DueZone, row.DueAt = date, hm, zone, at
	}
	if t.Link != nil && t.Link.RFCMessageID != "" && t.Link.AccountID != "" {
		row.Link = &store.TaskMessageLink{AccountID: t.Link.AccountID,
			MsgKey: calendar.CleanLine(t.Link.RFCMessageID, 998), Subject: CleanSubject(t.Link.Subject)}
	}
	return row, true
}
