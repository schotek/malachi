// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package tasks is the reference of the tasks' pure UI logic and of every
// text they show (docs/plans/tasks.md §5, wireframes W1–W5): the Tasks
// view of the Calendar mode (the sidebar's group, the sections and rows of
// the list, its ordering), the tasks in the week's all-day strip and the
// month's cells, the task detail, the New Task / Edit Task form with its
// validation, the read-only reasons, the empty, consent, offline and
// conflict states, the pre-fill from a message and from a board case,
// the Board's Today strip line, the reminder notification and the view's
// keys.
//
// The package is pure (no GTK, no gettext, no cgo): the caller passes a
// Translator (board.Translator, so GTK passes i18n.Tr) and the calendar's
// Env with a Strftime that writes dates in the user's locale. The Omarchy
// client reaches it through its Go bridge first; the macOS, GTK and
// Windows clients port it later (plan §5, T6). Times of the API are UTC
// instants; days are decided in the zone of the Env. Strings from servers
// and other people (list names, titles, notes, subjects) are display text
// the daemon cleaned; the package cleans them again and formats them into
// its msgids, never concatenating sentences, and never interprets them as
// markup.
//
// The Tasks view is deliberately not one of calendar.Views (plan §11.3):
// GTK builds its view switch from that list and stays as it is until T6.
// A client that has tasks adds ViewNick itself.
package tasks

import (
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// Translator translates a msgid of the malachi domain (board.Translator).
type Translator = board.Translator

// Env is what texts with dates are written with (calendar.Env: the
// translator, the strftime writer, the zone of the days).
type Env = calendar.Env

// ViewNick is the value of the key calendar-view for the Tasks view (the
// fifth view beside calendar.Views' four).
const ViewNick = "tasks"
