// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/conversation/quoted.go (and quotedDots of
// ui/internal/window/quoted.go): the button under a body whose quoted
// history the daemon cut (message.body with trimQuoted), and which
// messages' history the user revealed in one view.
#pragma once

#include "core/catalog.h"

#include <QSet>
#include <QString>

namespace malachi::reading {

// The face of the button under a trimmed body.
extern const QString quotedDots; // "•••"

// The tooltip and accessible name of the button: `shown` is whether the
// quoted history shows now.
QString quotedTextLabel(bool shown, const Catalog &catalog);

// What the button under a body offers.
enum class QuotedOffer {
    None, // no button
    Show, // the daemon cut the history from the body on display
    Hide, // the whole body shows, is on its way or failed: the way back
};

// The button for a body: `shown` is whether the view asked for the whole
// body, `failed` whether the body on display failed, `trimmed` whether it
// came with quotedTrimmed.
QuotedOffer offerQuoted(bool shown, bool failed, bool trimmed);
// The button's label; "" for None.
QString quotedOfferLabel(QuotedOffer offer, const Catalog &catalog);

// The variant of a body a view asks for when the user revealed its quoted
// history: the whole body, unless the HTML on display has the history
// folded in it, which the view opens in place.
bool quotedVariant(bool folded, bool revealed);

// The messages whose quoted history the user revealed in one view, for
// what that view shows now: another selection forgets them, an update of
// the same one keeps them.
class QuotedReveal {
public:
    void show(const QString &selection);
    void clear();
    bool isRevealed(const QString &messageId) const { return m_revealed.contains(messageId); }
    void set(const QString &messageId, bool on);

private:
    QString m_shown;
    bool m_set = false;
    QSet<QString> m_revealed;
};

} // namespace malachi::reading
