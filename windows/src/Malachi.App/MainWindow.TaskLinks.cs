// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/tasks_links.go (setupCreateTask,
// refreshCreateTask, canCreateTask, createTaskFromSelection,
// createTaskFromMessage, withTaskLists, revealCaseTask) and the window's
// half of board_tasks.go (tasksOffered, addTaskFromDue, addTaskFromItem);
// the Omarchy client's gobridge/tasks_links.go and board_tasks.go are the
// reference of the behaviour; no Swift counterpart yet.
//
// The tasks' ways in from Mail and the Board (docs/plans/tasks.md T5,
// U11, U15, U16, W4; wave 2 of the Windows UI): Create Task… for one
// message, in the message list's context menu (ContextMenu.ItemId.CreateTask)
// and in More Actions of the main window (MessageCommandBar), opens New Task
// prefilled by Tsk.FromMessage; a case's Add to Tasks… (a to-do the
// assistant noted) and To Tasks… (its deadline, also the case menu's Add
// Deadline to Tasks…) open it prefilled by Tsk.FromCaseItem and
// Tsk.FromCaseDue, and the editor links the case (board.linkTask) after
// Save (TaskEditorController). Nothing is stored before Save. The message
// window has no Create Task… (as GTK); a click on a case's In Tasks mark
// shows the task in the Tasks view (RevealCaseTask).

using System;
using System.Collections.Generic;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Controllers;
using Malachi.Core.Model;
using Malachi.Core.Tasks;

namespace Malachi.App;

/// <summary>The main window's ways into the tasks.</summary>
public sealed partial class MainWindow
{
    // The latest WithTaskLists waiting for the lists, and the token that
    // follows the source meanwhile (Go taskLinks).
    private Action<IReadOnlyList<TaskList>>? pendingTaskLists;
    private BoardObserverToken? taskListsToken;

    // AttachPanes's part: the list's context menu and More Actions.
    private void AttachTaskLinks()
    {
        ListPane.CreateTask = m => CreateTaskFromMessage(new MessageRef { AccountId = m.AccountId, MessageId = m.Id }, m.Subject);
        MessageCommands.CreateTaskOffered = () => list is { } l && CanCreateTask(l, l.SelectedRows);
        MessageCommands.CreateTaskRequested += (_, _) => CreateTaskFromSelection();
    }

    // canCreateTask: one row (a conversation's stands for its newest folder
    // member) outside the outbox and the drafts, not an issue's event.
    private static bool CanCreateTask(ListController l, IReadOnlyList<ListRow> rows)
    {
        if (rows.Count != 1)
        {
            return false;
        }
        var m = rows[0].Message;
        return Tsk.OffersFromMessage(m, l.Mailbox.Model.InOutbox(m), l.Mailbox.Model.InDrafts(m));
    }

    // win.create-task: More Actions' item.
    private void CreateTaskFromSelection()
    {
        if (list is not { } l || !CanCreateTask(l, l.SelectedRows))
        {
            return;
        }
        var m = l.SelectedRows[0].Message;
        CreateTaskFromMessage(new MessageRef { AccountId = m.AccountId, MessageId = m.Id }, m.Subject);
    }

    /// <summary>
    /// New Task for <paramref name="reference"/>: the subject as the title,
    /// selected, and the message a removable link.
    /// </summary>
    internal void CreateTaskFromMessage(MessageRef reference, string? subject)
    {
        if (reference.AccountId.Value is not { Length: > 0 } || reference.MessageId.Value is not { Length: > 0 })
        {
            return;
        }
        WithTaskLists(lists => OpenTaskEditor(new TaskEditorRequest(null, Tsk.FromMessage(subject, reference, lists))));
    }

    /// <summary>
    /// New Task in every mode (Ctrl+Shift+T; macOS TasksPageController
    /// newTask(inTasks:)): over the Tasks view the form of its scope, as +
    /// and n; elsewhere an empty one in the default list, without a date
    /// from a scope the user does not see.
    /// </summary>
    private void NewTask()
    {
        var inTasks = tasksShown;
        WithTaskLists(lists =>
        {
            if (inTasks && TasksView.Controller is { } c)
            {
                c.NewTask();
                return;
            }
            OpenTaskEditor(new TaskEditorRequest(null, Tsk.NewForm(Tsk.ListForAccount(lists, null))));
        });
    }

    /// <summary>
    /// Runs <paramref name="run"/> with the task lists once the source has
    /// read them (at once when it has, or failed to: the editor then says
    /// what is missing); a second call while they load replaces the first,
    /// so the editor opens once.
    /// </summary>
    internal void WithTaskLists(Action<IReadOnlyList<TaskList>> run)
    {
        ArgumentNullException.ThrowIfNull(run);
        var source = state.TaskSource;
        if (source.Snapshot.Phase != Core.Calendars.Cal.Phase.Loading)
        {
            pendingTaskLists = null;
            run(source.Snapshot.Lists);
            return;
        }
        pendingTaskLists = run;
        if (taskListsToken is not null)
        {
            return;
        }
        taskListsToken = source.Observe(_ =>
        {
            var snap = source.Snapshot;
            if (snap.Phase == Core.Calendars.Cal.Phase.Loading)
            {
                return;
            }
            taskListsToken?.Cancel();
            taskListsToken = null;
            if (pendingTaskLists is { } waiting)
            {
                pendingTaskLists = null;
                waiting(snap.Lists);
            }
        });
    }

    /// <summary>
    /// A click on a case's In Tasks mark: the Tasks view with the task
    /// selected, in the Open group (the Done group for a done one), where it
    /// is listed whatever its list and due date.
    /// </summary>
    internal void RevealCaseTask(Tsk.CaseMark mark)
    {
        if (mark.Task is not { Value.Length: > 0 } task)
        {
            return;
        }
        RevealTasks(Tsk.GroupScope(new TaskGroup(mark.Done ? TaskGroup.Done : TaskGroup.Open)), task);
    }

    /// <summary>
    /// To Tasks… of case <paramref name="c"/>'s deadline (and the case menu's
    /// Add Deadline to Tasks…): New Task prefilled from it, linked after Save.
    /// </summary>
    internal void AddTaskFromCaseDue(Board.Case c, bool annotated)
    {
        ArgumentNullException.ThrowIfNull(c);
        var env = state.TaskOptions().Env;
        WithTaskLists(lists =>
        {
            if (Tsk.FromCaseDue(c, annotated, lists, env) is { } f)
            {
                OpenTaskEditor(new TaskEditorRequest(null, f));
            }
        });
    }

    /// <summary>Add to Tasks… of case <paramref name="c"/>'s to-do <paramref name="item"/> (an index into its annotation's Tasks).</summary>
    internal void AddTaskFromCaseItem(Board.Case c, bool annotated, int item)
    {
        ArgumentNullException.ThrowIfNull(c);
        WithTaskLists(lists =>
        {
            if (Tsk.FromCaseItem(c, annotated, item, lists) is { } f)
            {
                OpenTaskEditor(new TaskEditorRequest(null, f));
            }
        });
    }
}
