// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Dialogs

// What a compose window attaches: the desktop's file dialog, loaded with
// the first use. The files go to the session, which imports them.
Item {
    id: root
    // The window's object (composemanager.h ComposeHost).
    property var compose

    function attach() {
        files.currentFolder = root.compose.attachFolder()
        files.open()
    }
    function picture() {
        image.currentFolder = root.compose.attachFolder()
        image.open()
    }

    FileDialog {
        id: files
        fileMode: FileDialog.OpenFiles
        onAccepted: {
            root.compose.attached(currentFolder)
            root.compose.session.addAttachmentFiles(selectedFiles)
        }
    }
    FileDialog {
        id: image
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Images") + " (*.png *.jpg *.jpeg *.gif *.webp)"]
        onAccepted: {
            root.compose.attached(currentFolder)
            root.compose.session.insertImage(selectedFile)
        }
    }
}
