// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/Transport/LineFramer.swift.
//
// Splits a byte stream into newline-delimited frames, the daemon's framing
// (docs/api.md §1: one JSON object per line, terminated by "\n", no
// Content-Length). A trailing "\r" is dropped, empty lines are skipped, and
// a line longer than the daemon's own cap is refused instead of buffered
// without bound.
#pragma once

#include <QByteArray>
#include <QList>

namespace malachi {

class LineFramer {
public:
    // The daemon's server-side cap (internal/rpc maxLineBytes).
    static constexpr qsizetype DefaultMaxLine = 32 << 20;

    explicit LineFramer(qsizetype maxLine = DefaultMaxLine) : m_maxLine(maxLine) {}

    // Appends a chunk and adds every line it completes to *lines, without
    // the terminator. False when a line, complete or not, is longer than
    // the cap: the buffer is dropped then, *lines holds the lines before
    // it, and the stream cannot be used any more.
    bool append(const QByteArray &chunk, QList<QByteArray> *lines);

    // Bytes waiting for their newline.
    qsizetype pendingBytes() const { return m_buffer.size(); }
    qsizetype maxLine() const { return m_maxLine; }

    void clear();

private:
    QByteArray m_buffer;
    qsizetype m_scanned = 0; // leading bytes of the buffer known to hold no newline
    qsizetype m_maxLine;
};

} // namespace malachi
