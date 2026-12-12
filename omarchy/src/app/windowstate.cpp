// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/windowstate.h"

void WindowState::setMode(int mode) {
    if (mode < 0 || mode > 2 || mode == m_mode)
        return;
    m_mode = mode;
    emit modeChanged();
}

void WindowState::setFilter(int filter) {
    if (filter < 0 || filter > 2 || filter == m_filter)
        return;
    m_filter = filter;
    emit filterChanged();
}
