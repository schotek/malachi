// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Board/BoardActions.swift (BoardActions)
// and the hooks MainWindowController+Board.swift's makeBoardActions sets;
// GTK: window/board_actions.go (the win.board-* actions, boardReply,
// remindPopoverFor). What the user can do with a case, in one place for the
// three ways to ask: the detail's bar, its "…" menu and the context menus of
// rows and cards. Done, Remind, Archive, Delete and Unstar go to the board
// controller (Delete after ConfirmTrash, the question Mail's Move to Trash
// asks while confirm-delete is on); Reply and Show in Mail need the mail, so the window installs
// them (OnReply, OnShowInMail, from Integration.Board.cs). Reply on a case
// whose suggested reply the inline editor edits gives that editor the
// keyboard instead (InlineReply, stage 5's BoardReplyEditorHost). The
// invented sample cases (MALACHI_BOARD_SAMPLES) have no message behind
// them: Reply and Show in Mail say Board.Text.Later there. Add to
// Calendar… of a deadline opens New Event filled from it (OnAddToCalendar)
// and its In Calendar leads to the event (OnShowEvent); the samples say
// Board.Text.Later for Add to Calendar… too. The tasks' ways in (GTK
// board_tasks.go; docs/plans/tasks.md U11, U16): Add to Tasks… beside each
// to-do the assistant noted, To Tasks… at the deadline (and Add Deadline to
// Tasks… in the case's menu) open New Task prefilled (OnAddTaskFromItem,
// OnAddTaskFromDue); once a task was made of it, its In Tasks mark shows it
// (OnShowTask). The board's samples without the tasks' say Board.Text.Later.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Controllers;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.Boards;

/// <summary>What the user can do with a case of the board.</summary>
public sealed class BoardActions
{
    /// <summary>The actions over <paramref name="controller"/>; <paramref name="samples"/>: the board runs on the invented samples.</summary>
    public BoardActions(BoardController controller, bool samples)
    {
        ArgumentNullException.ThrowIfNull(controller);
        Controller = controller;
        Samples = samples;
    }

    /// <summary>The board controller.</summary>
    public BoardController Controller { get; }

    /// <summary>The board runs on the invented samples (<c>MALACHI_BOARD_SAMPLES</c>).</summary>
    public bool Samples { get; }

    /// <summary>Reply to the case's newest message (a comment on an issue tracker's account).</summary>
    public Action<Board.Case>? OnReply { get; set; }

    /// <summary>Switch to Mail and show the case's message.</summary>
    public Action<Board.Case>? OnShowInMail { get; set; }

    /// <summary>
    /// Opens New Event filled from the case's deadline (the window links the
    /// event once saved); null offers no Add to Calendar….
    /// </summary>
    public Action<Board.Case>? OnAddToCalendar { get; set; }

    /// <summary>Shows the event made of the case's deadline in Calendar on the deadline's day (In Calendar's link).</summary>
    public Action<CalendarEventId, DateTimeOffset?>? OnShowEvent { get; set; }

    /// <summary>Opens New Task prefilled from the case's to-do (an index into its annotation's Tasks); null offers no Add to Tasks….</summary>
    public Action<Board.Case, int>? OnAddTaskFromItem { get; set; }

    /// <summary>Opens New Task prefilled from the case's deadline; null offers no To Tasks….</summary>
    public Action<Board.Case>? OnAddTaskFromDue { get; set; }

    /// <summary>Shows the task an In Tasks mark names in the Tasks view.</summary>
    public Action<Malachi.Core.Tasks.Tsk.CaseMark>? OnShowTask { get; set; }

    /// <summary>
    /// A new task of the board can be saved and linked (Go
    /// <c>tasksOffered</c>): the daemon's board, or the tasks' samples; else
    /// Add to Tasks… says Board.Text.Later.
    /// </summary>
    public Func<bool>? TasksOffered { get; set; }

    /// <summary>A short message over the page.</summary>
    public Action<string>? OnToast { get; set; }

    /// <summary>Asks before Discard deletes the samples' suggested reply; null asks nothing.</summary>
    public Func<Task<bool>>? ConfirmDiscard { get; set; }

    /// <summary>
    /// Asks before Delete, with the case's subject as the body (while Mail's
    /// Move to Trash asks: the confirm-delete setting); null asks nothing.
    /// </summary>
    public Func<string, Task<bool>>? ConfirmTrash { get; set; }

    /// <summary>Whether a reply in account <paramref name="account"/> is a comment (an issue tracker's account); null: never.</summary>
    public Func<AccountId, bool>? CommentsOn { get; set; }

    /// <summary>
    /// The page's inline reply editor (stage 5, BoardReplyEditorHost): Reply
    /// gives it the keyboard when it edits the case's suggested reply. Null
    /// until then: Reply opens a compose window.
    /// </summary>
    public IBoardInlineReply? InlineReply { get; set; }

    /// <summary>The case as the source has it.</summary>
    public Board.Case? Case(BoardCaseId id) => Controller.Source.Snapshot.FindCase(id);

    // What can be done

    /// <summary>Reply answers in a compose window, or edits the case's suggested reply inline.</summary>
    public bool CanReply(BoardCaseId id) =>
        Case(id) is { } c && (Samples || (c.Reply is not null && OnReply is not null) || InlineReply?.EditsInline(id) == true);

    /// <summary>Unstar is offered (<see cref="Board.CanUnstar"/>).</summary>
    public bool CanUnstar(BoardCaseId id) => Case(id) is { } c && Board.CanUnstar(c);

    /// <summary>
    /// Archive moves the inbox messages where the account can and marks the
    /// case done; without anything to move it only marks it done, which a
    /// done case is already.
    /// </summary>
    public bool CanArchive(BoardCaseId id) => Case(id) is { } c && (c.CanArchive || !c.Visibility.IsDone);

    /// <summary>
    /// Delete moves the case's received messages to the trash where its
    /// account can delete (an issue tracker cannot), also on a done case.
    /// </summary>
    public bool CanDelete(BoardCaseId id)
    {
        if (Case(id) is not { } c)
        {
            return false;
        }
        foreach (var a in Controller.Source.Snapshot.Accounts)
        {
            if (a.Id == c.Account)
            {
                return a.CanDelete;
            }
        }
        return false;
    }

    /// <summary>Show in Mail has a message to show.</summary>
    public bool CanShowInMail(BoardCaseId id) =>
        Case(id) is { } c && (Samples || ((c.Reply is not null || c.LatestMessage is not null) && OnShowInMail is not null));

    /// <summary>
    /// Add to Calendar… for the case's deadline (<see cref="Board.DeadlineOffered"/>:
    /// one that counts, no event of it yet, not done); the samples offer it
    /// and say it is for later.
    /// </summary>
    public bool CanAddToCalendar(BoardCaseId id) =>
        Case(id) is { } c && Board.DeadlineOffered(c, Controller.Source.Snapshot.Annotated) && (Samples || OnAddToCalendar is not null);

    /// <summary>Show in Calendar for the event made of the case's deadline.</summary>
    public bool CanShowDeadlineEvent(BoardCaseId id) =>
        Case(id) is { } c && Board.DeadlineLinked(c, Controller.Source.Snapshot.Annotated) is not null && OnShowEvent is not null;

    /// <summary>The case is snoozed (Back on the Board Now is offered).</summary>
    public bool IsSnoozed(BoardCaseId id) => Case(id)?.Visibility.RemindAt is not null;

    /// <summary>Reply's label: Comment on an issue tracker's account (jira.ReplyLabel).</summary>
    public string ReplyLabel(AccountId account) => Core.IssueTrackers.Jira.ReplyLabel(CommentsOn?.Invoke(account) == true);

    // Doing it

    /// <summary>Done, or Move Back to Board for a done case.</summary>
    public void ToggleDone(BoardCaseId id)
    {
        if (Case(id) is not { } c)
        {
            return;
        }
        if (c.Visibility.IsDone)
        {
            Controller.Reopen(id);
        }
        else
        {
            Controller.MarkDone(id);
        }
    }

    /// <summary>Hides the case until <paramref name="until"/>; null puts a snoozed one back.</summary>
    public void Remind(BoardCaseId id, DateTimeOffset? until) => Controller.Remind(id, until);

    /// <summary>Archive, where it can do anything.</summary>
    public void Archive(BoardCaseId id)
    {
        if (CanArchive(id))
        {
            Controller.Archive(id);
        }
    }

    /// <summary>
    /// Delete (<c>board.trash</c>), after <see cref="ConfirmTrash"/>; what it
    /// did shows with Undo as Archive's.
    /// </summary>
    public void Trash(BoardCaseId id) => _ = TrashAsync(id);

    // Delete once the question is answered; the case may have gone (or its
    // account lost the delete capability) while it was asked.
    private async Task TrashAsync(BoardCaseId id)
    {
        if (!CanDelete(id) || Case(id) is not { } c)
        {
            return;
        }
        if (ConfirmTrash is { } confirm)
        {
            // The case's subject, cleaned as the detail's title (a hostile
            // string, shown as text).
            if (!await confirm(Board.CleanLine(c.Subject, 300)) || !CanDelete(id))
            {
                return;
            }
        }
        Controller.Trash(id);
    }

    /// <summary>Moves the case to <paramref name="state"/> (the state pill's and Move To's items).</summary>
    public void SetState(BoardCaseId id, Board.State state) => Controller.SetState(state, id);

    /// <summary>
    /// With a suggested reply its inline editor takes the keyboard;
    /// otherwise a compose window answers.
    /// </summary>
    public void Reply(BoardCaseId id)
    {
        if (Case(id) is not { } c)
        {
            return;
        }
        if (InlineReply is { } inline && inline.EditsInline(id))
        {
            inline.FocusReply(id);
            return;
        }
        if (Samples || c.Reply is null || OnReply is not { } reply)
        {
            if (Samples)
            {
                OnToast?.Invoke(Board.Text.Later);
            }
            return;
        }
        reply(c);
    }

    /// <summary>Removes the star that keeps the case hot (<c>board.unflag</c>).</summary>
    public void Unstar(BoardCaseId id)
    {
        if (CanUnstar(id))
        {
            Controller.Unflag(id);
        }
    }

    /// <summary>
    /// Drops the samples' suggested reply after the question the compose
    /// window asks before discarding a message (the daemon's board discards
    /// from the inline editor's own Discard).
    /// </summary>
    public async Task DiscardDraftAsync(BoardCaseId id)
    {
        if (ConfirmDiscard is { } confirm && !await confirm())
        {
            return;
        }
        Controller.DiscardDraft(id);
    }

    /// <summary>Show in Mail; the samples have no message to show.</summary>
    public void ShowInMail(BoardCaseId id)
    {
        if (Case(id) is not { } c)
        {
            return;
        }
        if (Samples || OnShowInMail is not { } show || (c.Reply is null && c.LatestMessage is null))
        {
            if (Samples)
            {
                OnToast?.Invoke(Board.Text.Later);
            }
            return;
        }
        show(c);
    }

    /// <summary>Add to Calendar…: New Event filled from the case's deadline. Nothing is created until that window is saved.</summary>
    public void AddToCalendar(BoardCaseId id)
    {
        if (!CanAddToCalendar(id) || Case(id) is not { } c)
        {
            return;
        }
        if (Samples || OnAddToCalendar is not { } add)
        {
            OnToast?.Invoke(Board.Text.Later);
            return;
        }
        add(c);
    }

    /// <summary>Show in Calendar: the event made of the case's deadline.</summary>
    public void ShowDeadlineEvent(BoardCaseId id)
    {
        if (Case(id) is not { } c || Board.DeadlineLinked(c, Controller.Source.Snapshot.Annotated) is not { } calendarEvent)
        {
            return;
        }
        OnShowEvent?.Invoke(calendarEvent, c.Annotation?.Due);
    }

    // Tasks (board_tasks.go)

    // Whether the assistant's notes count (board.get's).
    private bool Annotated => Controller.Source.Snapshot.Annotated;

    /// <summary>The mark of case <paramref name="id"/>'s deadline (Tsk.CaseDueMark).</summary>
    public Malachi.Core.Tasks.Tsk.CaseMark DueTaskMark(BoardCaseId id) =>
        Case(id) is { } c ? Malachi.Core.Tasks.Tsk.CaseDueMark(c, Annotated) : default;

    /// <summary>
    /// For each to-do the detail of case <paramref name="id"/> lists, its
    /// index into the annotation's Tasks and its mark (Go <c>caseTaskMarks</c>);
    /// -1 and the zero mark for a to-do without one.
    /// </summary>
    public IReadOnlyList<(int Item, Malachi.Core.Tasks.Tsk.CaseMark Mark)> TaskMarks(BoardCaseId id, int count)
    {
        var c = Case(id);
        var items = c is null ? null : Board.TaskItems(c, Annotated);
        var marks = new List<(int, Malachi.Core.Tasks.Tsk.CaseMark)>(count);
        for (var i = 0; i < count; i++)
        {
            marks.Add(c is not null && items is not null && i < items.Count
                ? (items[i], Malachi.Core.Tasks.Tsk.CaseItemMark(c, Annotated, items[i]))
                : (-1, default));
        }
        return marks;
    }

    /// <summary>The deadline offers To Tasks… (Add Deadline to Tasks… in the menu).</summary>
    public bool CanAddDueTask(BoardCaseId id) => OnAddTaskFromDue is not null && DueTaskMark(id).Offered;

    /// <summary>To Tasks… of case <paramref name="id"/>'s deadline.</summary>
    public void AddTaskFromDue(BoardCaseId id)
    {
        if (!CanAddDueTask(id) || Case(id) is not { } c)
        {
            return;
        }
        if (TasksOffered?.Invoke() != true)
        {
            OnToast?.Invoke(Board.Text.Later);
            return;
        }
        OnAddTaskFromDue?.Invoke(c);
    }

    /// <summary>Add to Tasks… of case <paramref name="id"/>'s to-do <paramref name="item"/>.</summary>
    public void AddTaskFromItem(BoardCaseId id, int item)
    {
        if (OnAddTaskFromItem is not { } add || Case(id) is not { } c || !Malachi.Core.Tasks.Tsk.CaseItemMark(c, Annotated, item).Offered)
        {
            return;
        }
        if (TasksOffered?.Invoke() != true)
        {
            OnToast?.Invoke(Board.Text.Later);
            return;
        }
        add(c, item);
    }

    /// <summary>A click on an In Tasks mark: the task in the Tasks view.</summary>
    public void ShowTask(Malachi.Core.Tasks.Tsk.CaseMark mark) => OnShowTask?.Invoke(mark);

    // Menus

    /// <summary>
    /// Remind…'s items for case <paramref name="id"/> into
    /// <paramref name="items"/>: the presets for now, the time beside each,
    /// and Back on the Board Now for a snoozed case.
    /// </summary>
    public void FillRemindMenu(IList<MenuFlyoutItemBase> items, BoardCaseId id)
    {
        ArgumentNullException.ThrowIfNull(items);
        items.Clear();
        var n = 0;
        foreach (var preset in Controller.RemindPresets())
        {
            var at = preset.Date;
            var item = BoardMenuItem.Make(preset.Title, () => Remind(id, at), automationId: "BoardRemindPreset" + n++);
            // The time at the trailing edge, as macOS's subtitle and GTK's dim
            // label; spoken as one item ("Later Today, Thu at 18:00").
            item.KeyboardAcceleratorTextOverride = preset.When;
            AutomationProperties.SetName(item, preset.Label);
            items.Add(item);
        }
        if (IsSnoozed(id))
        {
            items.Add(new MenuFlyoutSeparator());
            items.Add(BoardMenuItem.Make(Board.Text.RemindNoMore, () => Remind(id, null), automationId: "BoardRemindNoMore"));
        }
    }

    /// <summary>The four states for the state pill's and Move To's menus, the current one checked.</summary>
    public void FillStateMenu(IList<MenuFlyoutItemBase> items, BoardCaseId id)
    {
        ArgumentNullException.ThrowIfNull(items);
        items.Clear();
        var snapshot = Controller.Source.Snapshot;
        Board.State? current = snapshot.FindCase(id) is { } c ? Board.StateOf(c, snapshot.Annotated) : null;
        foreach (var s in Board.States)
        {
            var state = s;
            items.Add(BoardMenuItem.Radio(
                Board.Text.StateName(state), "BoardState", state == current, () => SetState(id, state), "BoardMoveTo" + state));
        }
    }
}
