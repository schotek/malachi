// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The print's view (app/printbridge.h viewPdfMaker): the print's document
// in a locked view of its own (LockedMailView: the locked profile, the
// document's policy, no script, no network, malachi-cid: pictures of
// partPrefix only) in a window that is never shown, written as a PDF to
// path once it loaded. The window and the view go with their job
// (PrintViewJob), which hears how it ended.

import QtQuick
import QtQuick.Window
import Malachi.WebView

Window {
    id: root
    objectName: "printViewWindow"
    visible: false
    // A page's width at 96 dpi; the engine paginates for the paper.
    width: 816
    height: 1056

    // The job (PrintViewJob): finish(ok) once.
    property QtObject job: null
    property alias document: view.document
    property alias partPrefix: view.partPrefix
    // WebEngineView.PrintedPageSizeId (QPageSize's numbers) and the
    // orientation the print dialog answered.
    property int pageSizeId: 0
    property bool landscape: false
    // Where the PDF goes; "" once asked for.
    property string path: ""

    function done(ok) {
        if (root.job !== null)
            root.job.finish(ok);
    }

    LockedMailView {
        id: view
        anchors.fill: parent
        onLoadedChanged: {
            if (!view.loaded || root.path === "")
                return;
            const path = root.path;
            root.path = "";
            if (!view.printToPdf(path, root.pageSizeId, root.landscape))
                root.done(false);
        }
        onPdfPrinted: function (path, success) { root.done(success); }
        onUnavailable: root.done(false)
    }
}
