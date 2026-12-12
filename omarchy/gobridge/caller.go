// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"encoding/json"
	"fmt"
	"sync"
	"time"

	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/client"
)

// Caller is board.Caller over the application's connection: a call is
// handed to the application (Host.Call) with an id and its goroutine
// waits for Reply with that id, or for its context. The daemon source
// calls it off the main thread, as it calls the GTK client's
// client.Client; it must never be called on the main thread, which is
// where the answer comes from.
type Caller struct {
	host Host

	mu      sync.Mutex
	next    int64
	pending map[int64]chan answer
	closed  bool
}

var _ board.Caller = (*Caller)(nil)

type answer struct {
	result json.RawMessage
	err    error
}

// NewCaller is a caller through host.
func NewCaller(host Host) *Caller {
	return &Caller{host: host, pending: map[int64]chan answer{}}
}

// Call implements board.Caller: params as JSON (nil sends none), the
// result decoded into result (nil drops it). The errors are the GTK
// client's (errorOf).
func (c *Caller) Call(ctx context.Context, method string, params any, result any) error {
	var raw []byte
	if params != nil {
		b, err := json.Marshal(params)
		if err != nil {
			return fmt.Errorf("marshal params: %w", err)
		}
		raw = b
	}
	var timeout time.Duration
	if deadline, ok := ctx.Deadline(); ok {
		if timeout = time.Until(deadline); timeout <= 0 {
			return context.DeadlineExceeded
		}
	}

	c.mu.Lock()
	if c.closed {
		c.mu.Unlock()
		return client.ErrDisconnected
	}
	c.next++
	id := c.next
	ch := make(chan answer, 1)
	c.pending[id] = ch
	c.mu.Unlock()

	c.host.Call(id, method, raw, timeout)
	select {
	case <-ctx.Done():
		c.forget(id)
		return ctx.Err()
	case a := <-ch:
		if a.err != nil {
			return a.err
		}
		if result != nil && len(a.result) > 0 {
			if err := json.Unmarshal(a.result, result); err != nil {
				return fmt.Errorf("decode result of %s: %w", method, err)
			}
		}
		return nil
	}
}

func (c *Caller) forget(id int64) {
	c.mu.Lock()
	delete(c.pending, id)
	c.mu.Unlock()
}

// Reply is the application's answer to call id: the result's JSON, or
// failure's (errorOf) when failure is not empty. An answer nobody waits
// for any more (its context ended) is dropped.
func (c *Caller) Reply(id int64, result, failure []byte) {
	c.mu.Lock()
	ch, ok := c.pending[id]
	delete(c.pending, id)
	c.mu.Unlock()
	if !ok {
		return
	}
	if len(failure) > 0 {
		ch <- answer{err: errorOf(failure)}
		return
	}
	ch <- answer{result: append(json.RawMessage(nil), result...)}
}

// Close fails every call waiting, and every later one, with
// client.ErrDisconnected: the application is going.
func (c *Caller) Close() {
	c.mu.Lock()
	c.closed = true
	pending := c.pending
	c.pending = map[int64]chan answer{}
	c.mu.Unlock()
	for _, ch := range pending {
		ch <- answer{err: client.ErrDisconnected}
	}
}

// Open takes calls again after Close (a new bridge in the same process).
func (c *Caller) Open() {
	c.mu.Lock()
	c.closed = false
	c.mu.Unlock()
}
