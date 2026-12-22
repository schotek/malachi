// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The method and notification names of the contract
// (backend/pkg/api/methods.go, docs/api.md §4 and §5). tst_apimethods reads
// methods.go and fails when a name is missing here or differs.
#pragma once

#include <QStringList>

namespace malachi {

// Client → daemon. system.hello and system.authenticate are the handshake
// (docs/api.md §1.4); RpcClient sends them itself.
namespace method {
inline constexpr char SystemInfo[] = "system.info";
inline constexpr char SystemHello[] = "system.hello";
inline constexpr char SystemAuthenticate[] = "system.authenticate";
inline constexpr char SystemStorage[] = "system.storage";
inline constexpr char AccountList[] = "account.list";
inline constexpr char AccountAdd[] = "account.add";
inline constexpr char AccountRemove[] = "account.remove";
inline constexpr char AccountSetEnabled[] = "account.setEnabled";
inline constexpr char AccountUpdate[] = "account.update";
inline constexpr char AccountDiscover[] = "account.discover";
inline constexpr char AccountTest[] = "account.test";
inline constexpr char AccountLinked[] = "account.linked";
inline constexpr char AccountReorder[] = "account.reorder";
inline constexpr char AccountOAuthStart[] = "account.oauthStart";
inline constexpr char AccountOAuthWait[] = "account.oauthWait";
inline constexpr char AccountOAuthCancel[] = "account.oauthCancel";
inline constexpr char AccountDetectSite[] = "account.detectSite";
inline constexpr char AccountListSpaces[] = "account.listSpaces";
inline constexpr char FolderList[] = "folder.list";
inline constexpr char FolderSubscribe[] = "folder.subscribe";
inline constexpr char FolderMarkRead[] = "folder.markRead";
inline constexpr char FolderEmpty[] = "folder.empty";
inline constexpr char MessageList[] = "message.list";
inline constexpr char MessageGet[] = "message.get";
inline constexpr char MessageBody[] = "message.body";
inline constexpr char MessagePart[] = "message.part";
inline constexpr char MessageEmbedded[] = "message.embedded";
inline constexpr char MessageDownload[] = "message.download";
inline constexpr char MessageFlag[] = "message.flag";
inline constexpr char MessageMove[] = "message.move";
inline constexpr char MessageDelete[] = "message.delete";
inline constexpr char MessageSend[] = "message.send";
inline constexpr char MessageUnsubscribe[] = "message.unsubscribe";
inline constexpr char OutboxRetry[] = "outbox.retry";
inline constexpr char ThreadList[] = "thread.list";
inline constexpr char ThreadGet[] = "thread.get";
inline constexpr char DraftSave[] = "draft.save";
inline constexpr char DraftList[] = "draft.list";
inline constexpr char DraftDelete[] = "draft.delete";
inline constexpr char DraftCreate[] = "draft.create";
inline constexpr char DraftOpen[] = "draft.open";
inline constexpr char DraftMarkdown[] = "draft.markdown";
inline constexpr char DraftGet[] = "draft.get";
inline constexpr char AttachmentImport[] = "attachment.import";
inline constexpr char AttachmentRemove[] = "attachment.remove";
inline constexpr char AttachmentGet[] = "attachment.get";
inline constexpr char SearchQuery[] = "search.query";
inline constexpr char SearchServer[] = "search.server";
inline constexpr char SyncStatus[] = "sync.status";
inline constexpr char SyncTrigger[] = "sync.trigger";
inline constexpr char ConfigGet[] = "config.get";
inline constexpr char ConfigSet[] = "config.set";
inline constexpr char SenderList[] = "sender.list";
inline constexpr char SenderAdd[] = "sender.add";
inline constexpr char SenderRemove[] = "sender.remove";
inline constexpr char ContactSearch[] = "contact.search";
inline constexpr char IssueTransitions[] = "issue.transitions";
inline constexpr char IssueTransition[] = "issue.transition";
inline constexpr char BoardList[] = "board.list";
inline constexpr char BoardGet[] = "board.get";
inline constexpr char BoardSetState[] = "board.setState";
inline constexpr char BoardSetDone[] = "board.setDone";
inline constexpr char BoardRemind[] = "board.remind";
inline constexpr char BoardArchive[] = "board.archive";
inline constexpr char BoardTrash[] = "board.trash";
inline constexpr char BoardUnflag[] = "board.unflag";
inline constexpr char BoardDiscardDraft[] = "board.discardDraft";
inline constexpr char BoardSetDraft[] = "board.setDraft";
inline constexpr char BoardLinkEvent[] = "board.linkEvent";
inline constexpr char BoardQueue[] = "board.queue";
inline constexpr char BoardAnnotate[] = "board.annotate";
inline constexpr char BoardCommit[] = "board.commit";
inline constexpr char BoardSetCommitment[] = "board.setCommitment";
inline constexpr char BoardPreferences[] = "board.preferences";
inline constexpr char BoardSetPreferences[] = "board.setPreferences";
inline constexpr char BoardRunStart[] = "board.runStart";
inline constexpr char BoardRunEnd[] = "board.runEnd";
inline constexpr char AccountDiscoverCalDAV[] = "account.discoverCalDAV";
inline constexpr char AccountListCalDAVCalendars[] = "account.listCalDAVCalendars";
inline constexpr char CalendarList[] = "calendar.list";
inline constexpr char CalendarUpdate[] = "calendar.update";
inline constexpr char CalendarSync[] = "calendar.sync";
inline constexpr char CalendarPreferences[] = "calendar.preferences";
inline constexpr char CalendarSetPreferences[] = "calendar.setPreferences";
inline constexpr char CalendarFreeBusy[] = "calendar.freeBusy";
inline constexpr char CalendarFindFreeTime[] = "calendar.findFreeTime";
inline constexpr char EventList[] = "event.list";
inline constexpr char EventGet[] = "event.get";
inline constexpr char EventSearch[] = "event.search";
inline constexpr char EventCreate[] = "event.create";
inline constexpr char EventUpdate[] = "event.update";
inline constexpr char EventDelete[] = "event.delete";
inline constexpr char EventRespond[] = "event.respond";
inline constexpr char EventSnoozeAlert[] = "event.snoozeAlert";
inline constexpr char EventDismissAlert[] = "event.dismissAlert";
inline constexpr char InvitationList[] = "invitation.list";
inline constexpr char InvitationRespond[] = "invitation.respond";
inline constexpr char InvitationApplyCancel[] = "invitation.applyCancel";
inline constexpr char AccountDetectEway[] = "account.detectEway";
inline constexpr char CrmLookup[] = "crm.lookup";
inline constexpr char CrmSearch[] = "crm.search";
inline constexpr char CrmSave[] = "crm.save";
inline constexpr char CrmRemove[] = "crm.remove";
inline constexpr char AssistantProfileGet[] = "assistant.profileGet";
inline constexpr char AssistantProfileSet[] = "assistant.profileSet";
inline constexpr char AssistantProfilePropose[] = "assistant.profilePropose";
inline constexpr char AssistantProfileResolve[] = "assistant.profileResolve";
inline constexpr char AssistantEventPropose[] = "assistant.eventPropose";
inline constexpr char AssistantEventProposalGet[] = "assistant.eventProposalGet";
inline constexpr char AssistantEventProposalResolve[] = "assistant.eventProposalResolve";
inline constexpr char AssistantPrompt[] = "assistant.prompt";
inline constexpr char AssistantSessionStart[] = "assistant.sessionStart";
inline constexpr char AssistantSessionSend[] = "assistant.sessionSend";
inline constexpr char AssistantSessionStop[] = "assistant.sessionStop";
inline constexpr char AssistantProviderModels[] = "assistant.providerModels";
inline constexpr char AssistantUsage[] = "assistant.usage";
inline constexpr char AddressBookList[] = "addressBook.list";
inline constexpr char AddressBookSet[] = "addressBook.set";
inline constexpr char ContactList[] = "contact.list";
inline constexpr char ContactGet[] = "contact.get";
inline constexpr char ContactLookup[] = "contact.lookup";
inline constexpr char ContactCreate[] = "contact.create";
inline constexpr char ContactUpdate[] = "contact.update";
inline constexpr char ContactDelete[] = "contact.delete";
inline constexpr char ContactPhoto[] = "contact.photo";
inline constexpr char UpdateStatus[] = "update.status";
inline constexpr char UpdateCheck[] = "update.check";
inline constexpr char UpdateSetPrefs[] = "update.setPrefs";
inline constexpr char UpdateDismiss[] = "update.dismiss";
inline constexpr char UpdateDismissNotice[] = "update.dismissNotice";
inline constexpr char RulesList[] = "rules.list";
inline constexpr char RulesCreate[] = "rules.create";
inline constexpr char RulesUpdate[] = "rules.update";
inline constexpr char RulesDelete[] = "rules.delete";
inline constexpr char RulesReorder[] = "rules.reorder";
inline constexpr char RulesTest[] = "rules.test";
inline constexpr char RulesApply[] = "rules.apply";
inline constexpr char StorageDetect[] = "storage.detect";
inline constexpr char StorageLoginStart[] = "storage.loginStart";
inline constexpr char StorageLoginWait[] = "storage.loginWait";
inline constexpr char StorageLoginCancel[] = "storage.loginCancel";
inline constexpr char StorageBrowse[] = "storage.browse";
inline constexpr char StorageCreateFolder[] = "storage.createFolder";
inline constexpr char StorageTest[] = "storage.test";
inline constexpr char SyncGroupStatus[] = "syncGroup.status";
inline constexpr char SyncGroupProbe[] = "syncGroup.probe";
inline constexpr char SyncGroupCreate[] = "syncGroup.create";
inline constexpr char SyncGroupJoin[] = "syncGroup.join";
inline constexpr char SyncGroupUnlock[] = "syncGroup.unlock";
inline constexpr char SyncGroupLock[] = "syncGroup.lock";
inline constexpr char SyncGroupLeave[] = "syncGroup.leave";
inline constexpr char SyncGroupChangePassword[] = "syncGroup.changePassword";
inline constexpr char SyncGroupNow[] = "syncGroup.now";
inline constexpr char SyncGroupConflicts[] = "syncGroup.conflicts";
inline constexpr char SyncGroupResolve[] = "syncGroup.resolve";
inline constexpr char SyncGroupRemoveDevice[] = "syncGroup.removeDevice";
inline constexpr char SyncGroupSetScopes[] = "syncGroup.setScopes";
inline constexpr char SyncGroupSettingsGet[] = "syncGroup.settingsGet";
inline constexpr char SyncGroupSettingsPut[] = "syncGroup.settingsPut";
inline constexpr char MessageSignature[] = "message.signature";
inline constexpr char MessageSignatureRevocation[] = "message.signatureRevocation";
inline constexpr char PGPKeyImport[] = "pgp.keyImport";
inline constexpr char PGPKeyVerify[] = "pgp.keyVerify";
inline constexpr char PGPKeyList[] = "pgp.keyList";
inline constexpr char PGPKeyRemove[] = "pgp.keyRemove";

// The tasks (docs/api.md §4.23).
inline constexpr char TaskListList[] = "taskList.list";
inline constexpr char TaskListSet[] = "taskList.set";
inline constexpr char TaskList[] = "task.list";
inline constexpr char TaskGet[] = "task.get";
inline constexpr char TaskCreate[] = "task.create";
inline constexpr char TaskUpdate[] = "task.update";
inline constexpr char TaskComplete[] = "task.complete";
inline constexpr char TaskDelete[] = "task.delete";
inline constexpr char TaskSearch[] = "task.search";
inline constexpr char TaskSnoozeAlert[] = "task.snoozeAlert";
inline constexpr char TaskDismissAlert[] = "task.dismissAlert";
inline constexpr char BoardLinkTask[] = "board.linkTask";
inline constexpr char AssistantTaskPropose[] = "assistant.taskPropose";
inline constexpr char AssistantTaskProposalGet[] = "assistant.taskProposalGet";
inline constexpr char AssistantTaskProposalResolve[] = "assistant.taskProposalResolve";

// Every method name.
const QStringList &all();
} // namespace method

// Daemon → client.
namespace notify {
inline constexpr char NewMessage[] = "notify.newMessage";
inline constexpr char SyncState[] = "notify.syncState";
inline constexpr char AuthRequired[] = "notify.authRequired";
inline constexpr char AccountsChanged[] = "notify.accountsChanged";
inline constexpr char MessagesChanged[] = "notify.messagesChanged";
inline constexpr char BoardChanged[] = "notify.boardChanged";
inline constexpr char DraftsChanged[] = "notify.draftsChanged";
inline constexpr char CalendarChanged[] = "notify.calendarChanged";
inline constexpr char CalendarState[] = "notify.calendarState";
inline constexpr char EventAlert[] = "notify.eventAlert";
inline constexpr char InvitationsChanged[] = "notify.invitationsChanged";
inline constexpr char AssistantProfileChanged[] = "notify.assistantProfileChanged";
inline constexpr char AssistantEvent[] = "notify.assistantEvent";
inline constexpr char AssistantUsageChanged[] = "notify.assistantUsageChanged";
inline constexpr char EventProposalChanged[] = "notify.eventProposalChanged";
inline constexpr char ContactsChanged[] = "notify.contactsChanged";
inline constexpr char UpdateChanged[] = "notify.updateChanged";
inline constexpr char RulesChanged[] = "notify.rulesChanged";
inline constexpr char SignaturesChanged[] = "notify.signaturesChanged";
inline constexpr char TasksChanged[] = "notify.tasksChanged";
inline constexpr char TaskAlert[] = "notify.taskAlert";
inline constexpr char TaskProposalChanged[] = "notify.taskProposalChanged";
inline constexpr char SyncGroupState[] = "notify.syncGroupState";
inline constexpr char SyncSettingsChanged[] = "notify.syncSettingsChanged";

// Every notification name.
const QStringList &all();
} // namespace notify

} // namespace malachi
