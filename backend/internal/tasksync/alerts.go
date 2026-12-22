// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package tasksync

import (
	"context"
	"errors"
	"log/slog"
	"sync"
	"time"

	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/pkg/api"
)

// The reminder scheduler (docs/plans/tasks.md U14): task_alerts holds one
// row per open task with a reminder in a visible list, with the user's
// state; one timer waits for the next due one. It runs whether or not any
// account has tasks: the local list has none. The calendar's scheduler
// cannot serve here (cal_alerts belongs to events and to accounts).

const (
	// AlertLate is how late a reminder may still be announced; a later
	// one (the computer slept through it) is marked fired silently. A
	// task's reminder stays useful longer than an event's.
	AlertLate = 24 * time.Hour
	// alertRefresh re-reads the tasks this often even without a change.
	alertRefresh = time.Hour
)

// Clock is the scheduler's time: Now and one-shot timers. Tests use a
// fake; nil gets the real one.
type Clock interface {
	Now() time.Time
	// AfterFunc calls f in its own goroutine (or the fake's Advance) after
	// d; stop cancels it and reports whether it did.
	AfterFunc(d time.Duration, f func()) (stop func() bool)
}

type realClock struct{}

func (realClock) Now() time.Time { return time.Now() }
func (realClock) AfterFunc(d time.Duration, f func()) func() bool {
	return time.AfterFunc(d, f).Stop
}

// AlertOptions wire the scheduler. Store is required.
type AlertOptions struct {
	Store *store.Store
	Clock Clock
	// Notify sends notify.taskAlert; nil = nobody.
	Notify func(api.TaskAlert)
	Log    *slog.Logger
}

// Alerts is the reminder scheduler. Its methods are safe from any
// goroutine.
type Alerts struct {
	opts  AlertOptions
	log   *slog.Logger
	kickc chan struct{}

	mu       sync.Mutex
	dirty    bool
	computed time.Time
}

// NewAlerts prepares the scheduler; Run starts it.
func NewAlerts(opts AlertOptions) *Alerts {
	if opts.Clock == nil {
		opts.Clock = realClock{}
	}
	if opts.Log == nil {
		opts.Log = slog.New(slog.DiscardHandler)
	}
	return &Alerts{opts: opts, log: opts.Log.With("component", "taskalerts"), kickc: make(chan struct{}, 1), dirty: true}
}

// Kick asks for a re-read of the tasks' reminders (any task changed).
func (a *Alerts) Kick() {
	a.mu.Lock()
	a.dirty = true
	a.mu.Unlock()
	a.poke()
}

func (a *Alerts) poke() {
	select {
	case a.kickc <- struct{}{}:
	default:
	}
}

// Run serves until ctx is cancelled.
func (a *Alerts) Run(ctx context.Context) {
	for ctx.Err() == nil {
		now := a.opts.Clock.Now()
		a.mu.Lock()
		dirty := a.dirty || !now.Before(a.computed.Add(alertRefresh))
		a.dirty = false
		a.mu.Unlock()
		if dirty {
			if err := a.Sync(ctx); err != nil && ctx.Err() == nil {
				a.log.Warn("task alerts not recomputed", "err", err)
			}
			a.mu.Lock()
			a.computed = now
			a.mu.Unlock()
		}
		if err := a.fireDue(ctx, now); err != nil && ctx.Err() == nil {
			a.log.Warn("task alerts not fired", "err", err)
		}
		a.mu.Lock()
		wait := a.computed.Add(alertRefresh).Sub(now)
		a.mu.Unlock()
		if next, ok, err := a.opts.Store.NextTaskAlert(ctx); err == nil && ok && next.Sub(now) < wait {
			wait = next.Sub(now)
		}
		wait = max(wait, time.Millisecond)
		tick := make(chan struct{}, 1)
		stop := a.opts.Clock.AfterFunc(wait, func() {
			select {
			case tick <- struct{}{}:
			default:
			}
		})
		select {
		case <-ctx.Done():
		case <-a.kickc:
		case <-tick:
		}
		stop()
	}
}

// Sync makes task_alerts follow the tasks now (core calls it after its
// writes, so that a completed task's reminder is withdrawn at once): a
// removed reminder that had fired is announced dismissed. The running
// scheduler is woken for the next due time.
func (a *Alerts) Sync(ctx context.Context) error {
	gone, err := a.opts.Store.SyncTaskAlerts(ctx)
	if err != nil {
		return err
	}
	for _, al := range gone {
		a.send(ctx, al, api.AlertDismissed)
	}
	a.poke()
	return nil
}

// fireDue fires the pending reminders that are due: announced when at
// most AlertLate late, else marked fired silently.
func (a *Alerts) fireDue(ctx context.Context, now time.Time) error {
	st := a.opts.Store
	due, err := st.DueTaskAlerts(ctx, now)
	if err != nil {
		return err
	}
	for _, al := range due {
		if err := st.FireTaskAlert(ctx, al.ID); err != nil {
			if errors.Is(err, store.ErrConflict) || errors.Is(err, store.ErrNotFound) {
				continue
			}
			return err
		}
		if now.Sub(al.When()) <= AlertLate {
			a.send(ctx, al, api.AlertDue)
		}
	}
	return nil
}

// Describe is the notification of a reminder; a task that is gone gives
// only the ids.
func (a *Alerts) Describe(ctx context.Context, al store.TaskAlert) api.TaskAlert {
	out := api.TaskAlert{AlertID: api.TaskAlertID(al.ID), TaskID: api.TaskID(al.TaskID), RemindAt: al.DueAt.UTC(),
		Importance: api.TaskImportanceNormal}
	t, err := a.opts.Store.GetTask(ctx, al.TaskID)
	if err != nil {
		return out
	}
	out.ListID, out.AccountID = api.TaskListID(t.ListID), api.AccountID(t.AccountID)
	out.Title, out.Due, out.Importance = t.Title, DueOf(t), t.Importance
	out.CanComplete = t.Status == api.TaskOpen && t.ReadOnlyReason == "" && !t.ListReadOnly
	return out
}

func (a *Alerts) send(ctx context.Context, al store.TaskAlert, state api.TaskAlertState) {
	if a.opts.Notify == nil {
		return
	}
	n := a.Describe(ctx, al)
	n.State = state
	a.opts.Notify(n)
}

// Snooze makes a fired reminder due again in minutes (task.snoozeAlert).
// invalidArgument for an unknown reminder or one that has not fired.
func (a *Alerts) Snooze(ctx context.Context, alertID string, minutes int) error {
	until := a.opts.Clock.Now().Add(time.Duration(minutes) * time.Minute)
	if err := alertError(a.opts.Store.SnoozeTaskAlert(ctx, alertID, until)); err != nil {
		return err
	}
	a.poke()
	return nil
}

// Dismiss marks a reminder dismissed (task.dismissAlert) and announces
// it, so that other clients withdraw theirs. invalidArgument for an
// unknown reminder.
func (a *Alerts) Dismiss(ctx context.Context, alertID string) error {
	st := a.opts.Store
	al, err := st.GetTaskAlert(ctx, alertID)
	if err != nil {
		return alertError(err)
	}
	if err := alertError(st.DismissTaskAlert(ctx, alertID)); err != nil {
		return err
	}
	a.send(ctx, al, api.AlertDismissed)
	a.poke()
	return nil
}

// DismissOf dismisses the fired reminder of a task (it was completed or
// deleted) and announces it; nothing when it has none that fired.
func (a *Alerts) DismissOf(ctx context.Context, taskID string) {
	al, err := a.opts.Store.TaskAlertOf(ctx, taskID)
	if err != nil || al.State != store.AlertFired {
		return
	}
	if a.opts.Store.DismissTaskAlert(ctx, al.ID) == nil {
		a.send(ctx, al, api.AlertDismissed)
	}
}

// Follow makes the reminder of a task at due follow the user's action on
// another instance (the sync group): dismissed, or snoozed until until.
// A dismissal of a reminder that fired here is announced. Reports whether
// anything changed; store.ErrNotFound when the task has no reminder here.
func (a *Alerts) Follow(ctx context.Context, taskID string, due time.Time, dismissed bool, until time.Time) (bool, error) {
	before, changed, err := a.opts.Store.SetSyncedTaskAlert(ctx, taskID, due, dismissed, until)
	if err != nil || !changed {
		return false, err
	}
	if dismissed && before.State == store.AlertFired {
		a.send(ctx, before, api.AlertDismissed)
	}
	a.poke()
	return true, nil
}

func alertError(err error) error {
	switch {
	case err == nil:
		return nil
	case errors.Is(err, store.ErrNotFound):
		return api.NewError(api.CodeInvalidArgument, "no such task alert")
	case errors.Is(err, store.ErrConflict):
		return api.NewError(api.CodeInvalidArgument, "the task alert has not fired")
	}
	return api.NewError(api.CodeStorageError, "task alert: %v", err)
}
