// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"encoding/json"
	"errors"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/client"
)

// Host is what the bridge needs of the application around it: the Qt
// window through cgo (cgo.go), a fake in the tests. Every method but Wake
// and Call is called on the main thread only, from inside a call of the
// application into the bridge.
type Host interface {
	// Wake: functions were posted to the loop; the application drains it
	// on the main thread soon. Any goroutine.
	Wake()
	// Call sends a call to the daemon; the answer comes back through
	// Caller.Reply with the same id. Any goroutine.
	Call(id int64, method string, params []byte, timeout time.Duration)
	// Emit hands the window something to show or do (events.go).
	Emit(kind string, payload []byte)
	// The shared catalogs (calendar.Translator).
	T(msgid string) string
	N(msgid, plural string, n int) string
	C(context, msgid string) string
	// Strftime writes t's wall clock, in t's own zone, with a strftime
	// format in the user's language (calendar.Strftime).
	Strftime(t time.Time, format string) string
	// RPCText is the sentence of a failed call for the action what
	// (widget.RPCErrorText of the GTK client): failure is FailureJSON's.
	RPCText(what string, failure []byte) string
	// Setting reads a key of the settings as JSON (value nil), or writes
	// value and answers nil.
	Setting(key string, value []byte) []byte
}

// translator is the host's catalogs as a calendar.Translator.
type translator struct{ h Host }

func (t translator) T(msgid string) string                { return t.h.T(msgid) }
func (t translator) N(msgid, plural string, n int) string { return t.h.N(msgid, plural, n) }
func (t translator) C(context, msgid string) string       { return t.h.C(context, msgid) }

var _ calendar.Translator = translator{}

// The kinds of a failed call between the application and the bridge: the
// "kind" of the error JSON of omgoReply, as the application's
// CallError::Kind names them.
const (
	failNotConnected = "notConnected"
	failDisconnected = "disconnected"
	failTimeout      = "timeout"
	failDaemon       = "daemon"
	failProtocol     = "protocol"
)

// failure is the error JSON of omgoReply: {"kind": …, "error": {code,
// message, data}}, error only for kind "daemon".
type failure struct {
	Kind  string     `json:"kind"`
	Error *api.Error `json:"error,omitempty"`
}

// errProtocol is an answer that is no answer of the protocol.
var errProtocol = errors.New("the daemon's answer could not be read")

// errorOf is the error a failure stands for, of the types the GTK
// client's own client returns (client.Client.Call), so that calendardata
// reads it unchanged: client.ErrDisconnected without a connection,
// context.DeadlineExceeded for a call that ran out of time, *api.Error for
// the daemon's refusal.
func errorOf(raw []byte) error {
	var f failure
	if err := json.Unmarshal(raw, &f); err != nil {
		return errProtocol
	}
	switch f.Kind {
	case failNotConnected, failDisconnected:
		return client.ErrDisconnected
	case failTimeout:
		return context.DeadlineExceeded
	case failDaemon:
		if f.Error != nil {
			return f.Error
		}
	}
	return errProtocol
}

// FailureJSON is err as the error JSON of omgoReply, for the host's
// RPCText: the inverse of errorOf.
func FailureJSON(err error) []byte {
	f := failure{Kind: failProtocol}
	var e *api.Error
	switch {
	case errors.As(err, &e):
		f = failure{Kind: failDaemon, Error: e}
	case errors.Is(err, client.ErrDisconnected):
		f.Kind = failDisconnected
	case errors.Is(err, context.DeadlineExceeded), errors.Is(err, context.Canceled):
		f.Kind = failTimeout
	}
	b, _ := json.Marshal(f)
	return b
}
