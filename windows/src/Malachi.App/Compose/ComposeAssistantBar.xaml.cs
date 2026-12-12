// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Compose/ComposeAssistantBar.swift
// (onRequest, onCancel, onApply, onQuick, quickButton, setProvider, setMode,
// setHasText, focusInstruction, show, render, pulse, goClicked, tryAgain,
// request, cancel, replace, ComposeAssistantSkeleton); no GTK counterpart
// yet. The assistant's row of the compose window's action card: a field for
// an instruction between the Assistant button and the arrow that sends it,
// and over them the preview of what the assistant wrote. Generated text is
// previewed and goes into the editor only by an explicit Replace. The
// window wires it (ComposeWindow.Write.cs, ComposeWindow.Rewrite.cs) and
// renders its ComposeWriteController's state through Show. The rules (what
// the field asks for, whether an empty one is refused, what a stop, a
// failure and Try Again do) are Core's ComposeAssistantRow; this view draws
// that state and reports the clicks.
//
// Windows differences: TextBox.TextChanged also comes for the row's own
// changes of the field, after the setter returned, so typing is what
// differs from the state's text; the mnemonic of Discard is stripped, as
// the rewrite's Discard is.

using System;
using Malachi.App.Resources;
using Malachi.Core.Assistants;
using Malachi.Core.I18n;
using Malachi.Core.Presentation;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using WinUIKey = Windows.System.VirtualKey;

namespace Malachi.App.Compose;

/// <summary>The assistant's row of a compose window's action card (ComposeAssistantBar).</summary>
public sealed partial class ComposeAssistantBar : UserControl
{
    private readonly ComposeAssistantRow row = new();

    // The storyboard of the working state runs.
    private bool pulsing;

    /// <summary>A row for a new message, naming Claude, with nothing asked.</summary>
    public ComposeAssistantBar()
    {
        InitializeComponent();
        var assistant = Assistant.Texts().Assistant;
        ToolTipService.SetToolTip(QuickButton, assistant);
        AutomationProperties.SetName(QuickButton, assistant);
        // compose/write.go: assistant.ComposeTexts(tr).Replace.
        var replace = Assistant.ComposeTexts().Replace;
        ReplaceButton.Content = replace;
        AutomationProperties.SetName(ReplaceButton, replace);
        var retry = Assistant.PanelTexts().TryAgain;
        RetryButton.Content = retry;
        AutomationProperties.SetName(RetryButton, retry);
        var discard = Mnemonic.Strip(L10n.T("_Discard"));
        DiscardButton.Content = discard;
        AutomationProperties.SetName(DiscardButton, discard);
        SetProvider(Assistant.ClaudeBrand);
        Render();
    }

    /// <summary>The arrow, Enter in the field or Try Again, with the instruction to send (onRequest).</summary>
    public event EventHandler<string>? WriteRequested;

    /// <summary>Stop or Discard (onCancel); the row has cleared itself.</summary>
    public event EventHandler? CancelRequested;

    /// <summary>Replace with the finished answer (onApply); the row has cleared itself.</summary>
    public event EventHandler<string>? ApplyRequested;

    /// <summary>The Assistant button at the start of the row (onQuick).</summary>
    public event EventHandler? QuickRequested;

    /// <summary>The Assistant button (the rewrite's flyout points at it).</summary>
    public FrameworkElement QuickAnchor => QuickButton;

    /// <summary>Whether the assistant works for the row.</summary>
    public bool IsRunning => row.Running;

    /// <summary>
    /// setProvider(brand:): names the provider in effect beside the field,
    /// a brand or the name of an AI provider account; its tooltip is the
    /// title the bar used to carry (WriteBarTitleFor).
    /// </summary>
    public void SetProvider(string brand)
    {
        ArgumentNullException.ThrowIfNull(brand);
        Brand.Text = brand;
        ToolTipService.SetToolTip(Brand, Assistant.WriteBarTitleFor(brand));
    }

    /// <summary>setMode: the kind of window the row writes for.</summary>
    public void SetMode(AssistantWriteMode mode)
    {
        row.Mode = mode;
        Render();
    }

    /// <summary>setHasText: whether the message has text of the user's own; the field then asks how to change it.</summary>
    public void SetHasText(bool on)
    {
        if (row.SetHasText(on))
        {
            Render();
        }
    }

    /// <summary>focusInstruction: the keyboard to the field.</summary>
    public void FocusInstruction() => Instruction.Focus(FocusState.Programmatic);

    /// <summary>
    /// show: the answer so far (<paramref name="running"/>) or the finished
    /// one in the preview, <paramref name="failure"/> in the line under the
    /// field. While running the field says that the assistant is writing
    /// and the arrow is Stop; the buttons come with the finished text; a
    /// run that ended without one puts the instruction back.
    /// </summary>
    public void Show(string text, bool running, string failure = "")
    {
        ArgumentNullException.ThrowIfNull(text);
        ArgumentNullException.ThrowIfNull(failure);
        row.Show(text, running, failure);
        Render();
    }

    // render: the state as the row shows it.
    private void Render()
    {
        if (!string.Equals(Instruction.Text, row.Instruction, StringComparison.Ordinal))
        {
            Instruction.Text = row.Instruction;
        }
        var placeholder = row.Placeholder;
        Instruction.PlaceholderText = placeholder;
        AutomationProperties.SetName(Instruction, placeholder);
        Instruction.IsEnabled = row.InstructionEnabled;
        ToolTipService.SetToolTip(Instruction, row.InstructionToolTip);

        var go = row.GoLabel;
        ToolTipService.SetToolTip(GoButton, go);
        AutomationProperties.SetName(GoButton, go);
        GoGlyph.Glyph = Icons.Glyph(row.GoStops ? "media-playback-stop" : "go-up");
        var style = (Style)Resources[row.GoDimmed ? "GoPlainStyle" : "GoAccentStyle"];
        if (!ReferenceEquals(GoButton.Style, style))
        {
            GoButton.Style = style;
        }

        PreviewArea.Visibility = row.PreviewOpen ? Visibility.Visible : Visibility.Collapsed;
        Skeleton.Visibility = row.PreviewWaiting ? Visibility.Visible : Visibility.Collapsed;
        if (!string.Equals(Preview.Text, row.Preview, StringComparison.Ordinal))
        {
            Preview.Text = row.Preview;
            if (row.Running && row.Preview.Length > 0)
            {
                // The text as it comes: its end stays in view.
                Preview.Select(row.Preview.Length, 0);
            }
        }
        Preview.Visibility = row.PreviewOpen && !row.PreviewWaiting ? Visibility.Visible : Visibility.Collapsed;
        ResultButtons.Visibility = row.ResultShown ? Visibility.Visible : Visibility.Collapsed;
        ErrorText.Text = row.Hint;
        ErrorText.Visibility = row.Hint.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        SetPulse(row.Running);
    }

    // pulse: the Assistant button's glyph and the placeholder's lines
    // breathe while the assistant works.
    private void SetPulse(bool on)
    {
        if (on == pulsing)
        {
            return;
        }
        pulsing = on;
        if (on)
        {
            Pulse.Begin();
        }
        else
        {
            Pulse.Stop();
        }
    }

    // Typing in the field (not the row's own change of it).
    private void OnInstructionTextChanged(object sender, TextChangedEventArgs e)
    {
        if (string.Equals(Instruction.Text, row.Instruction, StringComparison.Ordinal))
        {
            return;
        }
        row.InstructionChanged(Instruction.Text);
        Render();
    }

    // The field's Enter sends the instruction (the macOS field's action).
    // Read on its way down, as the link entry of the formatting bar reads
    // it: the TextBox takes Enter before its KeyDown is raised.
    private void OnInstructionKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key != WinUIKey.Enter)
        {
            return;
        }
        e.Handled = true;
        Request();
    }

    // goClicked: the arrow, or Stop while the assistant works.
    private void OnGoClick(object sender, RoutedEventArgs e)
    {
        if (row.GoStops)
        {
            Cancel();
        }
        else
        {
            Request();
        }
    }

    // request: an instruction that is needed and missing is said under the
    // field, and the field takes the keyboard.
    private void Request()
    {
        if (row.Running)
        {
            return;
        }
        var instruction = row.Request();
        Render();
        if (instruction is null)
        {
            FocusInstruction();
            return;
        }
        WriteRequested?.Invoke(this, instruction);
    }

    // tryAgain: the same instruction once more.
    private void OnRetryClick(object sender, RoutedEventArgs e)
    {
        if (row.Retry() is { } instruction)
        {
            WriteRequested?.Invoke(this, instruction);
        }
    }

    private void OnQuickClick(object sender, RoutedEventArgs e) => QuickRequested?.Invoke(this, EventArgs.Empty);

    private void OnDiscardClick(object sender, RoutedEventArgs e) => Cancel();

    // cancel: Stop or Discard.
    private void Cancel()
    {
        CancelRequested?.Invoke(this, EventArgs.Empty);
        row.Dismiss();
        Render();
    }

    // replace: the finished answer to the editor.
    private void OnReplaceClick(object sender, RoutedEventArgs e)
    {
        if (row.Replace() is not { } answer)
        {
            return;
        }
        Render();
        ApplyRequested?.Invoke(this, answer);
    }
}
