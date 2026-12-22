// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Compose/ComposePane.swift (wireEditor,
// wireToolbar, focusEditor); GTK: ui/internal/compose/pane.go (NewPane's
// editor callbacks: OnState, OnChanged, OnDropFiles, OnReady, OnCrashed;
// wireToolbar) and pane_layout.go (wireSizedEditor). The compose pane's
// side of the editor of docs/windows-port.md §6.5: Ready and Changed go to
// the draft controller (EditorLoaded, the Windows baseline of the flush echo
// and, for the board, the editor's own rendering of the loaded draft, the
// window's own text from the quick-reply bar marked as an edit; and
// EditorChanged), the formatting at the caret to the bar, the bridge's
// Escape to the host (EscapePressed: the window's close request) and its
// Ctrl+K to the link popover, dropped files to attachment.import, the
// sized editor's height to the inline layout, and a failed page to the
// toast and a reload of the last text (the view reloads a text once;
// ComposeWebView). The WebView2 is marked as the editor for the window's
// keys and named for Narrator, again whenever a failed browser process gave
// the view a new one. Plain text that looks like Markdown, pasted into the
// page, goes to the draft controller (PasteMarkdown: draft.markdown) and
// comes back to the page as the daemon's sanitised HTML, or as the text it
// was; a comment is no different. Every report of the page also tells the
// assistant's row of the window layout whether the message has text
// (ComposeAssistantBar.SetHasText, macOS noteOwnText).

using Malachi.App.Commands;
using Malachi.Core.Compose;
using Malachi.Core.I18n;
using Malachi.Core.Presentation;
using Microsoft.UI.Xaml.Automation;

namespace Malachi.App.Compose;

/// <summary>The editor of a compose pane.</summary>
public sealed partial class ComposePane
{
    private void WireEditor()
    {
        EditorSlot.Child = editor;
        MarkEditor();
        editor.CoreWebViewInitialized += (_, _) => MarkEditor();
        editor.Channel.Ready += (_, _) => OnEditorReady();
        editor.Channel.Changed += (_, _) =>
        {
            NoteOwnText();
            draft.EditorChanged();
        };
        editor.Channel.StateChanged += (_, st) => FormatBar.ApplyState(FormatBarState.From(st));
        editor.Channel.KeyPressed += (_, key) => OnEditorKey(key);
        editor.Channel.PasteRequested += (_, paste) => draft.PasteMarkdown(paste.Text, html => editor.Pasted(paste.Id, html));
        editor.Channel.PasteImageRequested += (_, _) => PasteImage();
        editor.Channel.SizeReported += (_, css) => OnEditorHeight(css);
        editor.FilesDropped += (_, paths) =>
        {
            // A comment has no attachments: what is dropped is refused.
            if (!IsComment)
            {
                attachments.AttachFiles(paths);
            }
        };
        editor.Crashed += (_, _) => OnEditorCrashed();
    }

    // compose.go wireToolbar: the bar's commands go to the page.
    private void WireToolbar()
    {
        FormatBar.Exec = (command, argument) => editor.Exec(command, argument);
        FormatBar.FocusEditor = FocusEditor;
        FormatBar.InsertImageRequested = InsertImage;
    }

    // The keys of the window pass the page's own (KeyboardRouting.IsEditor);
    // the name is what Narrator reads for the page.
    private void MarkEditor()
    {
        KeyboardRouting.SetIsEditor(editor.Web, true);
        // Windows-only string: GTK and macOS give the editor no name.
        AutomationProperties.SetName(editor.Web, "Message body");
        AutomationProperties.SetAutomationId(editor.Web, "ComposeEditor");
    }

    // OnReady: the flush echo's baseline (Windows; the board's editorReady)
    // and, for a window that started with the user's own text
    // (ComposeParams.OwnHtml, the chat's quick-reply bar), that text marked
    // as an edit (pane.go editorLoaded, Swift editorLoaded(ownText:)); for a
    // reply or a forward the caret at the start of the body (compose.go).
    private void OnEditorReady()
    {
        draft.EditorLoaded(HasOwnText);
        NoteOwnText();
        if (parameters.Kind is not (ComposeKind.New or ComposeKind.Edit))
        {
            editor.FocusStart();
        }
    }

    // noteOwnText: the assistant's row asks for a message or for a change
    // of what is written, by whether the editor holds text (what its page
    // last reported: every input, and the flush that follows Ready).
    private void NoteOwnText() => AssistantBarView.SetHasText(HasBodyText);

    /// <summary>Whether the editor holds text of the user's own (white space is none).</summary>
    public bool HasBodyText => editor.Text.Trim().Length > 0;

    // The bridge's keys (BridgeMessage.Key): Escape goes to the host (the
    // window's Escape), Ctrl+K is Insert Link.
    private void OnEditorKey(string key)
    {
        switch (key)
        {
            case "escape":
                if (!PopupOpen)
                {
                    EscapePressed?.Invoke(this, System.EventArgs.Empty);
                }
                break;
            case "link":
                ShowLinkFlyout();
                break;
        }
    }

    // OnCrashed: the page died, or its document could not be loaded; the
    // last text comes back.
    private void OnEditorCrashed()
    {
        if (Gone)
        {
            return;
        }
        Toast(L10n.T("The editor crashed; your last text was restored"));
        editor.Load(editor.Html);
    }
}
