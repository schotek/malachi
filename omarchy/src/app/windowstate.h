// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>

// What the main window switches between: its mode and the message list's
// filter. Values out of range are ignored.
class WindowState : public QObject {
    Q_OBJECT
    // 0 Mail, 1 Board, 2 Calendar: the three modes of the main window.
    Q_PROPERTY(int mode READ mode NOTIFY modeChanged)
    // 0 All, 1 Unread, 2 Flagged: the message list's filter.
    Q_PROPERTY(int filter READ filter NOTIFY filterChanged)

public:
    explicit WindowState(QObject *parent = nullptr) : QObject(parent) {}

    int mode() const { return m_mode; }
    int filter() const { return m_filter; }
    Q_INVOKABLE void setMode(int mode);
    Q_INVOKABLE void setFilter(int filter);

signals:
    void modeChanged();
    void filterChanged();

private:
    int m_mode = 0;
    int m_filter = 0;
};
