// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/keys.go (TypeToSearch, KeyAction, Key, Keys,
// KeyLabel, KeyContext, KeyFor, matches, KeyHint, KeyHints) and menu.go
// (MenuAction, MenuItem, RowMenu, KeyTitle, OpenRows, OpenTasks,
// HeaderSubtitle, ListBadge); no Swift counterpart yet.
//
// The Tasks view's keys as data (W1): single keys work only outside text
// fields and never search by typing (type-to-search is off in the view, so
// n, e, d and m stay keys); the view's own key is Ctrl+Shift+5 beside the
// calendar's Ctrl+Shift+1–4, with Cal.Press's modifier rules. A row's
// context menu and the view's header line share the keys' titles.
//
// Windows: Go's (KeyAction, bool) of KeyFor is a KeyAction?; a press from a
// KeyDown is PressFromVirtualKey (Cal.Press.FromVirtualKey with the space
// bar, which the calendar has no key for).

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>TypeToSearch: whether typing in the Tasks view starts a search: no.</summary>
    public const bool TypeToSearch = false;

    /// <summary>KeyAction: what a key of the Tasks view does.</summary>
    public enum KeyAction
    {
        /// <summary>Shows the Tasks view (Ctrl+Shift+5, Calendar mode).</summary>
        TasksView,

        /// <summary>Opens New Task (n).</summary>
        New,

        /// <summary>Checks or unchecks the selected task (Space).</summary>
        Toggle,

        /// <summary>Opens the selected task's detail (Return).</summary>
        Detail,

        /// <summary>Opens the editor of the selected task (e).</summary>
        Edit,

        /// <summary>Opens the editor at the selected task's Due field (d).</summary>
        Due,

        /// <summary>Deletes the selected task after its question (Delete).</summary>
        Delete,

        /// <summary>Shows the selected task's message in Mail (m).</summary>
        ShowInMail,

        /// <summary>Moves to the previous row (↑ k).</summary>
        SelectPrevious,

        /// <summary>Moves to the next row (↓ j).</summary>
        SelectNext,

        /// <summary>Closes the detail, else leaves the quick-add field.</summary>
        Escape,
    }

    /// <summary>Key: a shortcut of the Tasks view.</summary>
    public sealed record Key
    {
        /// <summary>What it does.</summary>
        public required KeyAction Action { get; init; }

        /// <summary>The key, lower case, or '\0' with <see cref="Special"/>.</summary>
        public char Rune { get; init; }

        /// <summary>A key without a character.</summary>
        public Cal.Special Special { get; init; }

        /// <summary>With the primary modifier (Ctrl).</summary>
        public bool Primary { get; init; }

        /// <summary>With Control (⌃ on macOS, Shift on Windows).</summary>
        public bool Control { get; init; }

        /// <summary>Not while the keyboard is in a text field.</summary>
        public bool OutsideText { get; init; }

        /// <summary>Needs a selected task.</summary>
        public bool Selection { get; init; }

        /// <summary>The shortcuts window's text.</summary>
        public string Title { get; init; } = "";

        /// <summary>The key bar's short text ("Space done"), "" none.</summary>
        public string Hint { get; init; } = "";
    }

    /// <summary>Keys: the Tasks view's shortcuts in the shortcuts window's order.</summary>
    public static IReadOnlyList<Key> Keys()
    {
        // TRANSLATORS: the key bar under the Tasks view (W1) names a key and
        // then what it does in one or two words, e.g. "n new", "Space done".
        var previous = L10n.T("Select Previous Task");
        var next = L10n.T("Select Next Task");
        return
        [
            new() { Action = KeyAction.New, Rune = 'n', OutsideText = true, Title = NewTask, Hint = L10n.C("key hint", "new") },
            new() { Action = KeyAction.Toggle, Rune = ' ', OutsideText = true, Selection = true, Title = L10n.T("Mark Task Done or Not Done"), Hint = L10n.C("key hint", "done") },
            new() { Action = KeyAction.Detail, Special = Cal.Special.Return, OutsideText = true, Selection = true, Title = L10n.T("Show Task Details"), Hint = L10n.C("key hint", "detail") },
            new() { Action = KeyAction.Edit, Rune = 'e', OutsideText = true, Selection = true, Title = EditTask, Hint = L10n.C("key hint", "edit") },
            new() { Action = KeyAction.Due, Rune = 'd', OutsideText = true, Selection = true, Title = L10n.T("Change Due Date"), Hint = L10n.C("key hint", "due date") },
            new() { Action = KeyAction.Delete, Special = Cal.Special.Delete, OutsideText = true, Selection = true, Title = L10n.T("Delete Task"), Hint = L10n.C("key hint", "delete") },
            new() { Action = KeyAction.ShowInMail, Rune = 'm', OutsideText = true, Selection = true, Title = ShowInMail, Hint = L10n.C("key hint", "in Mail") },
            new() { Action = KeyAction.TasksView, Rune = '5', Primary = true, Control = true, Title = ViewTitle, Hint = L10n.C("key hint", "this view") },
            new() { Action = KeyAction.SelectPrevious, Special = Cal.Special.Up, OutsideText = true, Title = previous },
            new() { Action = KeyAction.SelectPrevious, Rune = 'k', OutsideText = true, Title = previous },
            new() { Action = KeyAction.SelectNext, Special = Cal.Special.Down, OutsideText = true, Title = next },
            new() { Action = KeyAction.SelectNext, Rune = 'j', OutsideText = true, Title = next },
            new() { Action = KeyAction.Escape, Special = Cal.Special.Escape },
        ];
    }

    /// <summary>KeyLabel: the key bar's name of a key: the letter, "Space", "Enter", "Delete", "Ctrl+Shift+5".</summary>
    public static string KeyLabel(Key k)
    {
        ArgumentNullException.ThrowIfNull(k);
        if (k.Rune == ' ')
        {
            // TRANSLATORS: the space bar's name in the Tasks view's key bar.
            return L10n.C("key", "Space");
        }
        return k.Special switch
        {
            // TRANSLATORS: the Return key's name in the Tasks view's key bar.
            Cal.Special.Return => L10n.C("key", "Enter"),
            // TRANSLATORS: the Delete key's name in the Tasks view's key bar.
            Cal.Special.Delete => L10n.C("key", "Delete"),
            Cal.Special.Escape => "Esc",
            _ when k.Primary && k.Control => "Ctrl+Shift+" + k.Rune,
            _ => k.Rune.ToString(),
        };
    }

    /// <summary>KeyContext: the state a key acts in.</summary>
    /// <param name="InTasks">The Tasks view is shown (else only <see cref="KeyAction.TasksView"/> works, in Calendar mode).</param>
    /// <param name="InCalendar">The main window is in Calendar mode.</param>
    /// <param name="InText">The keyboard is in a text field.</param>
    /// <param name="Selected">A task is selected.</param>
    public readonly record struct KeyContext(bool InTasks = false, bool InCalendar = false, bool InText = false, bool Selected = false);

    /// <summary>KeyFor: the action of a press in <paramref name="ctx"/>; null when the key is not the Tasks view's there.</summary>
    public static KeyAction? KeyFor(Cal.Press p, KeyContext ctx)
    {
        var r = p.Rune;
        if (r is >= 'A' and <= 'Z')
        {
            return null;
        }
        foreach (var k in Keys())
        {
            if (!Matches(p, k, r))
            {
                continue;
            }
            if (k.Action == KeyAction.TasksView)
            {
                return ctx.InCalendar ? k.Action : null;
            }
            if (!ctx.InTasks || (k.OutsideText && ctx.InText) || (k.Selection && !ctx.Selected))
            {
                return null;
            }
            return k.Action;
        }
        return null;
    }

    // matches: Cal.Press's rule: on Linux and Windows Shift stands for
    // Control; a single key takes no modifier.
    private static bool Matches(Cal.Press p, Key k, char r)
    {
        if (k.Rune != r || k.Special != p.Special || k.Primary != p.Primary)
        {
            return false;
        }
        if (p.ShiftModifier)
        {
            return !p.Alt && !p.Control && k.Control == p.Shift;
        }
        return !p.Shift && !p.Alt && k.Control == p.Control;
    }

    /// <summary>
    /// The press of a Windows KeyDown (Windows-only): Cal.Press.FromVirtualKey,
    /// with the space bar (VK_SPACE) as the rune ' ' the Tasks view's
    /// Space is.
    /// </summary>
    public static Cal.Press PressFromVirtualKey(int virtualKey, bool ctrl, bool shift, bool alt)
    {
        var p = Cal.Press.FromVirtualKey(virtualKey, ctrl, shift, alt);
        return virtualKey == 0x20 ? p with { Rune = ' ' } : p;
    }

    /// <summary>KeyHint: one hint of the key bar, "key what".</summary>
    /// <param name="Key">The key's label.</param>
    /// <param name="Text">What it does.</param>
    public readonly record struct KeyHint(string Key, string Text);

    /// <summary>KeyHints: the key bar's hints.</summary>
    public static IReadOnlyList<KeyHint> KeyHints() =>
        [.. Keys().Where(k => k.Hint.Length > 0).Select(k => new KeyHint(KeyLabel(k), k.Hint))];

    // ------------------------------------------------------------------
    // A row's menu and the header (menu.go)
    // ------------------------------------------------------------------

    /// <summary>MenuAction: what an item of a row's menu does, in the menu's order.</summary>
    public enum MenuAction
    {
        /// <summary>Done (checked on a done task).</summary>
        Toggle,

        /// <summary>Edit Task.</summary>
        Edit,

        /// <summary>Show in Mail.</summary>
        ShowInMail,

        /// <summary>Delete Task, in its own group.</summary>
        Delete,
    }

    /// <summary>MenuItem: an item of a row's context menu.</summary>
    /// <param name="Action">What it does.</param>
    /// <param name="Label">Its label.</param>
    /// <param name="Enabled">It works.</param>
    /// <param name="Section">A group starts here.</param>
    /// <param name="Checked">The task is done (Done shows a check mark).</param>
    public readonly record struct MenuItem(MenuAction Action, string Label, bool Enabled, bool Section = false, bool Checked = false);

    /// <summary>
    /// RowMenu: a row's context menu: Done (checked on a done task), Edit
    /// Task, Show in Mail, and Delete Task in its own group; each enabled as
    /// its key works.
    /// </summary>
    public static IReadOnlyList<MenuItem> RowMenu(Row r)
    {
        ArgumentNullException.ThrowIfNull(r);
        var t = r.Task;
        return
        [
            new(MenuAction.Toggle, MarkDone, r.CanToggle, Checked: r.Checked && !r.Cancelled),
            new(MenuAction.Edit, EditTask, CanEdit(t)),
            new(MenuAction.ShowInMail, ShowInMail, t.Link?.MessageId is { Value.Length: > 0 }),
            new(MenuAction.Delete, KeyTitle(KeyAction.Delete), CanDelete(t), Section: true),
        ];
    }

    /// <summary>KeyTitle: the shortcuts window's title of action <paramref name="a"/> ("" when no key does it).</summary>
    public static string KeyTitle(KeyAction a) => Keys().FirstOrDefault(k => k.Action == a)?.Title ?? "";

    /// <summary>OpenRows: counts the rows of the sections that are not done or cancelled.</summary>
    public static int OpenRows(IEnumerable<Section> sections) => sections.SelectMany(s => s.Rows).Count(r => !r.Checked);

    /// <summary>OpenTasks: counts the tasks that are not closed.</summary>
    public static int OpenTasks(IEnumerable<TaskItem> ts) => ts.Count(t => !IsClosed(t));

    /// <summary>HeaderSubtitle: the line under the Tasks view's name in the window's bar, "Today · 4 tasks".</summary>
    public static string HeaderSubtitle(string scope, int open) => Cal.Text.Dot(scope, TaskCount(open));

    /// <summary>
    /// ListBadge: the badge of a row that says which list the task is of:
    /// the list's name where the view mixes lists (a smart group, or the
    /// search's results with <paramref name="searching"/>), "" in a single
    /// list, whose heading says it already.
    /// </summary>
    public static string ListBadge(Row r, Scope s, bool searching)
    {
        ArgumentNullException.ThrowIfNull(r);
        if (!searching && IsList(s))
        {
            return "";
        }
        return r.ListName;
    }
}
