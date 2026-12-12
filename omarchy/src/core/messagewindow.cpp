// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/messagewindow.h"

#include <algorithm>

namespace malachi {
namespace messagewindow {

QSize openSize(const Settings &settings, const QSize &available) {
    QSize size(std::max(settings.messageWindowWidth(), Settings::MessageWindowMinWidth),
               std::max(settings.messageWindowHeight(), Settings::MessageWindowMinHeight));
    if (available.width() > 0)
        size.setWidth(std::min(size.width(), available.width()));
    if (available.height() > 0)
        size.setHeight(std::min(size.height(), available.height()));
    return size;
}

bool remember(Settings &settings, const QSize &size, bool normal) {
    if (!normal)
        return false;
    settings.setMessageWindowWidth(std::max(size.width(), Settings::MessageWindowMinWidth));
    settings.setMessageWindowHeight(std::max(size.height(), Settings::MessageWindowMinHeight));
    return true;
}

bool fitsBody(int px, int room) {
    return px >= 0 && room > 0 && px <= room;
}

} // namespace messagewindow
} // namespace malachi
