// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls

// Every text of the window: plain text, whatever it is given. A subject, a
// sender's name, a folder's name come from mail and from servers, and none
// of them may carry markup (CLAUDE.md, rule 3); the default of a Label
// would guess the format from the text.
Label {
    textFormat: Text.PlainText
}
