// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/assistant/compose_write.go (WriteStrings); macOS sets
// these texts in macos/Sources/MalachiMail/Compose/ComposeAssistantBar.swift
// (setMode, the placeholder) and ComposePane.swift (makeQuoteSection); the
// texts of the redesigned row are those of
// macos/Sources/MalachiCore/Compose/ComposeAssistantPrompt.swift (Strings).

namespace Malachi.Core.Assistants;

/// <summary>
/// The fixed texts of the compose window's assistant bar and of the panel
/// with the prepared original under the editor, for one kind of window
/// (<see cref="Assistant.WriteTexts"/>).
/// </summary>
public sealed record WriteStrings
{
    /// <summary>The placeholder of the bar's field.</summary>
    public required string Instruction { get; init; }

    /// <summary>
    /// The bar's button: Write a Reply, Write an Introduction (a forward) or
    /// Write a Message (a new message, a draft).
    /// </summary>
    public required string Write { get; init; }

    /// <summary>The heading of the panel with the prepared original.</summary>
    public required string Quoted { get; init; }

    /// <summary>The panel's checkbox: Include in Reply, or Include in Forward.</summary>
    public required string Include { get; init; }

    /// <summary>
    /// The field's placeholder where an instruction is needed for a new
    /// message with nothing written.
    /// </summary>
    public required string Required { get; init; }

    /// <summary>The field's placeholder once the message has text: how to change it.</summary>
    public required string Change { get; init; }

    /// <summary>What the row says when a new, empty message was asked for without an instruction.</summary>
    public required string NeedMessage { get; init; }

    /// <summary>What the row says when a change of the text was asked for without an instruction.</summary>
    public required string NeedChange { get; init; }

    /// <summary>What the field shows while the assistant works.</summary>
    public required string Writing { get; init; }
}
