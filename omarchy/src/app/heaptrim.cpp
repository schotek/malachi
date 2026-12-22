// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/heaptrim.h"

#include <QEvent>
#include <QPlatformSurfaceEvent>
#include <QWindow>

#include <malloc.h>

void tuneHeap() {
    // Setting the mmap threshold also turns its dynamic rise off.
    mallopt(M_MMAP_THRESHOLD, 256 * 1024);
    mallopt(M_TRIM_THRESHOLD, 1024 * 1024);
}

HeapTrim::HeapTrim(std::function<void()> trim, int delayMs, QObject *parent)
    : QObject(parent), trim_(trim ? std::move(trim) : std::function<void()>([] { malloc_trim(0); })) {
    timer_.setSingleShot(true);
    timer_.setInterval(delayMs);
    connect(&timer_, &QTimer::timeout, this, [this] { trim_(); });
}

bool HeapTrim::eventFilter(QObject *watched, QEvent *event) {
    const QEvent::Type type = event->type();
    if ((type == QEvent::Hide || type == QEvent::PlatformSurface) && watched->isWindowType()) {
        const bool closing = type == QEvent::Hide
                             || static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType()
                                    == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed;
        if (closing)
            timer_.start();
    }
    return QObject::eventFilter(watched, event);
}
