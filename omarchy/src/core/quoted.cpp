// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/quoted.h"

namespace malachi::reading {

const QString quotedDots = QStringLiteral("•••");

QString quotedTextLabel(bool shown, const Catalog &catalog) {
    return shown ? catalog.t(QStringLiteral("Hide Quoted Text")) : catalog.t(QStringLiteral("Show Quoted Text"));
}

QuotedOffer offerQuoted(bool shown, bool failed, bool trimmed) {
    if (shown)
        return QuotedOffer::Hide;
    if (!failed && trimmed)
        return QuotedOffer::Show;
    return QuotedOffer::None;
}

QString quotedOfferLabel(QuotedOffer offer, const Catalog &catalog) {
    if (offer == QuotedOffer::None)
        return QString();
    return quotedTextLabel(offer == QuotedOffer::Hide, catalog);
}

bool quotedVariant(bool folded, bool revealed) {
    return revealed && !folded;
}

void QuotedReveal::show(const QString &selection) {
    if (!m_set || selection != m_shown) {
        m_shown = selection;
        m_set = true;
        m_revealed.clear();
    }
}

void QuotedReveal::clear() {
    m_shown.clear();
    m_set = false;
    m_revealed.clear();
}

void QuotedReveal::set(const QString &messageId, bool on) {
    if (messageId.isEmpty())
        return;
    if (on)
        m_revealed.insert(messageId);
    else
        m_revealed.remove(messageId);
}

} // namespace malachi::reading
