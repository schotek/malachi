// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package syncgroup

import (
	"math"
	"sync"
	"time"
)

// HLC is a hybrid logical clock stamp: wall time in milliseconds, a
// counter for stamps within one millisecond, and the instance. Stamps
// are totally ordered (Compare) and an instance's stamps grow even when
// its clock goes back, so the order of changes does not depend on clocks
// agreeing.
type HLC struct {
	Wall   int64  `json:"w"`
	Count  uint32 `json:"c,omitempty"`
	Device string `json:"d"`
}

// IsZero reports the zero stamp (nothing yet).
func (a HLC) IsZero() bool { return a == HLC{} }

// Compare orders stamps by wall time, counter, then instance.
func (a HLC) Compare(b HLC) int {
	switch {
	case a.Wall != b.Wall:
		return cmp(a.Wall < b.Wall)
	case a.Count != b.Count:
		return cmp(a.Count < b.Count)
	case a.Device != b.Device:
		return cmp(a.Device < b.Device)
	}
	return 0
}

func cmp(less bool) int {
	if less {
		return -1
	}
	return 1
}

// After reports a later than b.
func (a HLC) After(b HLC) bool { return a.Compare(b) > 0 }

// Clock issues an instance's stamps.
type Clock struct {
	mu     sync.Mutex
	device string
	last   HLC
	now    func() time.Time
}

// NewClock is device's clock continuing after last (kept by the caller
// across restarts); now nil is time.Now.
func NewClock(device string, last HLC, now func() time.Time) *Clock {
	if now == nil {
		now = time.Now
	}
	return &Clock{device: device, last: last, now: now}
}

// Now is a new stamp, later than every stamp issued or observed.
func (c *Clock) Now() HLC {
	c.mu.Lock()
	defer c.mu.Unlock()
	wall := c.now().UnixMilli()
	switch {
	case wall > c.last.Wall:
		c.last = HLC{Wall: wall}
	case c.last.Count == math.MaxUint32:
		c.last = HLC{Wall: c.last.Wall + 1}
	default:
		c.last = HLC{Wall: c.last.Wall, Count: c.last.Count + 1}
	}
	c.last.Device = c.device
	return c.last
}

// Observe takes in a stamp of another instance, so the next stamp is
// later. A stamp more than MaxClockSkew ahead of this clock is not
// taken: one instance with a clock years ahead must not drag every
// other along (Op.Validate refuses such ops anyway).
func (c *Clock) Observe(r HLC) {
	c.mu.Lock()
	defer c.mu.Unlock()
	if r.Wall > c.now().Add(MaxClockSkew).UnixMilli() {
		return
	}
	if r.Wall > c.last.Wall || (r.Wall == c.last.Wall && r.Count > c.last.Count) {
		c.last = HLC{Wall: r.Wall, Count: r.Count, Device: c.device}
	}
}

// Last is the newest stamp issued or observed (to keep).
func (c *Clock) Last() HLC {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.last
}
