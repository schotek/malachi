// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "keytable.h"

#include <QKeySequence>

#include <cstring>

namespace keytable {

const QList<Entry> &entries() {
    using S = Section;
    using L = Label;
    // A Msgid text is looked up in the shared catalog (po/) and, for the
    // texts only this client has, in its own (omarchy/po): every name in
    // the sheet is translated.
    static const QList<Entry> table = {
        {"messages", S::Move, "j  k  ↓  ↑", "j", {"J", "K", "Down", "Up"}, L::Msgid, "Messages"},
        {"folders", S::Move, "J  K", "J", {"Shift+J", "Shift+K", "Alt+Down", "Alt+Up"}, L::Msgid, "Folders"},
        {"expand", S::Move, "→  l", "l", {"Right", "L"}, L::Msgid, "Expand"},
        {"collapse", S::Move, "←  h", "h", {"Left", "H"}, L::Msgid, "Collapse"},
        {"selectMore", S::Move, "Shift+↓  Shift+↑", "Shift+↓", {"Shift+Down", "Shift+Up"}, L::Msgid, "Select more"},
        {"select", S::Move, "x", "x", {"X"}, L::Msgid, "Select or not"},
        {"selectAll", S::Move, "Ctrl+A", "Ctrl+A", {"Ctrl+A"}, L::Msgid, "Select all"},
        {"page", S::Move, "Space  Shift+Space", "Space", {"Space", "Shift+Space"}, L::Msgid, "A page down, a page up"},
        {"goOn", S::Move, "Enter", "Enter", {"Return", "Enter"}, L::Msgid, "Go on, go back"},
        {"back", S::Move, "Esc", "Esc", {"Escape"}, L::Msgid, "Back"},
        // The yes of the question on the window (Move to Trash?, Mark as
        // junk?, Empty Trash?, Cancel sending?, Forward without the
        // attachments?, Open This Link?). Enter cancels each of them, the
        // default answer of the GTK client's dialogs (widget.ConfirmDestructive).
        {"questionConfirm", S::Move, "Ctrl+Enter", "Ctrl+Enter", {"Ctrl+Return", "Ctrl+Enter"}, L::Msgid,
         "Do what the question asks; Enter cancels it", true, true},

        {"archive", S::Messages, "a", "a", {"A"}, L::Msgid, "Archive"},
        {"trash", S::Messages, "d  Del", "d", {"D", "#", "Delete"}, L::Msgid, "Move to Trash"},
        {"junk", S::Messages, "!", "!", {"!"}, L::Msgid, "Mark as Junk"},
        {"moveTo", S::Messages, "v", "v", {"V"}, L::Msgid, "Move To"},
        {"markUnread", S::Messages, "u", "u", {"U"}, L::Msgid, "Mark as _Unread"},
        {"markRead", S::Messages, "U", "U", {"Shift+U"}, L::Msgid, "Mark as _Read"},
        {"toggleFlag", S::Messages, "s", "s", {"S"}, L::Msgid, "Star"},
        {"newMessage", S::Messages, "Ctrl+N", "Ctrl+N", {"Ctrl+N"}, L::Msgid, "New Message"},
        {"reply", S::Messages, "r", "r", {"R"}, L::Msgid, "Reply"},
        {"replyAll", S::Messages, "R", "R", {"Shift+R"}, L::Msgid, "Reply All"},
        {"forward", S::Messages, "f", "f", {"F"}, L::Msgid, "Forward"},
        {"editDraft", S::Messages, "e", "e", {"E"}, L::Msgid, "Edit the draft"},
        {"retry", S::Messages, "t", "t", {"T"}, L::Msgid, "Send again (Outbox)"},
        {"menu", S::Messages, "m  Menu", "m", {"M", "Menu", "Shift+F10"}, L::Msgid, "More Actions"},
        // The Change Status menu of a Jira issue (the status pill of its
        // card; GTK and macOS have no key for it).
        {"changeStatus", S::Messages, "T", "T", {"Shift+T"}, L::Msgid, "Change Status"},
        {"undo", S::Messages, "Ctrl+Z", "Ctrl+Z", {"Ctrl+Z"}, L::Msgid, "Undo"},
        // The ✦ Assistant menu (assistant.go; GTK and macOS have no key
        // for it): the selection handed to Claude Code.
        {"assistant", S::Messages, "A", "A", {"Shift+A"}, L::Msgid, "Assistant"},
        // The Assistant's panel of In App (GTK's assistant_panel_button,
        // which has no key): shown or folded, while In App is chosen; in
        // the Calendar it is ✦ of its header (calendar_assistant_button),
        // the same panel beside the Calendar.
        {"assistantPanel", S::Messages, "Alt+A", "Alt+A", {"Alt+A"}, L::Msgid, "Show Assistant"},

        {"loadImages", S::Reading, "p", "p", {"P"}, L::LoadImages, ""},
        {"trustSender", S::Reading, "P", "P", {"Shift+P"}, L::TrustSender, ""},
        {"downloadPictures", S::Reading, "D", "D", {"Shift+D"}, L::DownloadPictures, ""},
        {"quoted", S::Reading, ".", ".", {"."}, L::Msgid, "Show Quoted Text"},
        // The strip of bulk mail (GTK bulk.go, whose button has no key):
        // Unsubscribe or Leave List of the message on show, of the newest
        // member that offers it in a conversation; it asks first.
        {"unsubscribe", S::Reading, "n", "n", {"N"}, L::Msgid, "_Unsubscribe"},
        // A conversation: its cards folded or unfolded at once, and the
        // switch between the cards and the chat (the strip over it).
        {"foldAll", S::Reading, "z", "z", {"Z"}, L::Msgid, "Fold or unfold every card"},
        {"chatLayout", S::Reading, "c", "c", {"C"}, L::Msgid, "The conversation as a chat or as cards"},
        {"open", S::Reading, "o", "o", {"O"}, L::Msgid, "Open an attachment"},
        {"saveAs", S::Reading, "O", "O", {"Shift+O"}, L::Msgid, "Save Attachment"},
        {"saveAll", S::Reading, "Ctrl+Shift+S", "Ctrl+Shift+S", {"Ctrl+Shift+S"}, L::SaveAll, ""},
        // The header's addresses (GTK's address chips, addresses.go and
        // contacts_chips.go, which have no key): one picked, its menu
        // (Copy Address, New Message, Show Contact or Add to Contacts…);
        // More Details… while Add to Contacts… is open, which names it.
        {"addresses", S::Reading, "@", "@", {"@"}, L::Msgid, "Addresses of the message"},
        {"addressMore", S::Reading, "Ctrl+D", "Ctrl+D", {"Ctrl+D"}, L::Msgid, "More Details…", false},

        // The quick-reply bar. Its keys but the first act while its field
        // has the keyboard.
        {"quickReply", S::Reply, "i", "i", {"I"}, L::Msgid, "Write a quick reply"},
        {"quickSend", S::Reply, "Ctrl+Enter", "Ctrl+Enter", {"Ctrl+Return", "Ctrl+Enter"}, L::Msgid, "_Send"},
        {"quickMode", S::Reply, "Ctrl+M", "Ctrl+M", {"Ctrl+M"}, L::Msgid, "Reply or Reply All"},
        {"quickWindow", S::Reply, "Ctrl+O", "Ctrl+O", {"Ctrl+O"}, L::Msgid, "Open in a Window"},
        {"quickForward", S::Reply, "Ctrl+Shift+F", "Ctrl+Shift+F", {"Ctrl+Shift+F"}, L::Msgid, "Forward…"},

        {"search", S::List, "/  Ctrl+F", "/", {"/", "Ctrl+F"}, L::Msgid, "Search"},
        // The search in the user's own words (GTK search_ownwords.go:
        // Alt+Enter in the search field): while the search is on and the
        // one-shot requests of In App can run.
        {"searchOwnWords", S::List, "Alt+Enter", "Alt+Enter", {"Alt+Return", "Alt+Enter"}, L::Msgid,
         "Search in Your Own Words"},
        {"filter", S::List, "F", "F", {"Shift+F"}, L::Msgid, "Filter"},
        {"group", S::List, "G", "G", {"Shift+G"}, L::Msgid, "Group by Conversation"},
        {"checkMail", S::List, "Ctrl+R", "Ctrl+R", {"Ctrl+R"}, L::Msgid, "Check for New Mail"},
        {"folderMenu", S::List, "M", "M", {"Shift+M"}, L::Msgid, "Folder menu"},

        {"mail", S::General, "1  Ctrl+1", "1", {"1", "Ctrl+1"}, L::Msgid, "Show Mail"},
        {"board", S::General, "2  Ctrl+2", "2", {"2", "Ctrl+2"}, L::Msgid, "Show Board"},
        {"calendar", S::General, "3  Ctrl+3", "3", {"3", "Ctrl+3"}, L::Msgid, "Show Calendar"},
        {"help", S::General, "?", "?", {"?"}, L::Msgid, "Shortcuts"},
        {"preferences", S::General, "Ctrl+,", "Ctrl+,", {"Ctrl+,"}, L::Msgid, "Preferences"},
        // The welcome page of a window without any account: the Jira
        // assistant instead of the mail one (Enter).
        {"addJira", S::General, "Ctrl+J", "Ctrl+J", {"Ctrl+J"}, L::Msgid, "Add _Jira Account…"},
        // The button of the banner over the list (Sign In, Edit Account…).
        {"banner", S::General, "b", "b", {"B"}, L::Msgid, "The banner's action"},
        // The accounts and their state, as the status line's popover lists
        // them (status.go).
        {"accountStates", S::General, "S", "S", {"Shift+S"}, L::Msgid, "Accounts and their state"},
        {"quit", S::General, "q", "q", {"Q"}, L::Msgid, "_Quit"},
        // Contacts (GTK app.contacts, the main menu's and the header's
        // Contacts button, which has no key there): Ctrl+Shift+B, the
        // address book's key of the other mail clients.
        {"contacts", S::General, "Ctrl+Shift+B", "Ctrl+Shift+B", {"Ctrl+Shift+B"}, L::Msgid, "Contacts"},
        // Print (print.go win.print, PrintAccel): in Mail the selection, in
        // the Calendar the selected event or the day; never on the Board.
        {"print", S::General, "Ctrl+P", "Ctrl+P", {"Ctrl+P"}, L::Msgid, "Print"},

        // --- the compose window (qml/ComposePane.qml, also the Board's
        // suggested reply while the keyboard is in it). Its keys go with
        // Ctrl: a letter alone is text there.
        {"send", S::Compose, "Ctrl+Enter", "Ctrl+Enter", {"Ctrl+Return", "Ctrl+Enter"}, L::Msgid, "_Send"},
        {"save", S::Compose, "Ctrl+S", "Ctrl+S", {"Ctrl+S"}, L::Msgid, "_Save Draft"},
        {"attach", S::Compose, "Ctrl+Shift+A", "Ctrl+Shift+A", {"Ctrl+Shift+A"}, L::Msgid, "Attach Files"},
        {"picture", S::Compose, "Ctrl+Shift+P", "Ctrl+Shift+P", {"Ctrl+Shift+P"}, L::Msgid, "Insert Image"},
        {"removeAttachment", S::Compose, "Ctrl+Shift+R", "Ctrl+Shift+R", {"Ctrl+Shift+R"}, L::Msgid, "Remove an attachment"},
        {"ccBcc", S::Compose, "Ctrl+Shift+C", "Ctrl+Shift+C", {"Ctrl+Shift+C"}, L::Msgid, "Cc/Bcc"},
        // A comment on a service-desk issue: a reply to the customer or an
        // internal note (GTK: a toggle group in the comment's header).
        {"visibility", S::Compose, "Ctrl+Shift+N", "Ctrl+Shift+N", {"Ctrl+Shift+N"}, L::Msgid,
         "A reply to the customer or an internal note"},
        {"from", S::Compose, "Ctrl+Shift+F", "Ctrl+Shift+F", {"Ctrl+Shift+F"}, L::Msgid, "Choose who it is from"},
        {"toRecipients", S::Compose, "Ctrl+Shift+T", "Ctrl+Shift+T", {"Ctrl+Shift+T"}, L::Msgid, "To the recipients"},
        {"toText", S::Compose, "Ctrl+Shift+E", "Ctrl+Shift+E", {"Ctrl+Shift+E"}, L::Msgid, "To the text"},
        {"include", S::Compose, "Ctrl+Shift+I", "Ctrl+Shift+I", {"Ctrl+Shift+I"}, L::Include, ""},
        {"quote", S::Compose, "Ctrl+Shift+Q", "Ctrl+Shift+Q", {"Ctrl+Shift+Q"}, L::Msgid, "Show or hide the quoted message"},
        {"discard", S::Compose, "Ctrl+Shift+D", "Ctrl+Shift+D", {"Ctrl+Shift+D"}, L::Msgid, "Discard"},
        {"closeDiscard", S::Compose, "Ctrl+D", "Ctrl+D", {"Ctrl+D"}, L::Msgid, "Discard, when closing asks"},
        // The yes of the question of discarding the draft (Enter cancels
        // it, as in GTK). The question on closing has Save Draft as its
        // default answer, and Enter saves there.
        {"composeQuestionConfirm", S::Compose, "Ctrl+Enter", "Ctrl+Enter", {"Ctrl+Return", "Ctrl+Enter"}, L::Msgid,
         "Discard, with its question open; Enter cancels it", true, true},
        // The assistant's writing row and its rewrite (GTK compose/write.go
        // and rewrite.go, which have no keys), while the one-shot requests
        // of In App can run, never for a comment: the Assistant button (the
        // rewrite with text, the field without), the row's field, the
        // answer's Replace and Try Again, the rewrite's Insert Below and
        // its four ready-made rewrites. Esc stops a request or drops its
        // answer before it closes the window.
        {"composeAssistant", S::Compose, "Ctrl+Shift+W", "Ctrl+Shift+W", {"Ctrl+Shift+W"}, L::Msgid, "Assistant"},
        {"composeInstruction", S::Compose, "Ctrl+Shift+L", "Ctrl+Shift+L", {"Ctrl+Shift+L"}, L::Msgid,
         "To the assistant's field"},
        {"composeReplace", S::Compose, "Ctrl+Shift+Enter", "Ctrl+Shift+Enter", {"Ctrl+Shift+Return", "Ctrl+Shift+Enter"},
         L::Msgid, "Replace"},
        {"composeInsertBelow", S::Compose, "Ctrl+Shift+B", "Ctrl+Shift+B", {"Ctrl+Shift+B"}, L::Msgid, "Insert Below"},
        {"composeRetry", S::Compose, "Ctrl+Shift+G", "Ctrl+Shift+G", {"Ctrl+Shift+G"}, L::Msgid, "Try Again"},
        {"rewritePresets", S::Compose, "Alt+1  Alt+2  Alt+3  Alt+4", "Alt+1", {"Alt+1", "Alt+2", "Alt+3", "Alt+4"}, L::Msgid,
         "A ready-made rewrite"},
        {"composeHelp", S::Compose, "F1  Ctrl+/", "F1", {"F1", "Ctrl+/"}, L::Msgid, "Shortcuts"},
        {"close", S::Compose, "Esc", "Esc", {"Escape"}, L::Msgid, "Close"},
        // A menu or a question on the window: its rows and its answer.
        {"composeMenu", S::Compose, "↓  ↑  Enter", "Enter", {"Down", "Up", "J", "K", "Return", "Enter"}, L::Msgid, "In a menu or a question", false},

        {"formatting", S::Formatting, "Ctrl+Shift+M", "Ctrl+Shift+M", {"Ctrl+Shift+M"}, L::Msgid, "Formatting"},
        {"bold", S::Formatting, "Ctrl+B", "Ctrl+B", {"Ctrl+B"}, L::Msgid, "Bold (Ctrl+B)"},
        {"italic", S::Formatting, "Ctrl+I", "Ctrl+I", {"Ctrl+I"}, L::Msgid, "Italic (Ctrl+I)"},
        {"underline", S::Formatting, "Ctrl+U", "Ctrl+U", {"Ctrl+U"}, L::Msgid, "Underline (Ctrl+U)"},
        {"bullets", S::Formatting, "Ctrl+Shift+8", "Ctrl+Shift+8", {"Ctrl+Shift+8"}, L::Msgid, "Bulleted List"},
        {"numbers", S::Formatting, "Ctrl+Shift+7", "Ctrl+Shift+7", {"Ctrl+Shift+7"}, L::Msgid, "Numbered List"},
        {"blockquote", S::Formatting, "Ctrl+Shift+9", "Ctrl+Shift+9", {"Ctrl+Shift+9"}, L::Msgid, "Quote"},
        {"link", S::Formatting, "Ctrl+K", "Ctrl+K", {"Ctrl+K"}, L::Msgid, "Insert Link"},
        {"clear", S::Formatting, "Ctrl+\\", "Ctrl+\\", {"Ctrl+\\"}, L::Msgid, "Clear Formatting"},

        // --- the account assistant (qml/WizardWindow.qml). Its fields take
        // letters, so its keys go with Ctrl; Tab walks the fields.
        {"wizardNext", S::Wizard, "Enter", "Enter", {"Return", "Enter"}, L::Msgid, "Next, Test Connection, Add"},
        {"wizardBack", S::Wizard, "Esc", "Esc", {"Escape"}, L::Msgid, "Back, or close"},
        {"wizardOpen", S::Wizard, "Ctrl+O", "Ctrl+O", {"Ctrl+O"}, L::Msgid, "Open the browser or Online Accounts"},
        {"wizardOther", S::Wizard, "Ctrl+Shift+O", "Ctrl+Shift+O", {"Ctrl+Shift+O"}, L::Msgid,
         "The other way: the browser, an app password"},
        {"wizardLinked", S::Wizard, "Ctrl+L", "Ctrl+L", {"Ctrl+L"}, L::Msgid, "An account of this computer"},
        {"wizardServices", S::Wizard, "Ctrl+Shift+S", "Ctrl+Shift+S", {"Ctrl+Shift+S"}, L::Msgid,
         "What else to sync from the account"},
        {"wizardEdit", S::Wizard, "Ctrl+E", "Ctrl+E", {"Ctrl+E"}, L::Msgid, "Edit the servers, or sign in again"},
        {"wizardAddAnyway", S::Wizard, "Ctrl+Shift+A", "Ctrl+Shift+A", {"Ctrl+Shift+A"}, L::Msgid, "Add the account anyway"},
        {"wizardTrust", S::Wizard, "Ctrl+T", "Ctrl+T", {"Ctrl+T"}, L::Msgid, "Trust the refused certificate"},
        // With the certificate question open: its Trust. A key of its own,
        // so that neither Enter (Cancel, the question's default answer, as
        // in the GTK client) nor a second Ctrl+T pins a certificate.
        {"wizardTrustConfirm", S::Wizard, "Ctrl+Enter", "Ctrl+Enter", {"Ctrl+Return", "Ctrl+Enter"}, L::Msgid,
         "Trust the certificate, with its question open", true, true},
        {"wizardForget", S::Wizard, "Ctrl+Shift+K", "Ctrl+Shift+K", {"Ctrl+Shift+K"}, L::Msgid,
         "Forget a pinned certificate"},
        {"wizardHelp", S::Wizard, "F1  Ctrl+/", "F1", {"F1", "Ctrl+/"}, L::Msgid, "Shortcuts"},
        // A menu on the window: its rows.
        {"wizardMenu", S::Wizard, "↓  ↑", "↓", {"Down", "Up"}, L::Msgid, "In a menu", false},

        // --- Preferences (qml/PreferencesWindow.qml). A field takes text
        // only in its own sheet (qml/TextSheet.qml: About You on the AI
        // page), which has the keyboard while it is open.
        {"prefsPage", S::Preferences, "1  2  3  4  5  6  7  8  9  0  Tab", "Tab", {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Tab", "Shift+Tab"},
         L::Msgid,
         "Another page"},
        {"prefsRows", S::Preferences, "j  k  ↓  ↑", "j", {"J", "K", "Down", "Up"}, L::Msgid, "Rows"},
        {"prefsStep", S::Preferences, "←  →  h  l", "←", {"Left", "Right", "H", "L"}, L::Msgid, "Change a choice or a number"},
        {"prefsToggle", S::Preferences, "Space", "Space", {"Space"}, L::Msgid, "Switch on or off"},
        {"prefsActivate", S::Preferences, "Enter", "Enter", {"Return", "Enter"}, L::Msgid, "Switch, or edit the account"},
        {"prefsEnable", S::Preferences, "E", "E", {"Shift+E"}, L::Msgid, "Pause or resume the account"},
        // An account, or a rule (preferences_rules.go: Ctrl+Up and
        // Ctrl+Down, Alt+Up and Alt+Down as the GTK rows take them).
        {"prefsMove", S::Preferences, "Ctrl+↑  Ctrl+↓  Alt+↑  Alt+↓", "Ctrl+↑", {"Ctrl+Up", "Ctrl+Down", "Alt+Up", "Alt+Down"},
         L::Msgid, "Move the account or the rule"},
        {"prefsRemove", S::Preferences, "Del", "Del", {"Delete"}, L::Msgid, "Remove the account or the sender"},
        // A note an assistant proposed (AI → Suggested by the Assistant):
        // its Edit… (Enter saves it, Del dismisses it).
        {"prefsEditProposal", S::Preferences, "e", "e", {"E"}, L::Msgid, "Edit the suggested note"},
        // The question of removing an account: its Remove (Enter cancels
        // it, the default answer of GTK's question).
        {"prefsRemoveConfirm", S::Preferences, "Ctrl+Enter", "Ctrl+Enter", {"Ctrl+Return", "Ctrl+Enter"}, L::Msgid,
         "Remove the account, with its question open; Enter cancels it", true, true},
        {"prefsHelp", S::Preferences, "?  F1", "?", {"?", "F1"}, L::Msgid, "Shortcuts"},
        {"prefsClose", S::Preferences, "Esc  q", "Esc", {"Escape", "Q"}, L::Msgid, "Close"},
        // The question of removing an account: its check box.
        {"prefsRemoveData", S::Preferences, "d", "d", {"D"}, L::Msgid, "Also delete the mail on this computer", false},

        // --- the message window (qml/MessageWindow.qml): the actions of
        // its message, with the main window's keys.
        {"msgReply", S::Message, "r", "r", {"R"}, L::Msgid, "Reply"},
        {"msgReplyAll", S::Message, "R", "R", {"Shift+R"}, L::Msgid, "Reply All"},
        {"msgForward", S::Message, "f", "f", {"F"}, L::Msgid, "Forward"},
        {"msgArchive", S::Message, "a", "a", {"A"}, L::Msgid, "Archive"},
        {"msgTrash", S::Message, "d  Del", "d", {"D", "#", "Delete"}, L::Msgid, "Move to Trash"},
        {"msgStar", S::Message, "s", "s", {"S"}, L::Msgid, "Star"},
        {"msgUnread", S::Message, "u", "u", {"U"}, L::Msgid, "Mark as _Unread"},
        {"msgChangeStatus", S::Message, "T", "T", {"Shift+T"}, L::Msgid, "Change Status"},
        {"msgAssistant", S::Message, "A", "A", {"Shift+A"}, L::Msgid, "Assistant"},
        // Print… of the message (message_window.go msg.print, Ctrl+P).
        {"msgPrint", S::Message, "Ctrl+P", "Ctrl+P", {"Ctrl+P"}, L::Msgid, "Print"},
        {"msgLoadImages", S::Message, "p", "p", {"P"}, L::LoadImages, ""},
        {"msgTrustSender", S::Message, "P", "P", {"Shift+P"}, L::TrustSender, ""},
        {"msgDownloadPictures", S::Message, "D", "D", {"Shift+D"}, L::DownloadPictures, ""},
        {"msgQuoted", S::Message, ".", ".", {"."}, L::Msgid, "Show Quoted Text"},
        {"msgUnsubscribe", S::Message, "n", "n", {"N"}, L::Msgid, "_Unsubscribe"},
        {"msgAddresses", S::Message, "@", "@", {"@"}, L::Msgid, "Addresses of the message"},
        {"msgAddressMore", S::Message, "Ctrl+D", "Ctrl+D", {"Ctrl+D"}, L::Msgid, "More Details…", false},
        {"msgPage", S::Message, "Space  Shift+Space", "Space", {"Space", "Shift+Space"}, L::Msgid, "A page down, a page up"},
        {"msgHelp", S::Message, "?  F1", "?", {"?", "F1"}, L::Msgid, "Shortcuts"},
        {"msgClose", S::Message, "Esc", "Esc", {"Escape"}, L::Msgid, "Close"},
        // A question on the window (Open This Link?, Move to Trash?): Enter
        // cancels it, its yes is a key of its own.
        {"msgQuestion", S::Message, "Enter", "Enter", {"Return", "Enter"}, L::Msgid, "Cancel the question", false},
        // The Change Status and Assistant menus on the window: their rows
        // (Enter picks one).
        {"msgMenu", S::Message, "j  k  ↓  ↑", "j", {"J", "K", "Down", "Up"}, L::Msgid, "In a menu", false},
        {"msgQuestionConfirm", S::Message, "Ctrl+Enter", "Ctrl+Enter", {"Ctrl+Return", "Ctrl+Enter"}, L::Msgid,
         "Do what the question asks; Enter cancels it", true, true},

        // The Board's keys on the selected case (board.BoardKeys), and its
        // context menu as the message's (m, Menu).
        {"boardArchive", S::Board, "e", "e", {"E"}, L::Msgid, "Archive"},
        {"boardTrash", S::Board, "Del", "Del", {"Delete"}, L::Msgid, "Delete"},
        {"boardDone", S::Board, "d", "d", {"D"}, L::Msgid, "Mark as Done or Move Back to Board"},
        {"boardRemind", S::Board, "r", "r", {"R"}, L::Msgid, "Remind…"},
        {"boardMenu", S::Board, "m  Menu", "m", {"M", "Menu"}, L::Msgid, "More Actions"},

        // --- the Contacts window (qml/ContactsWindow.qml, GTK
        // contacts_window.go, contacts_detail.go, contacts_form.go). A
        // letter acts while no field has the keyboard; the form's keys go
        // with Ctrl.
        {"contactsSearch", S::Contacts, "/  Ctrl+F", "/", {"/", "Ctrl+F"}, L::Msgid, "Search Contacts"},
        {"contactsRows", S::Contacts, "j  k  ↓  ↑", "j", {"J", "K", "Down", "Up"}, L::Msgid, "Rows"},
        {"contactsBooks", S::Contacts, "J  K", "J", {"Shift+J", "Shift+K"}, L::Msgid, "Address books"},
        {"contactsNew", S::Contacts, "Ctrl+N", "Ctrl+N", {"Ctrl+N"}, L::Msgid, "New Contact"},
        {"contactsEdit", S::Contacts, "e", "e", {"E"}, L::Msgid, "Edit"},
        {"contactsSave", S::Contacts, "Ctrl+Enter  Ctrl+S", "Ctrl+Enter", {"Ctrl+Return", "Ctrl+Enter", "Ctrl+S"}, L::Msgid,
         "Done"},
        {"contactsDelete", S::Contacts, "Del", "Del", {"Delete"}, L::Msgid, "Delete Contact…"},
        {"contactsWrite", S::Contacts, "w", "w", {"W"}, L::Msgid, "Write Email"},
        {"contactsShowMail", S::Contacts, "m", "m", {"M"}, L::Msgid, "Show Mail"},
        {"contactsCopy", S::Contacts, "c", "c", {"C"}, L::Msgid, "Copy"},
        // The detail's rows as a menu: an address writes to it, a number
        // is copied, a website opens after its question (detailRow).
        {"contactsRow", S::Contacts, "o", "o", {"O"}, L::Msgid, "Write to, copy or open a row"},
        // The banners over the list: Allow… of a consent banner, Turn On
        // and Not Now of a sync offer.
        {"contactsAllow", S::Contacts, "a", "a", {"A"}, L::Msgid, "Allow…"},
        {"contactsTurnOn", S::Contacts, "t", "t", {"T"}, L::Msgid, "Turn On"},
        {"contactsNotNow", S::Contacts, "n", "n", {"N"}, L::Msgid, "Not Now"},
        {"contactsPreferences", S::Contacts, "Ctrl+,", "Ctrl+,", {"Ctrl+,"}, L::Msgid, "Preferences"},
        {"contactsHelp", S::Contacts, "?  F1", "?", {"?", "F1"}, L::Msgid, "Shortcuts"},
        // Escape steps back: the question, the menu, the sheet, the form
        // (Cancel), the search, then the window.
        {"contactsClose", S::Contacts, "Esc", "Esc", {"Escape"}, L::Msgid, "Close"},
        // A question over the window (Delete Contact…, Discard Changes?,
        // Open This Link?, the conflict's Reload) and a menu: Enter is
        // its default answer (Cancel of one that destroys) or the row.
        {"contactsQuestion", S::Contacts, "Enter", "Enter", {"Return", "Enter"}, L::Msgid, "Cancel the question", false},
        {"contactsQuestionConfirm", S::Contacts, "Ctrl+Enter", "Ctrl+Enter", {"Ctrl+Return", "Ctrl+Enter"}, L::Msgid,
         "Do what the question asks; Enter cancels it", false, true},
    };
    return table;
}

const Entry *entry(const char *id) {
    for (const Entry &e : entries()) {
        if (std::strcmp(e.id, id) == 0)
            return &e;
    }
    return nullptr;
}

QString hint(const char *id) {
    const Entry *e = entry(id);
    return e ? QString::fromUtf8(e->hint) : QString();
}

QString written(const QString &sequence) {
    QStringList parts = sequence.split(QLatin1Char('+'));
    QString key = parts.takeLast();
    static const struct {
        const char *name;
        const char *written;
    } names[] = {{"Down", "↓"}, {"Up", "↑"}, {"Left", "←"}, {"Right", "→"}, {"Delete", "Del"}, {"Escape", "Esc"}, {"Return", "Enter"}};
    for (const auto &n : names) {
        if (key == QLatin1String(n.name))
            key = QString::fromUtf8(n.written);
    }
    if (key.size() == 1 && key.at(0).isLetter()) {
        // A letter alone is the small one; with Shift alone the capital.
        if (parts.isEmpty())
            return key.toLower();
        if (parts == QStringList{QStringLiteral("Shift")})
            return key.toUpper();
    }
    parts.append(key);
    return parts.join(QLatin1Char('+'));
}

const QList<FieldKeys> &fieldKeys() {
    static const QList<FieldKeys> keys = {
        // The search field: Enter searches, Tab switches the scope, Down
        // goes to the results, Escape closes the search.
        {"qml/MessageList.qml", {"Return", "Enter", "Tab", "Down", "Escape"}},
        // A row of recipients: Enter and Tab close an address or take a
        // suggestion, Backspace in an empty row removes the last capsule,
        // Down and Up walk the suggestions, Shift+Tab goes to the row
        // before, and a paste is split into addresses.
        {"qml/RecipientRow.qml", {"Return", "Enter", "Tab", "Backtab", "Backspace", "Down", "Up", "Paste"}},
        // The subject: Enter and Tab go on to the text, Shift+Tab back to
        // the recipients. The field of a link's address: Enter inserts it.
        // (The compose pane, of the compose window and of the Board's
        // suggested reply.)
        {"qml/ComposePane.qml", {"Return", "Enter", "Tab", "Backtab"}},
        // The assistant's row of a compose window: Enter in its field
        // sends the instruction (write.go); Enter in the rewrite's field
        // sends its words, or with none puts a finished answer in place
        // (rewrite.go customActivated).
        {"qml/ComposeAssistant.qml", {"Return", "Enter"}},
        // A choice of the account assistant (the security of a server):
        // Left and Right step through it.
        {"qml/ChoiceField.qml", {"Left", "Right"}},
        // A row of the Jira assistant and of a Jira account's settings (a
        // space, a switch, Replace Token…, an offered entry): Space
        // switches it or does it.
        {"qml/CheckRow.qml", {"Space"}},
        // The web storage assistant (its keys are its own): Enter goes on
        // or opens the chosen folder, Down and Up choose it, Backspace
        // goes up, Ctrl+N a new folder, Ctrl+T trusts a certificate,
        // Ctrl+Left goes back a page, Escape closes.
        {"qml/StorageWizardWindow.qml", {"Return", "Enter", "Down", "Up", "Backspace", "N", "T", "Left", "Escape"}},
        // An entry of a list of a Jira account's settings: Delete removes
        // it.
        {"qml/ListEditor.qml", {"Delete"}},
        // The Calendar's page: its search line (Return, Escape, the arrows
        // and Delete stay in the line), and the keys it hands to the
        // calendar's own table (calendar.KeyFor of the GTK client): the
        // letters A–Z and the digits 0–9 by their range; in the Tasks view
        // Space ticks the selected task off (tasks.Keys).
        {"qml/CalendarPage.qml", {"A", "Z", "0", "9", "Backspace", "Delete", "Down", "Up", "Left", "Right", "Return", "Enter", "Escape", "Space"}},
        // The Tasks view's quick-add row: Enter adds the task, Escape
        // hands the keys back to the list.
        {"qml/CalendarTasks.qml", {"Return", "Enter", "Escape"}},
        // The Board's page (the window hands it the keys its Shortcuts
        // leave): Down and Up (j k) walk the cases, Left and Right (h l)
        // the columns or the List's filters, a picks the account, w opens
        // the Why box; and the keys of its section of the table on the
        // selected case: e Archive, Delete, d Done, r Remind…, m and Menu
        // the case's menu; c the conversation as a chat or as cards.
        {"qml/BoardPage.qml", {"Down", "J", "Up", "K", "Left", "H", "Right", "L", "A", "W", "E", "Delete", "D", "R", "M", "Menu", "C"}},
        // The event editor: Ctrl+Enter saves (in the notes too, where Enter
        // is a new line), Ctrl+S saves when it may, Enter in the title is
        // Save, Escape closes; a menu is walked with j k or the arrows and
        // Enter, a question answered with Enter and Escape; Space opens a
        // menu button or switches All Day; in the attendees Enter makes
        // badges of the text, Backspace in an empty field removes the last
        // badge and a paste may hold several addresses.
        {"qml/EventEditorWindow.qml", {"Return", "Enter", "Escape", "S", "Down", "Up", "J", "K", "Space", "Backspace", "Paste"}},
        // The task editor: Ctrl+Enter saves, Enter in the title is Save,
        // Escape closes; a menu (list, reminder, importance) is walked with
        // j k or the arrows and Enter, opened with Space; a question is
        // answered with Enter and Ctrl+Enter.
        {"qml/TaskEditorWindow.qml", {"Return", "Enter", "Escape", "Down", "Up", "J", "K", "Space"}},
        // An hour, a minute or an interval: Up and Down step it, Page Up
        // and Page Down by a quarter of an hour.
        {"qml/EventNumberField.qml", {"Up", "Down", "PageUp", "PageDown"}},
        // The editor's date popover: the arrows move the day, Enter picks.
        {"qml/EventDatePopup.qml", {"Left", "Right", "Up", "Down", "Return", "Enter"}},
        // The time zone popover: Up and Down move in the list, Enter picks.
        {"qml/EventZonePopup.qml", {"Up", "Down", "Return", "Enter"}},
        // Add CalDAV Calendar: Enter goes on (Discover, then Add), Escape
        // closes or refuses the certificate, Ctrl+Enter trusts it, Ctrl+T
        // offers to.
        {"qml/CalDAVWizardWindow.qml", {"Return", "Enter", "Escape", "T"}},
        // The text sheet of Preferences (About You, a proposal's Edit…):
        // Enter saves a proposal's edit (one line), Ctrl+Enter closes a
        // field of several lines, where Enter is a new line.
        {"qml/TextSheet.qml", {"Return", "Enter"}},
        // Preferences → Security → Import Key…: Ctrl+Enter in the armor's
        // field imports it, where Enter is a new line.
        {"qml/KeyImportSheet.qml", {"Return", "Enter"}},
        // Preferences → Sync's sheets: Enter sends one that asks nothing
        // away and cancels Remove and Leave, Ctrl+Enter sends either.
        {"qml/SyncSheet.qml", {"Return", "Enter"}},
        // The Assistant's panel: in the question field Enter sends and
        // Shift+Enter is a new line, Escape gives up an action that waits
        // for the words; a proposal's Edit… field saves with Enter and
        // gives up with Escape.
        {"qml/AssistantPanel.qml", {"Return", "Enter", "Escape"}},
        {"qml/AssistantItem.qml", {"Return", "Enter", "Escape"}},
    };
    return keys;
}

bool changesMail(const QString &token) {
    // "text:", "wait", "main", "wizard", "prefs" and "banner" are no keys.
    if (token.isEmpty() || token.startsWith(QLatin1String("text:")) || token == QLatin1String("wait") || token == QLatin1String("main")
        || token == QLatin1String("wizard") || token == QLatin1String("prefs") || token == QLatin1String("banner"))
        return false;
    const QKeySequence key(token);
    if (key.isEmpty())
        return false;
    // The actions themselves, and the menus whose rows are such actions
    // (a row is chosen with keys that mean nothing by themselves): the
    // message's, the folder's, Change Status of an issue.
    // Preferences: the keys that pause, move or remove an account (and a
    // known sender). The yes of a question (Ctrl+Enter) is among them:
    // Enter answers no. Unsubscribe too: its question's yes is Enter (GTK's
    // suggested answer), so the key alone may lead to it. On the Board: Archive, Delete and the case's menu
    // (Done and Remind… move no mail).
    static const char *const ids[] = {"archive", "trash", "junk", "moveTo", "retry", "menu", "folderMenu",
                                      "quickSend", "send", "discard", "closeDiscard", "questionConfirm",
                                      "composeQuestionConfirm", "prefsEnable", "prefsMove", "prefsRemove",
                                      "prefsRemoveConfirm", "msgArchive", "msgTrash", "msgQuestionConfirm",
                                      "changeStatus", "msgChangeStatus", "boardArchive", "boardTrash", "boardMenu",
                                      "unsubscribe", "msgUnsubscribe"};
    for (const char *id : ids) {
        const Entry *e = entry(id);
        if (!e)
            continue;
        for (const QString &sequence : e->sequences) {
            if (QKeySequence(sequence) == key)
                return true;
        }
    }
    return false;
}

bool refusedOverDaemon(const QString &token) {
    if (changesMail(token))
        return true;
    if (token.startsWith(QLatin1String("text:")) || token == QLatin1String("wizard") || token == QLatin1String("prefs"))
        return true;
    // The tokens of the samples' pictures, which set the list's grouping
    // and the conversation's layout.
    if (token == QLatin1String("conversation") || token == QLatin1String("chat"))
        return true;
    // The tokens that set how actions are drawn ("icons") and ask the
    // question of the first start, whose answer is a preference
    // ("askactions").
    if (token == QLatin1String("icons") || token == QLatin1String("askactions"))
        return true;
    const QKeySequence key(token);
    if (key.isEmpty())
        return false;
    // Preferences by its key, the banner's action, which opens the
    // account assistant (Sign In, Edit Account), and the Jira assistant of
    // the welcome page.
    for (const char *id : {"preferences", "banner", "addJira"}) {
        const Entry *e = entry(id);
        if (!e)
            continue;
        for (const QString &sequence : e->sequences) {
            if (QKeySequence(sequence) == key)
                return true;
        }
    }
    return false;
}

} // namespace keytable
