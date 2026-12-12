// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the rules of macos/Sources/MalachiMail/Compose/ComposeAssistantBar.swift
// (setMode, setHasText, show, needsInstruction, render, request, tryAgain,
// hideHint, cancel, replace), which macOS keeps in the view; the texts are
// ComposeAssistantPrompt.swift's (Assistant.WriteTexts). No GTK counterpart
// yet (macOS first).
//
// The assistant's row of the compose window's action card: a field for an
// instruction between the Assistant button and the arrow that sends it, and
// over them the preview of what the assistant wrote. What the field asks
// for follows the message: with nothing written it writes the message (the
// instruction is needed for a new message, optional for a reply or a
// forward, which have the original to work from); with text written it
// changes that text, and the instruction is needed. An instruction that is
// needed and missing is said in a line under the field, not by a dead
// button. While the assistant works the field says so, the arrow is Stop
// and the preview is open from the start; Replace, Try Again and Discard
// come with the finished text; a run that was stopped or failed puts the
// instruction back into the field. This class holds that state; the view
// (ComposeAssistantBar.xaml) only draws it and reports the clicks.

using System;
using Malachi.Core.Assistants;

namespace Malachi.Core.Presentation;

/// <summary>The state of the assistant's row of a compose window (macOS ComposeAssistantBar).</summary>
public sealed class ComposeAssistantRow
{
    /// <summary>A row for a window of <paramref name="mode"/>, with nothing written and nothing asked.</summary>
    public ComposeAssistantRow(AssistantWriteMode mode = AssistantWriteMode.New)
    {
        Mode = mode;
    }

    /// <summary>setMode: the kind of window the row writes for.</summary>
    public AssistantWriteMode Mode { get; set; }

    /// <summary>Whether the message has text of the user's own: the field then asks how to change it.</summary>
    public bool HasText { get; private set; }

    /// <summary>Whether the assistant works.</summary>
    public bool Running { get; private set; }

    /// <summary>What the field holds; the view shows it after every call and reports typing through <see cref="InstructionChanged"/>.</summary>
    public string Instruction { get; private set; } = "";

    /// <summary>The instruction of the request that runs or ran last (Try Again).</summary>
    public string LastInstruction { get; private set; } = "";

    /// <summary>The preview's text: the answer so far while running, the finished answer afterwards.</summary>
    public string Preview { get; private set; } = "";

    /// <summary>The finished answer Replace puts into the editor ("" while running or without one).</summary>
    public string Answer { get; private set; } = "";

    /// <summary>The line under the field: what is missing, or why the assistant failed ("" for none).</summary>
    public string Hint { get; private set; } = "";

    /// <summary>needsInstruction: whether an empty field is refused as things are.</summary>
    public bool NeedsInstruction => HasText || Mode is AssistantWriteMode.New or AssistantWriteMode.Edit;

    /// <summary>The field's placeholder (and its name): what it asks for, or that the assistant is writing.</summary>
    public string Placeholder
    {
        get
        {
            var t = Assistant.WriteTexts(Mode);
            if (Running)
            {
                return t.Writing;
            }
            if (HasText)
            {
                return t.Change;
            }
            return NeedsInstruction ? t.Required : t.Instruction;
        }
    }

    /// <summary>The field takes typing (not while the assistant works).</summary>
    public bool InstructionEnabled => !Running;

    /// <summary>The field's tooltip: the instruction under way while the field shows that the assistant is writing.</summary>
    public string? InstructionToolTip => Running && LastInstruction.Length > 0 ? LastInstruction : null;

    /// <summary>The arrow is Stop.</summary>
    public bool GoStops => Running;

    /// <summary>The arrow's name and tooltip: Stop, or what the row writes.</summary>
    public string GoLabel => Running ? Assistant.PanelTexts().Stop : Assistant.WriteTexts(Mode).Write;

    /// <summary>The arrow is dim: pressing it would only ask for the missing instruction.</summary>
    public bool GoDimmed => !Running && NeedsInstruction && Instruction.Trim().Length == 0;

    /// <summary>The preview area is open: from the start of a run, and with an answer.</summary>
    public bool PreviewOpen => Running || Preview.Length > 0;

    /// <summary>The preview has no text yet: the placeholder until the first text arrives.</summary>
    public bool PreviewWaiting => Running && Preview.Length == 0;

    /// <summary>Replace, Try Again and Discard: only with the finished text.</summary>
    public bool ResultShown => !Running && Answer.Length > 0;

    /// <summary>
    /// setHasText: whether the editor holds text of the user's own. A change
    /// takes back the line that said what was missing. True when it changed.
    /// </summary>
    public bool SetHasText(bool on)
    {
        if (HasText == on)
        {
            return false;
        }
        HasText = on;
        HideHint();
        return true;
    }

    /// <summary>The user typed in the field: its text, and the line under it goes.</summary>
    public void InstructionChanged(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        if (Running)
        {
            // The field is disabled; its own change to "" is not typing.
            return;
        }
        Instruction = text;
        HideHint();
    }

    /// <summary>
    /// request: the arrow, or Enter in the field. The instruction to send,
    /// trimmed ("" where none is needed); null when nothing is sent: while
    /// the assistant works, or when the instruction is needed and missing,
    /// which <see cref="Hint"/> then says.
    /// </summary>
    public string? Request()
    {
        if (Running)
        {
            return null;
        }
        var text = Instruction.Trim();
        if (text.Length == 0 && NeedsInstruction)
        {
            var t = Assistant.WriteTexts(Mode);
            Hint = HasText ? t.NeedChange : t.NeedMessage;
            return null;
        }
        LastInstruction = text;
        return text;
    }

    /// <summary>tryAgain: the same instruction once more; null while the assistant works.</summary>
    public string? Retry() => Running ? null : LastInstruction;

    /// <summary>
    /// show: what the request's state shows. A run that starts empties the
    /// field (it then says that the assistant is writing); a run that ends
    /// without text, stopped or failed, puts the instruction back to be
    /// changed; <paramref name="failure"/> is the line under the field.
    /// </summary>
    public void Show(string text, bool running, string failure = "")
    {
        ArgumentNullException.ThrowIfNull(text);
        ArgumentNullException.ThrowIfNull(failure);
        var wasRunning = Running;
        Running = running;
        if (running && !wasRunning)
        {
            Instruction = "";
        }
        else if (!running && wasRunning && text.Length == 0)
        {
            Instruction = LastInstruction;
        }
        Answer = running ? "" : text;
        Preview = text;
        Hint = failure;
    }

    /// <summary>cancel: Stop or Discard; the row shows nothing (a stopped run's instruction is back in the field).</summary>
    public void Dismiss() => Show("", running: false);

    /// <summary>
    /// replace: the finished answer for the editor, and the row is clear,
    /// its field empty; null without a finished answer.
    /// </summary>
    public string? Replace()
    {
        if (Answer.Length == 0)
        {
            return null;
        }
        var answer = Answer;
        Instruction = "";
        Show("", running: false);
        return answer;
    }

    // hideHint: the line under the field goes with the next edit, unless
    // the assistant works or an answer stands.
    private void HideHint()
    {
        if (!Running && Answer.Length == 0)
        {
            Hint = "";
        }
    }
}
