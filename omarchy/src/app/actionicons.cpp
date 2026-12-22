// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/actionicons.h"

#include "core/settings.h"

#include <QFontDatabase>
#include <QFontInfo>
#include <QHash>

namespace actionicons {

namespace {

struct Icon {
    const char *id;
    char16_t glyph; // Font Awesome 4.7, as the Nerd Fonts carry it
    bool extra = false;
};

// Font Awesome 4.7's names beside each code point.
const QList<Icon> &table() {
    static const QList<Icon> all = {
        // Move
        {"messages", 0xf0dc},        // sort
        {"folders", 0xf07b},         // folder
        {"expand", 0xf0da},          // caret-right
        {"collapse", 0xf0d9},        // caret-left
        {"selectMore", 0xf0dc},      // sort
        {"select", 0xf046},          // check-square-o
        {"selectAll", 0xf0ae},       // tasks
        {"page", 0xf07d},            // arrows-v
        {"goOn", 0xf149},            // level-down
        {"questionConfirm", 0xf00c}, // check
        // Messages
        {"archive", 0xf187},      // archive
        {"trash", 0xf1f8},        // trash
        {"junk", 0xf05e},         // ban
        {"moveTo", 0xf07c},       // folder-open
        {"markUnread", 0xf0e0},   // envelope
        {"markRead", 0xf2b6},     // envelope-open
        {"toggleFlag", 0xf005},   // star
        {"newMessage", 0xf040},   // pencil
        {"reply", 0xf112},        // reply
        {"replyAll", 0xf122},     // reply-all
        {"forward", 0xf064},      // share
        {"editDraft", 0xf044},    // pencil-square-o
        {"retry", 0xf021},        // refresh
        {"menu", 0xf141},         // ellipsis-h
        {"changeStatus", 0xf0ec}, // exchange
        {"undo", 0xf0e2},         // undo
        {"assistant", 0xe370},    // sparkles (a Nerd Font glyph, not FA 4.7): the ✦ Assistant menu
        {"assistantPanel", 0xf0db}, // columns: show or hide the Assistant's panel
        // Reading
        {"loadImages", 0xf03e},       // picture-o
        {"trustSender", 0xf234},      // user-plus
        {"downloadPictures", 0xf019}, // download
        {"addresses", 0xf1fa},        // at: the header's addresses
        {"addressMore", 0xf2bb},      // address-card: More Details… of Add to Contacts…
        {"unsubscribe", 0xf1f6},      // bell-slash: Unsubscribe or Leave List of bulk mail
        {"quoted", 0xf10d},           // quote-left
        {"foldAll", 0xf066},          // compress
        {"chatLayout", 0xf086},       // comments
        {"open", 0xf0c6},             // paperclip
        {"saveAs", 0xf0c7},           // floppy-o
        {"saveAll", 0xf0c7},          // floppy-o
        // The quick reply
        {"quickReply", 0xf075},   // comment
        {"quickSend", 0xf1d8},    // paper-plane
        {"quickMode", 0xf122},    // reply-all
        {"quickWindow", 0xf08e},  // external-link
        {"quickForward", 0xf064}, // share
        // The list
        {"search", 0xf002},     // search
        {"searchOwnWords", 0xf0d0}, // magic: Search in Your Own Words (shown with the ✦)
        {"filter", 0xf0b0},     // filter
        {"group", 0xf0e6},      // comments-o
        {"checkMail", 0xf021},  // refresh
        {"folderMenu", 0xf0c9}, // bars
        // General
        {"mail", 0xf0e0},          // envelope
        {"board", 0xf0db},         // columns
        {"calendar", 0xf073},      // calendar
        {"help", 0xf059},          // question-circle
        {"preferences", 0xf013},   // cog
        {"addJira", 0xf0ae},       // tasks: issues, beside Add Account's envelope
        {"banner", 0xf06a},        // exclamation-circle
        {"accountStates", 0xf0c0}, // users
        {"quit", 0xf011},          // power-off
        {"print", 0xf02f},         // print
        // The compose window
        {"send", 0xf1d8},                   // paper-plane
        {"save", 0xf0c7},                   // floppy-o
        {"attach", 0xf0c6},                 // paperclip
        {"picture", 0xf03e},                // picture-o
        {"removeAttachment", 0xf127},       // chain-broken
        {"ccBcc", 0xf0c0},                  // users
        {"visibility", 0xf06e},             // eye
        {"from", 0xf007},                   // user
        {"toRecipients", 0xf2b9},           // address-book
        {"toText", 0xf246},                 // i-cursor
        {"include", 0xf096},                // square-o
        {"quote", 0xf10d},                  // quote-left
        {"discard", 0xf1f8},                // trash
        {"closeDiscard", 0xf1f8},           // trash
        {"composeQuestionConfirm", 0xf00c}, // check
        {"composeAssistant", 0xf0d0},       // magic: the Assistant button (shown with the ✦)
        {"composeInstruction", 0xf040},     // pencil: the assistant's field
        {"composeReplace", 0xf00c},         // check: Replace with the answer
        {"composeInsertBelow", 0xf063},     // arrow-down: Insert Below
        {"composeRetry", 0xf021},           // refresh: Try Again
        {"rewritePresets", 0xf0d0},         // magic: a ready-made rewrite
        {"composeHelp", 0xf059},            // question-circle
        {"close", 0xf00d},                  // times
        {"composeMenu", 0xf0dc},            // sort
        // Formatting
        {"formatting", 0xf031}, // font
        {"bold", 0xf032},       // bold
        {"italic", 0xf033},     // italic
        {"underline", 0xf0cd},  // underline
        {"bullets", 0xf0ca},    // list-ul
        {"numbers", 0xf0cb},    // list-ol
        {"blockquote", 0xf10e}, // quote-right
        {"link", 0xf0c1},       // link
        {"clear", 0xf12d},      // eraser
        // The account assistant
        {"wizardNext", 0xf061},         // arrow-right
        {"wizardBack", 0xf060},         // arrow-left
        {"wizardOpen", 0xf08e},         // external-link
        {"wizardOther", 0xf074},        // random
        {"wizardLinked", 0xf108},       // desktop
        {"wizardServices", 0xf00b},     // th-list
        {"wizardEdit", 0xf040},         // pencil
        {"wizardAddAnyway", 0xf067},    // plus
        {"wizardTrust", 0xf132},        // shield
        {"wizardTrustConfirm", 0xf09c}, // unlock
        {"wizardForget", 0xf12d},       // eraser
        {"wizardHelp", 0xf059},         // question-circle
        {"wizardMenu", 0xf0dc},         // sort
        // Preferences
        {"prefsPage", 0xf009},          // th-large
        {"prefsRows", 0xf0dc},          // sort
        {"prefsStep", 0xf07e},          // arrows-h
        {"prefsToggle", 0xf205},        // toggle-on
        {"prefsActivate", 0xf054},      // chevron-right
        {"prefsEnable", 0xf28b},        // pause-circle
        {"prefsMove", 0xf07d},          // arrows-v
        {"prefsRemove", 0xf1f8},        // trash
        {"prefsEditProposal", 0xf040},  // pencil
        {"prefsRemoveConfirm", 0xf1f8}, // trash
        {"prefsHelp", 0xf059},          // question-circle
        {"prefsClose", 0xf00d},         // times
        {"prefsRemoveData", 0xf096},    // square-o
        // The pages of Preferences as icons in a narrow window's head
        // (places, not actions: no key of keytable, the number without a
        // Nerd Font).
        {"prefsPageGeneral", 0xf1de, true},      // sliders
        {"prefsPageMessageList", 0xf03a, true},  // list
        {"prefsPageAccounts", 0xf007, true},     // user
        {"prefsPageIntegrations", 0xf1e6, true}, // plug
        {"prefsPageSync", 0xf0ee, true},         // cloud-upload
        {"prefsPageRules", 0xf0b0, true},        // filter
        {"prefsPageCalendar", 0xf073, true},     // calendar
        {"prefsPageContacts", 0xf2b9, true},     // address-book
        {"prefsPageSecurity", 0xf023, true},     // lock
        {"prefsPageAi", 0xf0d0, true},           // magic
        {"prefsPageBoard", 0xf0db, true},        // columns
        // The message window
        {"msgReply", 0xf112},            // reply
        {"msgReplyAll", 0xf122},         // reply-all
        {"msgForward", 0xf064},          // share
        {"msgArchive", 0xf187},          // archive
        {"msgTrash", 0xf1f8},            // trash
        {"msgStar", 0xf005},             // star
        {"msgUnread", 0xf0e0},           // envelope
        {"msgChangeStatus", 0xf0ec},     // exchange
        {"msgAssistant", 0xe370},        // sparkles: the ✦ Assistant menu
        {"msgPrint", 0xf02f},            // print
        {"msgLoadImages", 0xf03e},       // picture-o
        {"msgTrustSender", 0xf234},      // user-plus
        {"msgDownloadPictures", 0xf019}, // download
        {"msgQuoted", 0xf10d},           // quote-left
        {"msgAddresses", 0xf1fa},        // at
        {"msgAddressMore", 0xf2bb},      // address-card
        {"msgUnsubscribe", 0xf1f6},      // bell-slash
        {"msgPage", 0xf07d},             // arrows-v
        {"msgHelp", 0xf059},             // question-circle
        {"msgClose", 0xf00d},            // times
        {"msgQuestion", 0xf00d},         // times
        {"msgMenu", 0xf0dc},             // sort
        {"msgQuestionConfirm", 0xf00c},  // check
        // Hints whose key no entry of keytable owns.
        {"back", 0xf053},               // chevron-left: a narrow window's Back
        {"cancel", 0xf00d, true},       // times: Esc of a sheet or a window
        {"nextField", 0xf11c, true},    // keyboard-o: Tab, a key to know, not a button
        {"insertLink", 0xf0c1, true},   // link: Enter in the link's prompt
        {"searchScope", 0xf140, true},  // bullseye: Tab in the search field
        {"addAccount", 0xf0e0, true},   // envelope: Enter on the welcome page (a mail account)
        {"saveSettings", 0xf0c7, true}, // floppy-o: Enter in a Jira account's settings
        {"prefsAdd", 0xf067, true},     // plus: Add… of a service in Preferences → Integrations (Enter)
        {"prefsEdit", 0xf040, true},    // pencil: Edit… of a connected service there (Enter)
        // The kind of a row of Preferences → Accounts and Integrations.
        {"serviceMail", 0xf0e0, true},     // envelope: a mail account
        {"serviceJira", 0xf0ae, true},     // tasks
        {"serviceCalendar", 0xf073, true}, // calendar: CalDAV
        {"serviceCrm", 0xf2bb, true},      // address-card: eWay-CRM
        {"serviceStorage", 0xf0c2, true},  // cloud: Nextcloud, WebDAV
        {"serviceAi", 0xe370, true},       // sparkles, as the Assistant: an AI provider, ChatGPT, Claude
        {"checked", 0xf046, true},      // check-square-o: a check that is on
        {"unchecked", 0xf096, true},    // square-o: a check that is off
        {"pick", 0xf0dc, true},         // sort: j k in a picker
        {"choose", 0xf00c, true},       // check: Enter in a picker
        {"alternative", 0xf1f8, true},  // trash: the third answer of a question (Discard)
        // The Calendar's header (calendar.KeyFor's keys, not keytable's).
        {"calToday", 0xf274, true},    // calendar-check-o: Today (Ctrl+T)
        {"calPrevious", 0xf053, true}, // chevron-left: the previous range (Ctrl+←)
        {"calNext", 0xf054, true},     // chevron-right: the next range (Ctrl+→)
        {"calNewEvent", 0xf067, true}, // plus: New Event (Ctrl+Shift+N)
        // The event's detail and the event editor (their keys are
        // calendar.KeyFor's and the editor's, not keytable's).
        {"calClose", 0xf00d, true},      // times: close the detail (Esc)
        {"calEdit", 0xf040, true},       // pencil: Edit (Enter in the detail)
        {"calRemove", 0xf1f8, true},     // trash: Delete / Remove from Calendar (Delete)
        {"calFindTime", 0xf0d0, true},   // magic: Find Another Time
        {"calJoin", 0xf03d, true},       // video-camera: Join Video Call
        {"calShowAll", 0xf0c0, true},    // users: Show All N Attendees
        {"calInvitation", 0xf0e0, true}, // envelope: Show Invitation in Mail
        {"calAnswer", 0xf00c, true},     // check: an answer of a calendar question
        {"calFindSlot", 0xf0d0, true},   // magic: Next Free Slot in the editor
        {"calAttach", 0xf0c6, true},     // paperclip: Attach in the editor
        {"calReload", 0xf021, true},     // refresh: Reload Event after a conflict
        {"calDelete", 0xf1f8, true},     // trash: the editor's Delete
        {"calSave", 0xf0c7, true},       // floppy-o: the editor's Save (Ctrl+Enter)
        // Signed mail (signature.go, signature_details.go,
        // preferences_security.go): a verdict's icon by its style, and the
        // import sheet's buttons.
        {"sigGood", 0xf0a3, true},       // certificate: a valid signature
        {"sigGoodSeen", 0xf132, true},   // shield: valid, its key found and not confirmed
        {"sigWarning", 0xf071, true},    // exclamation-triangle: a warning verdict
        {"sigBad", 0xf05e, true},        // ban: a bad signature
        {"sigNeutral", 0xf059, true},    // question-circle: nothing to say of it
        {"sigImport", 0xf019, true},     // download: Import of the pasted key (Ctrl+Enter)
        {"sigChooseFile", 0xf07c, true}, // folder-open: Choose File…
        // Bulk mail (bulk.go bulkIcons): the strip's icon by its kind.
        {"bulkNewsletter", 0xf0a1, true},   // bullhorn: mail-send-symbolic, bulk mail
        {"bulkList", 0xf0c0, true},         // users: system-users-symbolic, a mailing list
        {"bulkAutomated", 0xf013, true},    // cog: applications-system-symbolic, automated
        {"bulkJunk", 0xf071, true},         // exclamation-triangle: dialog-warning-symbolic
        {"bulkUnsubscribed", 0xf00c, true}, // check: object-select-symbolic, unsubscribed
        // The mail rules (preferences_rules.go, rules_editor.go): a rule
        // that sends mail, and the editor's Save.
        {"ruleOutgoing", 0xf1d8, true}, // paper-plane: mail-send-symbolic of a rule's row
        {"ruleSave", 0xf0c7, true},     // floppy-o: the rule editor's Save (Enter)
        // The Board's keys on a case (keytable Section::Board).
        {"boardArchive", 0xf187}, // archive
        {"boardTrash", 0xf1f8},   // trash
        {"boardDone", 0xf00c},    // check: Mark as Done
        {"boardRemind", 0xf017},  // clock-o: Remind…
        {"boardMenu", 0xf141},    // ellipsis-h: More Actions
        // Contacts of the main window, and the Contacts window's keys
        // (keytable Section::Contacts).
        {"contacts", 0xf2b9},                // address-book
        {"contactsSearch", 0xf002},          // search
        {"contactsRows", 0xf0dc},            // sort
        {"contactsBooks", 0xf02d},           // book
        {"contactsNew", 0xf234},             // user-plus: New Contact
        {"contactsEdit", 0xf040},            // pencil
        {"contactsSave", 0xf00c},            // check: Done
        {"contactsDelete", 0xf1f8},          // trash: Delete Contact…
        {"contactsWrite", 0xf0e0},           // envelope: Write Email
        {"contactsShowMail", 0xf003},        // envelope-o: Show Mail
        {"contactsCopy", 0xf0c5},            // files-o: Copy
        {"contactsRow", 0xf0ca},             // list-ul: the detail's rows
        {"contactsAllow", 0xf084},           // key: Allow… of the consent banner
        {"contactsTurnOn", 0xf021},          // refresh: Turn On of the sync offer
        {"contactsNotNow", 0xf00d},          // times: Not Now
        {"contactsPreferences", 0xf013},     // cog
        {"contactsHelp", 0xf059},            // question-circle
        {"contactsClose", 0xf00d},           // times: Cancel, Close
        {"contactsQuestion", 0xf00d},        // times
        {"contactsQuestionConfirm", 0xf00c}, // check
        // The Board's page (its keys are its own, not keytable's).
        {"boardClose", 0xf00d, true},   // times: close the panel or the pushed detail (Esc)
        {"boardReopen", 0xf0e2, true},     // undo: Move Back to Board (d on a done case)
        {"boardShowInMail", 0xf0e0, true}, // envelope: Show in Mail
        {"boardUnstar", 0xf006, true},     // star-o: Unstar
        {"boardPromise", 0xf096, true},    // square-o: a promise's tick (Mark Done)
        {"boardAccount", 0xf0c0, true}, // users: the account filter (a)
        {"boardFilter", 0xf0b0, true},  // filter: a narrow List's filter (h l)
        {"boardWhy", 0xf059, true},     // question-circle: Why is this here? (w)
        {"boardRetry", 0xf021, true},   // refresh: Try Again of the conversation
        {"boardReply", 0xf112, true},          // reply: Reply on a case (the compose window)
        {"boardComment", 0xf075, true},        // comment: Comment on an issue tracker's case
        {"boardDiscard", 0xf1f8, true},        // trash: Discard of the samples' suggested reply
        {"boardAddToCalendar", 0xf073, true},  // calendar: Add to Calendar… of a deadline
        {"boardShowInCalendar", 0xf274, true}, // calendar-check-o: In Calendar, Show in Calendar
        {"boardOpenCalendar", 0xf073, true},   // calendar: Open Calendar › of the Today page
        {"boardAddToTasks", 0xf0ae, true},     // tasks: Add to Tasks… of a to-do, To Tasks… of a deadline
        {"boardOpenTasks", 0xf0ae, true},      // tasks: N overdue › of the Today page's tasks
        {"boardRespond", 0xf0e0, true},        // envelope: Respond to an invitation of today
        {"boardTriage", 0xf0d0, true},         // magic: Triage the board (the header)
        {"boardStop", 0xf04d, true},           // stop: Stop the triage or Suggest Reply
        {"boardSignIn", 0xf090, true},         // sign-in: Sign In to Claude Code
        {"boardInstall", 0xf019, true},        // download: Get Claude Code…
        {"boardSuggest", 0xf0d0, true},        // magic: Suggest Reply
        // The Assistant's panel (In App; its keys are its own).
        {"assistantNew", 0xf044, true},          // pencil-square-o: New Conversation
        {"assistantProfile", 0xf007, true},      // user: What the Assistant Knows About You
        {"assistantRemove", 0xf00d, true},       // times: Remove the context
        {"assistantAdd", 0xf067, true},          // plus: Add to Conversation
        {"assistantCancel", 0xf05e, true},       // ban: Cancel the action that waits (Esc)
        {"assistantSend", 0xf1d8, true},         // paper-plane: Send (Enter)
        {"assistantStop", 0xf04d, true},         // stop: Stop (Enter while it runs)
        {"assistantHide", 0xf00d, true},         // times: Hide the panel (Alt+A)
        {"assistantRetry", 0xf021, true},        // refresh: Try Again
        {"assistantSignIn", 0xf090, true},       // sign-in: Sign In…
        {"assistantInstall", 0xf019, true},      // download: Get Claude Code…
        {"assistantOpenDraft", 0xf040, true},    // pencil: Open Draft
        {"assistantSave", 0xf00c, true},         // check: Save a proposal
        {"assistantEdit", 0xf044, true},         // pencil-square-o: Edit… a proposal
        {"assistantDismiss", 0xf00d, true},      // times: Dismiss a proposal
        {"assistantAll", 0xf01c, true},          // inbox: the context is all mail
        {"assistantMessage", 0xf0e0, true},      // envelope: the context is a message
        {"assistantConversation", 0xf086, true}, // comments: the context is a conversation
        {"assistantSeveral", 0xf0c5, true},      // files-o: the context is several messages
        // The panel's calendar parts (assistant_calendar.go).
        {"assistantShowInCalendar", 0xf073, true}, // calendar: Show in Calendar, a calendar card
        {"assistantEventCalendar", 0xf133, true},  // calendar-o: the calendar of proposed events
        {"assistantAddEvent", 0xf271, true},       // calendar-plus-o: Add to Calendar
        {"assistantDatesOpen", 0xf0d7, true},      // caret-down: the dates of a proposed event, unfolded
        {"assistantDatesClosed", 0xf0da, true},    // caret-right: the dates of a proposed event, folded
        // The panel's card of proposed tasks (assistant_tasks.go).
        {"assistantAddTask", 0xf0ae, true},     // tasks: Add to Tasks, the card's mark
        {"assistantTaskList", 0xf03a, true},    // list: the list of proposed tasks
        {"assistantShowInTasks", 0xf046, true}, // check-square-o: Show in Tasks
        // The compose window's writing row and rewrite (part 3).
        {"assistantWrite", 0xf062, true},   // arrow-up: send the instruction (Enter in the field)
        {"assistantDiscard", 0xf1f8, true}, // trash: Discard the answer, or close the rewrite (Esc)
        // The glyphs of a state, where a toggle's icon shows it.
        {"unstarred", 0xf006, true},    // star-o: s on a message without its star
        {"expandAll", 0xf065, true},    // expand: Expand All, every card folded
        {"threadLayout", 0xf03a, true}, // list: Show as Thread, the chat on show
        {"hideQuoted", 0xf070, true},   // eye-slash: Hide Quoted Text, the history on show
    };
    return all;
}

const QHash<QString, QString> &byId() {
    static const QHash<QString, QString> map = [] {
        QHash<QString, QString> out;
        for (const Icon &icon : table())
            out.insert(QString::fromLatin1(icon.id), QString(QChar(icon.glyph)));
        return out;
    }();
    return map;
}

} // namespace

QString glyph(const QString &id) {
    return byId().value(id);
}

QStringList extraIds() {
    QStringList out;
    for (const Icon &icon : table()) {
        if (icon.extra)
            out.append(QString::fromLatin1(icon.id));
    }
    return out;
}

QStringList ids() {
    QStringList out;
    for (const Icon &icon : table())
        out.append(QString::fromLatin1(icon.id));
    return out;
}

QString nerdFamily(const QStringList &families, const QString &monospace) {
    const auto nerd = [](const QString &family) {
        return family.contains(QLatin1String("Nerd Font"), Qt::CaseInsensitive)
               || family.endsWith(QLatin1String(" NF"), Qt::CaseSensitive)
               || family.contains(QLatin1String(" NF "), Qt::CaseSensitive);
    };
    if (!monospace.isEmpty() && nerd(monospace) && families.contains(monospace))
        return monospace;
    QString first;
    for (const QString &family : families) {
        if (!nerd(family))
            continue;
        if (family.startsWith(QLatin1String("Symbols Nerd Font"), Qt::CaseInsensitive))
            return family;
        if (first.isEmpty())
            first = family;
    }
    return first;
}

QString systemFamily() {
    const QFont monospace(QStringLiteral("monospace"));
    return nerdFamily(QFontDatabase::families(), QFontInfo(monospace).family());
}

} // namespace actionicons

ActionStyle::ActionStyle(malachi::Settings *settings, bool mayAsk, const QString &iconFamily, bool devBuild,
                         QObject *parent)
    : QObject(parent), m_settings(settings), m_mayAsk(mayAsk), m_devBuild(devBuild), m_family(iconFamily) {
    if (m_devBuild)
        m_settings->holdActionDisplayForRun();
    connect(m_settings, &malachi::Settings::actionDisplayChanged, this, &ActionStyle::iconsChanged);
}

bool ActionStyle::icons() const {
    return !m_family.isEmpty() && m_settings->actionDisplay() == QLatin1String(malachi::Settings::ActionDisplayIcons);
}

void ActionStyle::offer() {
    if (m_offered)
        return;
    m_offered = true;
    if (m_mayAsk && !m_family.isEmpty() && (m_devBuild || !m_settings->actionDisplayChosen()))
        setAsking(true);
}

void ActionStyle::ask() {
    m_offered = true;
    setAsking(true);
}

void ActionStyle::choose(const QString &display) {
    if (display != QLatin1String(malachi::Settings::ActionDisplayText)
        && display != QLatin1String(malachi::Settings::ActionDisplayIcons))
        return;
    m_settings->setActionDisplay(display);
    setAsking(false);
}

void ActionStyle::setAsking(bool on) {
    if (on == m_asking)
        return;
    m_asking = on;
    emit askingChanged();
}
