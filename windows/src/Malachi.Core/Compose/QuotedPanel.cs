// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the rules of macos/Sources/MalachiMail/Compose/ComposePane.swift
// (makeQuoteSection's heading, quoteMinimum, quoteShare, editorLeast,
// applyQuoteHeight, renderQuoteIncluded), which macOS keeps in the view. No
// GTK counterpart yet (macOS first).
//
// The panel with the prepared original under the editor of a compose
// window: its row says who wrote the original (the attribution line
// without its colon; "Quoted Message" only when there is none), and,
// unfolded, the original is as tall as its document up to a share of the
// pane, or as tall as the user dragged its hairline. Either way it takes
// its height from the editor only: the editor keeps its least, so the
// window never grows from it and nothing under it is pushed out.

using System;

namespace Malachi.Core.Compose;

/// <summary>The heading and the height of a compose window's quoted original.</summary>
public static class QuotedPanel
{
    /// <summary>quoteMinimum: the least height of the unfolded original.</summary>
    public const double Minimum = 48;

    /// <summary>quoteShare: the share of the pane's height the unfolded original takes on its own.</summary>
    public const double Share = 0.4;

    /// <summary>editorLeast: the least height the original leaves the editor.</summary>
    public const double EditorLeast = 100;

    /// <summary>renderQuoteIncluded: the opacity of an original the message leaves out.</summary>
    public const double ExcludedOpacity = 0.4;

    /// <summary>renderQuoteIncluded: the opacity of the row's heading while the original is left out.</summary>
    public const double ExcludedHeadingOpacity = 0.55;

    /// <summary>
    /// The row's text: <paramref name="attribution"/> (who wrote the
    /// original and when) without the white space around it and without
    /// its closing colon; <paramref name="fallback"/> ("Quoted Message")
    /// when there is none. One line: a forward's attribution is a block of
    /// header lines under a ruled title, and the heading is that title
    /// without its rule (the block stays in the original). Mail data: shown
    /// as plain text.
    /// </summary>
    public static string Heading(string attribution, string fallback)
    {
        ArgumentNullException.ThrowIfNull(attribution);
        ArgumentNullException.ThrowIfNull(fallback);
        var who = attribution.Trim();
        var end = who.AsSpan().IndexOfAny('\r', '\n');
        if (end >= 0)
        {
            who = who[..end];
        }
        who = who.Trim().Trim('-').Trim();
        if (who.EndsWith(':'))
        {
            who = who[..^1].TrimEnd();
        }
        return who.Length == 0 ? fallback : who;
    }

    /// <summary>
    /// applyQuoteHeight: the height of the unfolded original.
    /// <paramref name="content"/> is its document's height (null until it
    /// reported one), <paramref name="user"/> the height the user dragged it
    /// to (null: the window's own choice), <paramref name="pane"/> the
    /// pane's height and <paramref name="shared"/> what the editor and the
    /// original have between them. Without the user's choice it is as tall
    /// as its document, at least <see cref="Minimum"/> and at most
    /// <see cref="Share"/> of the pane; the user's choice is taken as it is.
    /// Both yield to the editor's <see cref="EditorLeast"/>, though never
    /// below <see cref="Minimum"/>. A measure that is no number counts as
    /// none.
    /// </summary>
    public static double Height(double? content, double? user, double pane, double shared)
    {
        var most = Math.Max(Minimum, Finite(shared) - EditorLeast);
        if (user is { } dragged && double.IsFinite(dragged))
        {
            return Math.Min(Math.Max(dragged, Minimum), most);
        }
        var cap = Math.Max(Minimum, Finite(pane) * Share);
        var own = content is { } c && double.IsFinite(c) ? c : Minimum;
        return Math.Min(Math.Min(Math.Max(own, Minimum), cap), most);
    }

    private static double Finite(double v) => double.IsFinite(v) && v > 0 ? v : 0;
}
