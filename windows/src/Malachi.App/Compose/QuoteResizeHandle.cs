// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Compose/ComposePane.swift
// (QuoteResizeHandle: resetCursorRects); no GTK counterpart yet. The
// hairline over the quoted original of a compose window, as a handle: a
// strip taller than the line it draws, with the cursor that says it can be
// dragged up and down. The pane hears its pointer events and decides
// (ComposePane.Quote.cs); this class exists because a cursor is set only
// from inside an element (UIElement.ProtectedCursor).

using Microsoft.UI.Input;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.Compose;

/// <summary>The hairline over a compose window's quoted original, with the cursor of a handle.</summary>
public sealed partial class QuoteResizeHandle : Grid
{
    /// <summary>A handle with the north-south sizing cursor.</summary>
    public QuoteResizeHandle()
    {
        ProtectedCursor = InputSystemCursor.Create(InputSystemCursorShape.SizeNorthSouth);
    }
}
