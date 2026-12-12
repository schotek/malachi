// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of webHeightGovernor of ui/internal/window/conversation_layout.go.
// Swift: macos/Sources/MalachiCore/Model/ConversationLayout.swift
// (WebHeightGovernor).
//
// The web view of a card (or of a chat bubble) follows the height of the
// document it shows. The document reports its height in CSS pixels
// whenever it changes (the view's own script); the view becomes that tall,
// at the page zoom, up to MaxHeight (beyond it the card scrolls inside).
// Content sized by the viewport (100vh, height: 100%) would grow with every
// step the view grows: a report the document made because the view's height
// changed (viewport) that grows it again counts, and after GrowthLimit of
// those in a row the height stays where it is (frozen) until the document,
// the width or the zoom changes. A report is mail's content: NaN, infinite
// and negative heights are refused.
#pragma once

#include <optional>

namespace malachi {
namespace convview {

class WebHeightGovernor {
public:
    // webMaxHeight: the tallest a card's web view gets, in pixels.
    static constexpr double MaxHeight = 4000.0;
    // webGrowthLimit: growths in a row caused by the view's own growth that
    // are accepted before the height is frozen.
    static constexpr int GrowthLimit = 3;

    // A governor at zoom (0 or less, or NaN, is 100 %) with the standard
    // cap and growth limit, or with its own.
    explicit WebHeightGovernor(double zoom = 1, double maxHeight = MaxHeight, int growthLimit = GrowthLimit);

    // The document's height in pixels at the current zoom; none before the
    // first report.
    std::optional<double> content() const;
    // Whether the document fits the view (nothing to scroll inside): the
    // scroll wheel goes to the conversation.
    bool fits() const;
    // A new document, measured from scratch; the view keeps the height it
    // has until the first report.
    void reset();
    // The view's width changed: the document reflows, a frozen height is
    // measured again.
    void widthChanged();
    // Changes the zoom; the height the view should get at once (the last
    // report scaled), none when there is no report or it does not change.
    // A frozen height is measured again.
    std::optional<double> setZoom(double zoom);
    // Takes the document's height of css pixels; viewport says the report
    // followed a change of the view's height alone. The height the view
    // should get, none to keep the one it has.
    std::optional<double> report(double css, bool viewport);

    // The height the view was given; none before the first.
    std::optional<double> applied() const;
    bool frozen() const { return m_frozen; }
    double zoom() const { return m_zoom; }

private:
    std::optional<double> apply();

    double m_maxHeight;
    int m_growthLimit;
    std::optional<double> m_css;
    double m_zoom = 1;
    std::optional<double> m_applied;
    bool m_frozen = false;
    int m_streak = 0;
};

} // namespace convview
} // namespace malachi
