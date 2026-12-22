// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The C library's heap gives memory back to the system (README.md, "Memory").
//
// glibc's malloc serves a large block (a frame of the window, a glyph
// cache's texture, a picture of the browser engine, all megabytes) from
// its own mmap only until the first such block is freed: from then on its
// dynamic threshold rises and later blocks land in the heap and in the
// arenas of the threads, which keep the freed space as their own. A window
// that opened and closed once (Preferences, a message) leaves its peak
// there for the rest of the run. tuneHeap() fixes the thresholds before
// anything allocates much; HeapTrim hands back what a closed window left,
// a moment after it closed.

#include <QObject>
#include <QTimer>

#include <functional>

// Large blocks always in their own mmap and a heap that shrinks once its
// free top passes a megabyte. Called first in main(), before the
// application object and the browser engine exist.
void tuneHeap();

// Installed as an event filter on the application: a window hidden or
// losing its surface (closed, deleted) starts the timer, and when it
// fires the free memory of every arena is returned (malloc_trim). Closing
// several windows in a row trims once, after the last; the delay lets the
// window's views and items go first (they are let go over several ticks,
// app/webgate.h).
class HeapTrim : public QObject {
    Q_OBJECT
public:
    static constexpr int DelayMs = 3000;

    // trim: what returns the memory; malloc_trim(0) when empty (tests
    // count instead).
    explicit HeapTrim(std::function<void()> trim = {}, int delayMs = DelayMs, QObject *parent = nullptr);

    bool pending() const { return timer_.isActive(); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    std::function<void()> trim_;
    QTimer timer_;
};
