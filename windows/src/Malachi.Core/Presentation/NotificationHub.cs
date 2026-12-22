// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/App/AppState.swift (NotificationHub,
// HandlerList); GTK: ui/internal/window/notify.go (handleNotification) and
// window.go (showConnectionState, the part that hands the state on).
//
// A presentation class that macOS keeps in AppKit (docs/windows-port.md
// §7.4): here it lives in Core with tests. Swift's removable Token is an
// IDisposable; its handler lists are copied before they are called, so a
// handler may remove itself (or another one) while being called and every
// handler of that round is still called, as in Swift. A Swift callback
// cannot throw; a C# handler can, and one that does is reported through
// the hub's PendingWork (logged at error level) while the others are still
// called (docs/windows-port.md §7.5). os.Logger's lines are ILogger's, at
// the same levels: a payload that does not decode is a warning (its method
// and the decoder's message, never the payload), an unknown method is
// information. The calendar's four notifications (notify.calendarChanged,
// notify.calendarState, notify.eventAlert, notify.invitationsChanged) go
// to one handler kind as they were decoded (Swift addCalendar, which
// decodes them as CalendarNotification next to DaemonNotification; here
// they are DaemonNotification cases), for the calendar's sources and the
// application's alerts. notify.contactsChanged has its own handler kind
// (Swift's AppState decodes it with ContactsChangedNotification.decode), and
// so has notify.updateChanged (no params). notify.assistantEvent goes to the
// sessions of the daemon's assistant as decoded (Swift addAssistantEvent),
// notify.assistantUsageChanged with its payload (addAssistantUsageChanged),
// notify.eventProposalChanged with its payload to the application's
// EventProposalStore (addEventProposalChanged). Windows-first: the tasks'
// notify.tasksChanged and notify.taskAlert go to one handler kind as
// decoded (AddTasks, for the tasks' sources; Go tasksdata.Handle), and
// notify.taskProposalChanged with its payload to the application's
// TaskProposalStore (AddTaskProposalChanged). The sync group's
// notify.syncGroupState goes with its status (AddSyncGroupState) and
// notify.syncSettingsChanged with its keys (AddSyncSettingsChanged).

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Text.Json;
using Malachi.Core.Api;
using Malachi.Core.Controllers;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.Transport;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace Malachi.Core.Presentation;

/// <summary>
/// Decodes the daemon's notifications and the connection state and fans
/// them out to every interested part of the app (window/notify.go
/// <c>handleNotification</c> and window.go <c>showConnectionState</c>): the
/// status line, the banners, the list and the desktop notifications all
/// register here. UI-thread-affine: <see cref="ConnectionController"/>
/// raises its events on the UI thread, and so the handlers run there.
/// </summary>
public sealed partial class NotificationHub : IDisposable
{
    private readonly ILogger logger;
    private readonly HandlerList<NewMessageNotification> newMessage;
    private readonly HandlerList<SyncState> syncState;
    private readonly HandlerList<AuthRequiredNotification> authRequired;
    private readonly HandlerList<AccountsChangedNotification> accountsChanged;
    private readonly HandlerList<MessagesChangedNotification> messagesChanged;
    private readonly HandlerList<BoardChangedNotification> boardChanged;
    private readonly HandlerList<DraftsChangedNotification> draftsChanged;
    private readonly HandlerList<DaemonNotification> calendar;
    private readonly HandlerList<DaemonNotification> assistantProfile;
    private readonly HandlerList<ContactsChangedNotification> contactsChanged;
    private readonly HandlerList<DaemonNotification> updateChanged;
    private readonly HandlerList<DaemonNotification> rulesChanged;
    private readonly HandlerList<DaemonNotification> signaturesChanged;
    private readonly HandlerList<DaemonNotification> assistantEvent;
    private readonly HandlerList<AssistantUsageChangedNotification> assistantUsageChanged;
    private readonly HandlerList<EventProposalChangedNotification> eventProposalChanged;
    private readonly HandlerList<DaemonNotification> tasks;
    private readonly HandlerList<TaskProposalChangedNotification> taskProposalChanged;
    private readonly HandlerList<SyncGroupStatus> syncGroupState;
    private readonly HandlerList<IReadOnlyList<string>> syncSettingsChanged;
    private readonly HandlerList<ConnectionState> connection;
    private ConnectionController? attached;

    /// <summary>A hub that is attached to nothing yet.</summary>
    /// <param name="logger">Receives methods and decoder messages, never a payload.</param>
    /// <param name="pending">Where a handler's failure is reported; a tracker of its own when null.</param>
    public NotificationHub(ILogger<NotificationHub>? logger = null, PendingWork? pending = null)
    {
        this.logger = (ILogger?)logger ?? NullLogger.Instance;
        Pending = pending ?? new PendingWork(this.logger);
        newMessage = new HandlerList<NewMessageNotification>(Pending);
        syncState = new HandlerList<SyncState>(Pending);
        authRequired = new HandlerList<AuthRequiredNotification>(Pending);
        accountsChanged = new HandlerList<AccountsChangedNotification>(Pending);
        messagesChanged = new HandlerList<MessagesChangedNotification>(Pending);
        boardChanged = new HandlerList<BoardChangedNotification>(Pending);
        draftsChanged = new HandlerList<DraftsChangedNotification>(Pending);
        calendar = new HandlerList<DaemonNotification>(Pending);
        assistantProfile = new HandlerList<DaemonNotification>(Pending);
        contactsChanged = new HandlerList<ContactsChangedNotification>(Pending);
        updateChanged = new HandlerList<DaemonNotification>(Pending);
        rulesChanged = new HandlerList<DaemonNotification>(Pending);
        signaturesChanged = new HandlerList<DaemonNotification>(Pending);
        assistantEvent = new HandlerList<DaemonNotification>(Pending);
        assistantUsageChanged = new HandlerList<AssistantUsageChangedNotification>(Pending);
        eventProposalChanged = new HandlerList<EventProposalChangedNotification>(Pending);
        tasks = new HandlerList<DaemonNotification>(Pending);
        taskProposalChanged = new HandlerList<TaskProposalChangedNotification>(Pending);
        syncGroupState = new HandlerList<SyncGroupStatus>(Pending);
        syncSettingsChanged = new HandlerList<IReadOnlyList<string>>(Pending);
        connection = new HandlerList<ConnectionState>(Pending);
    }

    /// <summary>The last state the connection reported (Swift <c>connectionState</c>).</summary>
    public ConnectionState ConnectionState { get; private set; } = new ConnectionState.Connecting();

    /// <summary>Where a handler's failure is reported.</summary>
    public PendingWork Pending { get; }

    /// <summary>
    /// Takes over the connection's <see cref="ConnectionController.NotificationReceived"/>
    /// and <see cref="ConnectionController.StateChanged"/> (Swift
    /// <c>attach(to:)</c>, which installs the hub as <c>onNotification</c>
    /// and <c>onState</c>). One connection at a time; attaching again moves
    /// the hub.
    /// </summary>
    public void Attach(ConnectionController c)
    {
        ArgumentNullException.ThrowIfNull(c);
        Detach();
        attached = c;
        ConnectionState = c.State;
        c.NotificationReceived += OnNotification;
        c.StateChanged += OnState;
    }

    /// <summary>Fires on every <c>notify.newMessage</c>.</summary>
    public IDisposable AddNewMessage(Action<NewMessageNotification> handler) => newMessage.Add(handler);

    /// <summary>Fires on every <c>notify.syncState</c>.</summary>
    public IDisposable AddSyncState(Action<SyncState> handler) => syncState.Add(handler);

    /// <summary>Fires on every <c>notify.authRequired</c>.</summary>
    public IDisposable AddAuthRequired(Action<AuthRequiredNotification> handler) => authRequired.Add(handler);

    /// <summary>Fires on every <c>notify.accountsChanged</c>.</summary>
    public IDisposable AddAccountsChanged(Action handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return accountsChanged.Add(_ => handler());
    }

    /// <summary>Fires on every <c>notify.messagesChanged</c>.</summary>
    public IDisposable AddMessagesChanged(Action<MessagesChangedNotification> handler) => messagesChanged.Add(handler);

    /// <summary>Fires on every <c>notify.boardChanged</c> (Swift <c>addBoardChanged</c>; the board's source lists again).</summary>
    public IDisposable AddBoardChanged(Action<BoardChangedNotification> handler) => boardChanged.Add(handler);

    /// <summary>
    /// Fires on every <c>notify.draftsChanged</c> (notify.go; a Windows
    /// addition ahead of Swift): the conversations it names ask thread.get
    /// again for their drafts.
    /// </summary>
    public IDisposable AddDraftsChanged(Action<DraftsChangedNotification> handler) => draftsChanged.Add(handler);

    /// <summary>
    /// Fires on every one of the calendar's notifications, as decoded
    /// (<see cref="DaemonNotification.CalendarChanged"/>,
    /// <see cref="DaemonNotification.CalendarState"/>,
    /// <see cref="DaemonNotification.EventAlert"/>,
    /// <see cref="DaemonNotification.InvitationsChanged"/>; Swift
    /// <c>addCalendar</c>): the calendar's sources and the application's
    /// alerts take them.
    /// </summary>
    public IDisposable AddCalendar(Action<DaemonNotification> handler) => calendar.Add(handler);

    /// <summary>
    /// Fires on every <c>notify.assistantProfileChanged</c> (Swift
    /// <c>addAssistantProfileChanged</c>): the application's
    /// <see cref="ProfileStore"/> reads the profile again.
    /// </summary>
    public IDisposable AddAssistantProfileChanged(Action handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return assistantProfile.Add(_ => handler());
    }

    /// <summary>
    /// Fires on every <c>notify.eventProposalChanged</c> (Swift
    /// <c>addEventProposalChanged</c>): the application's
    /// <see cref="EventProposalStore"/> reads that proposal again.
    /// </summary>
    public IDisposable AddEventProposalChanged(Action<EventProposalChangedNotification> handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return eventProposalChanged.Add(handler);
    }

    /// <summary>
    /// Fires on every <c>notify.tasksChanged</c> and <c>notify.taskAlert</c>
    /// as decoded (<see cref="DaemonNotification.TasksChanged"/>,
    /// <see cref="DaemonNotification.TaskAlert"/>): the tasks' sources take
    /// them (<c>DaemonTaskSource.Handle</c>; Go tasksdata.IsTasksNotification).
    /// </summary>
    public IDisposable AddTasks(Action<DaemonNotification> handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return tasks.Add(handler);
    }

    /// <summary>
    /// Fires on every <c>notify.taskProposalChanged</c>: the application's
    /// <see cref="TaskProposalStore"/> reads that proposal again.
    /// </summary>
    public IDisposable AddTaskProposalChanged(Action<TaskProposalChangedNotification> handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return taskProposalChanged.Add(handler);
    }

    /// <summary>
    /// Fires on every <c>notify.syncGroupState</c> with its status (docs/api.md
    /// §4.25; Go syncctl.Controller.HandleStatus): the sync group's controller
    /// and the main window's bar take it.
    /// </summary>
    public IDisposable AddSyncGroupState(Action<SyncGroupStatus> handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return syncGroupState.Add(handler);
    }

    /// <summary>
    /// Fires on every <c>notify.syncSettingsChanged</c> with its keys (Go
    /// settingsync.Syncer.Notify): the settings syncer reads them and stores them.
    /// </summary>
    public IDisposable AddSyncSettingsChanged(Action<IReadOnlyList<string>> handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return syncSettingsChanged.Add(handler);
    }

    /// <summary>
    /// Fires on every <c>notify.contactsChanged</c> (Swift's hub decodes it
    /// with <c>ContactsChangedNotification.decode</c>): the Contacts window
    /// (<see cref="ContactsListController.Handle"/>,
    /// <see cref="ContactsDetailController.ContactsChanged"/>), Preferences →
    /// Contacts and the address chips' lookup
    /// (<see cref="ContactsLookupController.Invalidate"/>) read them again.
    /// </summary>
    public IDisposable AddContactsChanged(Action<ContactsChangedNotification> handler) => contactsChanged.Add(handler);

    /// <summary>
    /// Fires on every <c>notify.updateChanged</c> (docs/api.md §4.20): the
    /// application's <see cref="UpdateStatusController"/> asks
    /// <c>update.status</c> again.
    /// </summary>
    public IDisposable AddUpdateChanged(Action handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return updateChanged.Add(_ => handler());
    }

    /// <summary>
    /// Fires on every <c>notify.rulesChanged</c> (docs/api.md §4.21): the
    /// application's <see cref="RulesController"/> asks <c>rules.list</c>
    /// again.
    /// </summary>
    public IDisposable AddRulesChanged(Action handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return rulesChanged.Add(_ => handler());
    }

    /// <summary>
    /// Fires on every <c>notify.signaturesChanged</c> (docs/api.md §4.22): trust
    /// changed, so the windows read the messages they show
    /// (<c>message.get</c>), an open details dialog (<c>message.signature</c>)
    /// and the key list (<c>pgp.keyList</c>) again.
    /// </summary>
    public IDisposable AddSignaturesChanged(Action handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return signaturesChanged.Add(_ => handler());
    }

    /// <summary>
    /// Fires on every <c>notify.assistantEvent</c> as decoded
    /// (<see cref="DaemonNotification.AssistantEvent"/>; Swift
    /// <c>addAssistantEvent</c>): the application hands it to the sessions
    /// of the daemon's assistant
    /// (<see cref="ApiAssistants.AssistantSessions.Handle(DaemonNotification)"/>).
    /// </summary>
    public IDisposable AddAssistantEvent(Action<DaemonNotification> handler) => assistantEvent.Add(handler);

    /// <summary>
    /// Fires on every <c>notify.assistantUsageChanged</c> (docs/api.md §4.18;
    /// Swift <c>addAssistantUsageChanged</c>): an <c>ai</c> account's usage of
    /// today changed, so Preferences → Integrations reads it again and the
    /// application lists the AI provider accounts again.
    /// </summary>
    public IDisposable AddAssistantUsageChanged(Action<AssistantUsageChangedNotification> handler) => assistantUsageChanged.Add(handler);

    /// <summary>
    /// Fires on every connection state change, after
    /// <see cref="ConnectionState"/> was updated. A handler added later does
    /// not get the current state; read <see cref="ConnectionState"/> for that.
    /// </summary>
    public IDisposable AddConnectionState(Action<ConnectionState> handler) => connection.Add(handler);

    /// <summary>
    /// Decodes <paramref name="raw"/> and hands it to the handlers of its
    /// kind (Swift <c>handle</c>). A payload that does not decode is logged
    /// and dropped, an unknown method logged.
    /// </summary>
    public void Handle(RpcNotification raw)
    {
        ArgumentNullException.ThrowIfNull(raw);
        DaemonNotification n;
        try
        {
            n = raw.Decode();
        }
        catch (JsonException e)
        {
            LogBadPayload(logger, raw.Method, e.Message);
            return;
        }
        switch (n)
        {
            case DaemonNotification.NewMessage m:
                newMessage.Fire(m.Payload);
                break;
            case DaemonNotification.SyncState s:
                syncState.Fire(s.State);
                break;
            case DaemonNotification.AuthRequired a:
                authRequired.Fire(a.Payload);
                break;
            case DaemonNotification.AccountsChanged:
                accountsChanged.Fire(new AccountsChangedNotification());
                break;
            case DaemonNotification.MessagesChanged c:
                messagesChanged.Fire(c.Payload);
                break;
            case DaemonNotification.BoardChanged b:
                boardChanged.Fire(b.Payload);
                break;
            case DaemonNotification.DraftsChanged d:
                draftsChanged.Fire(d.Payload);
                break;
            case DaemonNotification.CalendarChanged or DaemonNotification.CalendarState
                or DaemonNotification.EventAlert or DaemonNotification.InvitationsChanged:
                calendar.Fire(n);
                break;
            case DaemonNotification.AssistantProfileChanged:
                assistantProfile.Fire(n);
                break;
            case DaemonNotification.ContactsChanged k:
                contactsChanged.Fire(k.Payload);
                break;
            case DaemonNotification.UpdateChanged:
                updateChanged.Fire(n);
                break;
            case DaemonNotification.RulesChanged:
                rulesChanged.Fire(n);
                break;
            case DaemonNotification.SignaturesChanged:
                signaturesChanged.Fire(n);
                break;
            case DaemonNotification.AssistantEvent:
                assistantEvent.Fire(n);
                break;
            case DaemonNotification.AssistantUsageChanged u:
                assistantUsageChanged.Fire(u.Payload);
                break;
            case DaemonNotification.EventProposalChanged p:
                eventProposalChanged.Fire(p.Payload);
                break;
            case DaemonNotification.TasksChanged or DaemonNotification.TaskAlert:
                tasks.Fire(n);
                break;
            case DaemonNotification.TaskProposalChanged t:
                taskProposalChanged.Fire(t.Payload);
                break;
            case DaemonNotification.SyncGroupState g:
                syncGroupState.Fire(g.Status);
                break;
            case DaemonNotification.SyncSettingsChanged k:
                syncSettingsChanged.Fire(k.Keys);
                break;
            case DaemonNotification.Unknown u:
                LogUnknown(logger, u.Method);
                break;
        }
    }

    /// <summary>
    /// Records <paramref name="state"/> and hands it to the connection's
    /// handlers (Swift's <c>onState</c> closure).
    /// </summary>
    public void HandleState(ConnectionState state)
    {
        ArgumentNullException.ThrowIfNull(state);
        ConnectionState = state;
        connection.Fire(state);
    }

    /// <summary>Lets go of the connection; the handlers stay registered.</summary>
    public void Dispose() => Detach();

    private void Detach()
    {
        if (attached is { } c)
        {
            c.NotificationReceived -= OnNotification;
            c.StateChanged -= OnState;
            attached = null;
        }
    }

    private void OnNotification(object? sender, RpcNotification raw) => Handle(raw);

    private void OnState(object? sender, ConnectionState state) => HandleState(state);

    [LoggerMessage(Level = LogLevel.Warning, Message = "bad {Method} payload: {Reason}")]
    private static partial void LogBadPayload(ILogger logger, string method, string reason);

    [LoggerMessage(Level = LogLevel.Information, Message = "notification {Method}")]
    private static partial void LogUnknown(ILogger logger, string method);

    /// <summary>
    /// An ordered handler table with removable entries (Swift
    /// <c>HandlerList</c>); a handler may remove itself while being called.
    /// </summary>
    private sealed class HandlerList<T>(PendingWork pending)
    {
        private readonly List<(int Id, Action<T> Handler)> handlers = [];
        private int nextId;

        public Token Add(Action<T> handler)
        {
            ArgumentNullException.ThrowIfNull(handler);
            var id = nextId++;
            handlers.Add((id, handler));
            return new Token(() => handlers.RemoveAll(h => h.Id == id));
        }

        [SuppressMessage("Design", "CA1031", Justification = "One view's handler must not keep the others from the notification.")]
        public void Fire(T value)
        {
            foreach (var (_, handler) in handlers.ToArray())
            {
                try
                {
                    handler(value);
                }
                catch (Exception e)
                {
                    pending.Report(e);
                }
            }
        }
    }

    /// <summary>Removes a handler once; disposing again does nothing (Swift <c>Token.cancel</c>).</summary>
    private sealed class Token(Action remove) : IDisposable
    {
        private Action? remove = remove;

        public void Dispose()
        {
            var r = remove;
            remove = null;
            r?.Invoke();
        }
    }
}
