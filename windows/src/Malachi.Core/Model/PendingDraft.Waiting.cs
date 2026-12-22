// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/pendingdraft/waiting.go (WaitingSubjectRunes,
// WaitingText, WaitingTooltip, WaitingOpens, waitingSubject). No macOS
// counterpart yet.
//
// The drafts an assistant left for the user (draft.list with assistant,
// docs/api.md §4.5: saved by the MCP bridge, not opened since) are a hint in
// the main window's status bar, in every mode: one names its subject and a
// click opens it in the compose window, several are counted and a click
// shows the Drafts folder of the newest one's account. WaitingOpens's
// results are WaitingOpen; .NET has no Bidi_Control property, whose
// characters are all of the category Cf, dropped anyway.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;
using Malachi.Core.Api;
using Malachi.Core.I18n;

namespace Malachi.Core.Model;

/// <content>The status bar's hint of the drafts an assistant left.</content>
public static partial class PendingDraft
{
    /// <summary>pendingdraft.WaitingSubjectRunes: caps the subject the hint names.</summary>
    public const int WaitingSubjectRunes = 60;

    /// <summary>
    /// pendingdraft.WaitingText: the hint for the drafts (newest first, as
    /// the daemon lists them); "" when there are none.
    /// </summary>
    public static string WaitingText(IReadOnlyList<Draft> drafts)
    {
        ArgumentNullException.ThrowIfNull(drafts);
        switch (drafts.Count)
        {
            case 0:
                return "";
            case 1:
                return WaitingSubject(drafts[0].Subject) is { Length: > 0 } subject
                    ? L10n.T("A draft from the assistant is waiting: %s", subject)
                    : L10n.T("A draft from the assistant is waiting");
            default:
                return L10n.N("%d draft from the assistant is waiting", "%d drafts from the assistant are waiting", drafts.Count);
        }
    }

    /// <summary>pendingdraft.WaitingTooltip: what a click on the hint does.</summary>
    public static string WaitingTooltip(IReadOnlyList<Draft> drafts)
    {
        ArgumentNullException.ThrowIfNull(drafts);
        return drafts.Count == 1 ? L10n.T("Open Draft") : L10n.T("Show the Drafts Folder");
    }

    /// <summary>
    /// pendingdraft.WaitingOpens: what a click on the hint does; null when
    /// there are no drafts.
    /// </summary>
    public static WaitingOpen? WaitingOpens(IReadOnlyList<Draft> drafts)
    {
        ArgumentNullException.ThrowIfNull(drafts);
        return drafts.Count == 0 ? null : new WaitingOpen(drafts[0].AccountId, drafts.Count == 1 ? drafts[0] : null);
    }

    /// <summary>
    /// pendingdraft.waitingSubject: a draft's subject for the hint: one line
    /// without control and direction characters, at most
    /// <see cref="WaitingSubjectRunes"/> runes (an ellipsis says that it was
    /// cut). Public for the tests.
    /// </summary>
    public static string WaitingSubject(string subject)
    {
        ArgumentNullException.ThrowIfNull(subject);
        var b = new StringBuilder();
        var n = 0;
        var space = false;
        foreach (var r in subject.EnumerateRunes())
        {
            if (Rune.IsWhiteSpace(r))
            {
                space = b.Length > 0;
                continue;
            }
            if (Rune.IsControl(r) || Rune.GetUnicodeCategory(r) == UnicodeCategory.Format)
            {
                continue;
            }
            if (n >= WaitingSubjectRunes)
            {
                return b.ToString().TrimEnd(' ') + "…";
            }
            if (space)
            {
                b.Append(' ');
                n++;
                space = false;
            }
            b.Append(r.ToString());
            n++;
        }
        return b.ToString();
    }
}
