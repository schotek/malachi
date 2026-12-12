// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"sync"
	"time"

	"github.com/schotek/malachi/ui/internal/board"
)

// Loop is board.Loop on Qt's main thread: the controller and the source
// live there, as they live on GLib's main loop in the GTK client
// (glibLoop). Post queues a function from any goroutine and wakes the
// application once until it drains; the application then runs Drain on
// the main thread (a queued call), which runs what was queued, in order.
type Loop struct {
	wake func()
	// after runs f once d has passed, on some goroutine; time.AfterFunc
	// unless a test gives its own.
	after func(d time.Duration, f func())

	mu    sync.Mutex
	queue []func()
	woken bool
}

var _ board.Loop = (*Loop)(nil)

// NewLoop is a loop that calls wake when it has something to run.
func NewLoop(wake func()) *Loop {
	return &Loop{wake: wake, after: func(d time.Duration, f func()) { time.AfterFunc(d, f) }}
}

// Post implements board.Loop.
func (l *Loop) Post(f func()) {
	l.mu.Lock()
	l.queue = append(l.queue, f)
	wake := !l.woken
	l.woken = true
	l.mu.Unlock()
	// Outside the lock: the application may drain at once.
	if wake && l.wake != nil {
		l.wake()
	}
}

// After implements board.Loop.
func (l *Loop) After(d time.Duration, f func()) {
	l.after(d, func() { l.Post(f) })
}

// Drain runs what was posted until now; what those functions post wakes
// the application again and runs in the next drain.
func (l *Loop) Drain() {
	l.mu.Lock()
	queue := l.queue
	l.queue = nil
	l.woken = false
	l.mu.Unlock()
	for _, f := range queue {
		f()
	}
}

// Pending reports functions waiting for a drain.
func (l *Loop) Pending() bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	return len(l.queue) > 0
}
