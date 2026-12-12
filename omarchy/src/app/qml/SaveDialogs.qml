// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Dialogs

// Where an attachment is saved: the desktop's file dialog, loaded with the
// first save. The file's name is the reader's, cleaned of anything that
// is not a file name (attachmentFileName).
Item {
    // What is saved is named by a handle of the reader, taken when the
    // dialog opens: a dialog its message did not outlive saves nothing.
    function saveOne(handle) {
        const file = mail.saveFile(handle)
        if (file.toString() === "")
            return
        one.handle = handle
        one.currentFolder = mail.saveFolder()
        one.selectedFile = file
        one.open()
    }
    function saveAll(handle) {
        if (handle === "")
            return
        all.handle = handle
        all.currentFolder = mail.saveFolder()
        all.open()
    }

    FileDialog {
        id: one
        objectName: "saveOneDialog"
        property string handle
        fileMode: FileDialog.SaveFile
        onAccepted: mail.saveAttachmentTo(handle, selectedFile)
    }
    FolderDialog {
        id: all
        property string handle
        onAccepted: mail.saveAllTo(handle, selectedFolder)
    }
}
