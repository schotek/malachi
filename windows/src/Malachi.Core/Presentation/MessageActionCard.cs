// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the rules of macos/Sources/MalachiMail/Windows/MessageActionCard.swift
// (compactWidth, apply's stretch, layout's compact), which macOS keeps in
// the view. No GTK counterpart yet (macOS first).
//
// The card under the message of a message window: Archive and Move to Trash
// at its start; the Assistant's menu, Forward, Reply All and Reply at its
// end. An action the account does not have is not there
// (ActionFlags.Unsupported); with neither Archive nor Trash (an issue) the
// card hugs its buttons at the end of the header's column instead of
// reaching its start; in a narrow window Forward and Reply All are their
// icons alone.

using Malachi.Core.Model;

namespace Malachi.Core.Presentation;

/// <summary>The layout rules of the action card of a message window.</summary>
public static class MessageActionCard
{
    /// <summary>compactWidth: under this width Forward and Reply All are their icons alone.</summary>
    public const double CompactWidth = 600;

    /// <summary>Whether a card of <paramref name="width"/> shows Forward and Reply All without their labels.</summary>
    public static bool Compact(double width) => width < CompactWidth;

    /// <summary>Whether the account of <paramref name="flags"/> offers <paramref name="kind"/> at all.</summary>
    public static bool Offers(ActionFlags flags, MessageActionKind kind) => (flags.Unsupported & kind) == 0;

    /// <summary>
    /// Whether the card hugs its buttons at the column's end: the message
    /// has neither Archive nor Move to Trash, so nothing stands at the
    /// card's start.
    /// </summary>
    public static bool Hugs(ActionFlags flags) =>
        !Offers(flags, MessageActionKind.Archive) && !Offers(flags, MessageActionKind.Trash);
}
