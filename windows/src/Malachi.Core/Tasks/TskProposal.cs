// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/proposal.go (ProposalCard, ProposalItemView,
// ProposalEdit, ProposalExpired, ShowInTasks, ProposalCardOf, proposalItem,
// proposalError, ProposalListsOf, FromProposalItem); no Swift counterpart
// yet. Its model is Calendars/CalendarProposal.cs (Cal.ProposalCardOf).
//
// The card of tasks the assistant proposed (U17, W4; docs/api.md §4.18):
// what the assistant panel shows for a propose_task result, from the
// daemon's proposal (assistant.taskProposalGet, TaskProposalStore), never
// from the model's words. It lists every task with its due date and the
// quote the date comes from, lets the user choose the list, and says per
// task whether it was added. Nothing is created before Add (or Save in the
// editor that Edit… opens).
//
// Windows: Go's (Form, bool) of FromProposalItem is a Form or null; the
// card's records compare their lists by content (SameAs), as
// Cal.ProposalCard does.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>ProposalCard: the whole card.</summary>
    public sealed record ProposalCard
    {
        /// <summary>Heads the card.</summary>
        public string Title { get; init; } = "";

        /// <summary>The assistant's sentence of what this is ("" none).</summary>
        public string Note { get; init; } = "";

        /// <summary>Heads the list popup ("List:").</summary>
        public string ListLabel { get; init; } = "";

        /// <summary>The tasks.</summary>
        public IReadOnlyList<ProposalItemView> Items { get; init; } = [];

        /// <summary>The primary button's title ("Add to Tasks", "Add 2 Tasks").</summary>
        public string Add { get; init; } = "";

        /// <summary>An open item and nothing being added.</summary>
        public bool CanAdd { get; init; }

        /// <summary>The other button.</summary>
        public string Dismiss { get; init; } = "";

        /// <summary>As <see cref="CanAdd"/>.</summary>
        public bool CanDismiss { get; init; }

        /// <summary>Tasks are being added.</summary>
        public bool Busy { get; init; }

        /// <summary>The line of a card with nothing open, "" while something is open.</summary>
        public string Status { get; init; } = "";

        /// <summary>The button of a card with an added task ("" none).</summary>
        public string ShowInTasks { get; init; } = "";

        /// <summary>Whether both show the same (the items compared in order).</summary>
        public bool SameAs(ProposalCard? other) =>
            other is not null && (this with { Items = [] }) == (other with { Items = [] }) && Items.SequenceEqual(other.Items);
    }

    /// <summary>ProposalItemView: one task of the card.</summary>
    public sealed record ProposalItemView
    {
        /// <summary>The item's index in the proposal (Edit…).</summary>
        public int Index { get; init; }

        /// <summary>The title, cleaned.</summary>
        public string Title { get; init; } = "";

        /// <summary>The due date ("Fri 18 Dec"), "" none.</summary>
        public string Due { get; init; } = "";

        /// <summary>The sentence the date comes from, quoted ("" none), shown with the date.</summary>
        public string Quote { get; init; } = "";

        /// <summary>"High importance" for an important task, "" otherwise.</summary>
        public string Importance { get; init; } = "";

        /// <summary>The item's line after the user acted, "" while pending.</summary>
        public string State { get; init; } = "";

        /// <summary><see cref="State"/> is an error.</summary>
        public bool Failed { get; init; }

        /// <summary>Edit… is offered (the item is open and nothing is being added).</summary>
        public bool CanEdit { get; init; }

        /// <summary>The added task.</summary>
        public TaskId? TaskId { get; init; }
    }

    /// <summary>ProposalEdit: an item's Edit… (the event card's msgid).</summary>
    public static string ProposalEdit => Cal.ProposalEdit;

    /// <summary>ProposalExpired: the card of a proposal the daemon no longer has (the event card's sentence).</summary>
    public static string ProposalExpired => Cal.ProposalExpired;

    /// <summary>ShowInTasks: the card's button to the first task added: the Tasks view with it selected.</summary>
    public static string ShowInTasks =>
        // TRANSLATORS: a button on the card of tasks the assistant proposed,
        // once one was added: shows it in the Calendar's Tasks view.
        L10n.T("Show in Tasks");

    /// <summary>ProposalCardOf: the card of <paramref name="p"/>; now and env give the due dates.</summary>
    public static ProposalCard ProposalCardOf(TaskProposal p, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(p);
        ArgumentNullException.ThrowIfNull(env);
        int open = 0, added = 0, edited = 0;
        var busy = false;
        var items = new List<ProposalItemView>();
        for (var i = 0; i < p.Items.Count; i++)
        {
            var it = p.Items[i];
            switch (it.State.Value)
            {
                case EventProposalItemState.Pending or EventProposalItemState.Failed:
                    open++;
                    break;
                case EventProposalItemState.Creating:
                    busy = true;
                    break;
                case EventProposalItemState.Created:
                    added++;
                    break;
                case EventProposalItemState.Edited:
                    edited++;
                    break;
            }
            items.Add(ProposalItem(i, it, now, env));
        }
        var status = "";
        if (open == 0 && !busy)
        {
            status = added > 0
                // TRANSLATORS: the card of tasks the assistant proposed, when the
                // user added them.
                ? L10n.T("Added to your tasks.")
                : edited > 0
                    // TRANSLATORS: the card of tasks the assistant proposed, when the
                    // user created them in the New Task window instead.
                    ? L10n.T("Created in the task editor.")
                    : L10n.T("Dismissed.");
        }
        return new ProposalCard
        {
            // TRANSLATORS: the title of a card in the assistant panel: tasks the
            // assistant proposes; the user adds them with the button below.
            Title = L10n.T("The assistant suggests adding to your tasks:"),
            Note = Board.CleanLine(p.Note, API.Limits.MaxTaskProposalNote * 4),
            // TRANSLATORS: the label of the task list popup on the card of tasks
            // the assistant proposed.
            ListLabel = L10n.T("List:"),
            Dismiss = L10n.T("Dismiss"),
            Items = [.. items.Select(v => v with { CanEdit = v.CanEdit && !busy })],
            Busy = busy,
            CanAdd = open > 0 && !busy,
            CanDismiss = open > 0 && !busy,
            Add = open <= 1
                // TRANSLATORS: the button of the card of tasks the assistant
                // proposed, when one task is left to add.
                ? L10n.T("Add to Tasks")
                // TRANSLATORS: the button of the card of tasks the assistant
                // proposed: %d tasks are left to add.
                : L10n.N("Add %d Task", "Add %d Tasks", open, open),
            Status = status,
            ShowInTasks = added > 0 ? ShowInTasks : "",
        };
    }

    private static ProposalItemView ProposalItem(int i, TaskProposalItem it, DateTimeOffset now, Cal.Env env)
    {
        var t = it.Task;
        var due = DueText(t.Due, now, env);
        var quote = Board.CleanLine(it.Quote, 1024);
        var (state, canEdit, failed) = it.State.Value switch
        {
            EventProposalItemState.Pending => ("", true, false),
            EventProposalItemState.Creating => (L10n.T("Adding…"), false, false),
            EventProposalItemState.Created => (L10n.T("Added"), false, false),
            // TRANSLATORS: a task the assistant proposed, after the user created
            // it in the New Task window.
            EventProposalItemState.Edited => (L10n.T("Created in the task editor"), false, false),
            EventProposalItemState.Dismissed => (L10n.T("Dismissed"), false, false),
            EventProposalItemState.Failed => (L10n.T("Not added: %s", ProposalError(it.Error)), true, true),
            _ => ("", false, false),
        };
        return new ProposalItemView
        {
            Index = i,
            TaskId = it.TaskId,
            Title = t.Title is null ? "" : Board.CleanLine(t.Title, API.Limits.MaxTaskTitleBytes),
            Due = due,
            Quote = quote.Length > 0 && due.Length > 0 ? Board.Text.Quoted(quote) : "",
            Importance = t.Importance?.Value == TaskImportance.High ? ImportanceTitle(TaskImportance.High) : "",
            State = state,
            CanEdit = canEdit,
            Failed = failed,
        };
    }

    // proposalError: why an item was not added, in the user's words.
    private static string ProposalError(EventProposalError? e) =>
        (e is null ? null : ErrorText(new RpcError { Code = e.Code }))
        // TRANSLATORS: why a task the assistant proposed was not added, when
        // there is no more specific reason.
        ?? L10n.T("The task list refused it.");

    /// <summary>ProposalListsOf: the lists the card's popup offers: the writable lists, with <paramref name="chosen"/> kept first when it is not among them (yet).</summary>
    public static IReadOnlyList<TaskList> ProposalListsOf(IReadOnlyList<TaskList>? lists, TaskListId? chosen)
    {
        var output = WritableLists(lists);
        if (chosen is not { Value.Length: > 0 } c || output.Any(l => l.Id == c))
        {
            return output;
        }
        return [new TaskList { Id = c, Kind = new TaskListKind(""), Name = c.Value }, .. output];
    }

    /// <summary>
    /// FromProposalItem: New Task for item <paramref name="index"/> of
    /// <paramref name="p"/> (the card's Edit…): its title, notes, due date,
    /// reminder and importance, in <paramref name="list"/> (the card's
    /// choice), linked to the message the assistant named. Null when p has
    /// no such item.
    /// </summary>
    public static Form? FromProposalItem(TaskProposal p, int index, TaskListId list, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(p);
        if (index < 0 || index >= p.Items.Count)
        {
            return null;
        }
        var it = p.Items[index];
        var t = new TaskItem
        {
            Id = new TaskId(""),
            ListId = list,
            Title = it.Task.Title ?? "",
            Notes = it.Task.Notes,
            Due = it.Task.Due is { Date.Value.Length: > 0 } d ? d : null,
            RemindAt = it.Task.Reminder?.At,
            Importance = it.Task.Importance ?? new TaskImportance(""),
        };
        var f = FormOf(t, now, env) with { ListId = list };
        if (it.Message is { MessageId.Value.Length: > 0 } m)
        {
            // The message's subject is not in the proposal: the quote names
            // it, else the chip's word.
            var q = Board.CleanLine(it.Quote, API.Limits.MaxTaskLinkSubjectBytes);
            f = f with { Message = m, MessageSubject = q.Length > 0 ? Board.Text.Quoted(q) : ChipText(ChipKind.Message) };
        }
        return f;
    }
}
