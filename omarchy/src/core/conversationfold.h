// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/conversation/fold.go (Foldable, DefaultFolds, Folds,
// FoldAll, FoldAllOffer). Swift:
// macos/Sources/MalachiCore/Model/ConversationFold.swift.
//
// Every message card of the conversation folds to its header and a
// preview of its text and opens again: its arrow, a click on the preview,
// or the one button above the conversation that folds or opens them all. A
// folded card holds no web view and asks for no body. Events and the row
// of older messages are no cards and do not fold. Each card starts as
// defaultFolds says; what the user chose for a card (Folds) holds until
// another conversation is shown.
#pragma once

#include "core/catalog.h"
#include "core/conversation.h"

#include <QHash>
#include <QList>
#include <QString>

namespace malachi {
namespace conversation {

// Whether each card is folded, by message id.
using FoldState = QHash<QString, bool>;

// An item that folds: a message card with an id.
bool foldable(const Item &it);

// How each foldable card of items starts, by message id, true for folded.
// opening is the card that opened the conversation (empty for none). A
// sent card starts folded; the opening card starts folded while another
// card that is not a sent card follows it; every other card starts open.
// Should that leave every card folded, the newest opens.
FoldState defaultFolds(const QList<Item> &items, const QString &opening);

// The fold state of the cards of the conversation on show: the user's
// choices over defaultFolds.
class Folds {
public:
    // Called whenever the pane shows conversation thread: the choices for
    // another conversation are forgotten, those for this one kept.
    void show(const QString &thread);
    // Records the user's fold (true) or unfold of card id.
    void set(const QString &id, bool folded);
    // Records folded for every foldable card of items.
    void setAll(const QList<Item> &items, bool folded);
    // Whether each foldable card of items is folded: the user's choice,
    // else the default.
    FoldState state(const QList<Item> &items, const QString &opening) const;
    // The conversation the choices are for.
    QString thread() const { return m_thread; }

private:
    QString m_thread;
    QHash<QString, bool> m_chosen;
};

// What the button above the conversation offers.
enum class FoldAll {
    None,     // no button (fewer than two cards fold)
    Collapse, // folds every card ("Collapse All")
    Expand,   // opens every card ("Expand All")
};

// The button for the fold state of the cards.
FoldAll foldAllOffer(const FoldState &state);
// What the offer sets every card to: true for Collapse.
bool foldAllFolded(FoldAll a);
// The button's text; empty for None.
QString foldAllLabel(FoldAll a, const Catalog &tr);

} // namespace conversation
} // namespace malachi
