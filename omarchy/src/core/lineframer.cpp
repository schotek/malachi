// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/lineframer.h"

namespace malachi {

bool LineFramer::append(const QByteArray &chunk, QList<QByteArray> *lines) {
    m_buffer.append(chunk);
    qsizetype start = 0;
    for (;;) {
        const qsizetype nl = m_buffer.indexOf('\n', start + m_scanned);
        if (nl < 0)
            break;
        qsizetype length = nl - start;
        if (length > m_maxLine) {
            clear();
            return false;
        }
        if (length > 0 && m_buffer.at(nl - 1) == '\r')
            --length;
        if (length > 0 && lines)
            lines->append(m_buffer.mid(start, length));
        start = nl + 1;
        m_scanned = 0;
    }
    if (start > 0)
        m_buffer.remove(0, start);
    m_scanned = m_buffer.size();
    if (m_buffer.size() > m_maxLine) {
        clear();
        return false;
    }
    return true;
}

void LineFramer::clear() {
    m_buffer.clear();
    m_scanned = 0;
}

} // namespace malachi
