// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The message editor: a contenteditable document in a browser view of the
// editors' own profile, where the application's bridge script is the only
// script that runs, in a script world of its own; the document's world
// runs none, reaches no network and navigates nowhere. README.md, "The
// editor"; docs/security.md §3.3.
//
//     MailEditor {
//         id: editor
//         textColor: theme.foreground; paperColor: theme.background
//         linkColor: theme.accent; quoteLineColor: look.line; quoteTextColor: look.dim
//         onFilesDropped: (urls) => compose.attach(urls)
//     }
//     …
//     editor.session.setHtml(draft.html)
//     editor.session.toggleBold()
//
// Everything a compose window does with the editor is a method, a property
// or a signal of `session` (editorsession.h); there is no logic here. What
// is set here is what Qt WebEngine has per view only: the settings and the
// answers to everything a page can ask a view for. Every such request is
// refused.

import QtQuick
import QtWebEngine
import Malachi.WebView

FocusScope {
    id: root

    // The editor's object: the commands, the state at the caret, the
    // content, `ready`, `changed()`, `pasteRequested()`, `unavailable()`.
    readonly property alias session: core

    EditorSession {
        id: core
        onUnavailable: root.unavailable()
    }

    // The realm of the window the editor is in: what its editors share
    // (a profile, the pictures of its draft) and no other window's reach.
    // Set when the editor is made.
    property alias realm: core.realm
    // The size of the text the user writes, in pixels; 0 is the page's own.
    property alias textSize: core.textSize
    // The face the user writes in (a family name); "" is the page's own.
    property alias fontFamily: core.fontFamily

    // Shows a body without editing it (the quoted original of a reply).
    property alias readOnly: core.readOnly
    // The page reports its height; the caller makes the view that tall.
    property alias sized: core.sized
    readonly property int documentHeight: core.documentHeight
    readonly property bool ready: core.ready
    // False when there is no editor at all (no locked profile); the caller
    // then offers a plain text field.
    readonly property bool available: core.available

    // The colours of the page: the theme's for what the user writes. While
    // one of them is not set the page is black on white.
    property alias textColor: core.textColor
    property alias paperColor: core.paperColor
    property alias linkColor: core.linkColor
    property alias quoteLineColor: core.quoteLineColor
    property alias quoteTextColor: core.quoteTextColor
    property alias dark: core.dark
    // The document is a whole existing draft (Edit from Drafts): white
    // paper, like a message being read. A read-only document always is.
    property alias wholeDraft: core.wholeDraft

    // The keyboard is in the document.
    readonly property bool editing: loader.item !== null && loader.item.activeFocus

    // Files were dropped on the editor (local addresses): attachments, the
    // window's business. The page never sees them.
    signal filesDropped(var urls)
    // There is no editor (see EditorSession.unavailable).
    signal unavailable()

    implicitHeight: sized && documentHeight >= 0 ? documentHeight : 0

    // The view is made once the editor's own properties are set: its
    // profile is its realm's, and a view never changes its profile.
    property bool made: false
    Component.onCompleted: made = true

    Loader {
        id: loader
        anchors.fill: parent
        active: root.made && core.available
        sourceComponent: view
        focus: true
        onLoaded: core.start()
    }

    DropArea {
        anchors.fill: parent
        keys: ["text/uri-list"]
        onDropped: function (drop) {
            if (root.readOnly || !drop.hasUrls)
                return;
            root.filesDropped(drop.urls);
            drop.accept(Qt.CopyAction);
        }
    }

    Component {
        id: view

        WebEngineView {
            id: web
            objectName: "editorWebEngineView"

            focus: true
            profile: core.profile
            backgroundColor: core.shownPaper
            zoomFactor: 1.0
            onZoomFactorChanged: if (zoomFactor !== 1.0) zoomFactor = 1.0

            // The document's own world runs no script: the bridge is a
            // user script of the application's world. Every switch a view
            // has that could let a document reach further is off, as in
            // LockedMailView.
            settings.javascriptEnabled: false
            settings.javascriptCanOpenWindows: false
            settings.javascriptCanAccessClipboard: false
            settings.javascriptCanPaste: false
            settings.allowWindowActivationFromJavaScript: false
            settings.localStorageEnabled: false
            settings.localContentCanAccessRemoteUrls: false
            settings.localContentCanAccessFileUrls: false
            settings.allowRunningInsecureContent: false
            settings.allowGeolocationOnInsecureOrigins: false
            settings.hyperlinkAuditingEnabled: false
            settings.dnsPrefetchEnabled: false
            settings.pluginsEnabled: false
            settings.pdfViewerEnabled: false
            settings.fullScreenSupportEnabled: false
            settings.screenCaptureEnabled: false
            settings.webGLEnabled: false
            settings.accelerated2dCanvasEnabled: false
            settings.readingFromCanvasEnabled: false
            settings.webRTCPublicInterfacesOnly: true
            settings.playbackRequiresUserGesture: true
            settings.autoLoadIconsForPage: false
            settings.touchIconsEnabled: false
            settings.errorPageEnabled: false
            settings.navigateOnDropEnabled: false
            settings.focusOnNavigationEnabled: false
            settings.spatialNavigationEnabled: false
            settings.backForwardCacheEnabled: false
            settings.touchEventsApiEnabled: false
            settings.forceDarkMode: false
            settings.scrollAnimatorEnabled: false
            settings.unknownUrlSchemePolicy: WebEngineSettings.DisallowUnknownUrlSchemes
            settings.autoLoadImages: true
            settings.showScrollBars: true
            settings.defaultTextEncoding: "utf-8"

            // The document and its script change together: the script of
            // the document that is about to load, then the document.
            function show() {
                if (core.address.toString() === "")
                    return;
                userScripts.collection = [{
                    name: core.scriptName,
                    sourceCode: core.script,
                    injectionPoint: WebEngineScript.DocumentReady,
                    worldId: WebEngineScript.ApplicationWorld,
                    runsOnSubFrames: false
                }];
                url = core.address;
            }
            Component.onCompleted: show()

            Connections {
                target: core
                function onDocumentChanged() { web.show() }
                function onReloadRequested() { web.show(); web.reload() }
                function onEvaluate(script) { web.runJavaScript(script, WebEngineScript.ApplicationWorld) }
                function onFocusRequested() { web.forceActiveFocus() }
            }

            // The page's console is the bridge's way to the application:
            // the session takes the lines of its own script with the
            // document's token and drops the rest, never logged (the
            // engine's reports quote the message).
            onJavaScriptConsoleMessage: function (level, message, lineNumber, sourceID) {
                core.consoleMessage(sourceID, message);
            }

            // Only the document the session published is ever loaded. A
            // link is never followed, in an editable document or a
            // read-only one.
            onNavigationRequested: function (request) {
                request.reject();
                if (request.isMainFrame && core.accepts(request.url))
                    request.accept();
            }
            onNewWindowRequested: function (request) {}

            onLoadingChanged: function (info) {
                if (info.status === WebEngineView.LoadFailedStatus)
                    core.loadFailed(info.url);
                else if (info.status === WebEngineView.LoadSucceededStatus)
                    core.loadSucceeded(info.url);
            }
            onRenderProcessTerminated: function (terminationStatus, exitCode) {
                if (terminationStatus !== WebEngineView.NormalTerminationStatus)
                    core.rendererGone();
            }

            // Everything a page can ask a view for is refused.
            onPermissionRequested: function (permission) {
                permission.deny();
            }
            onCertificateError: function (error) {
                error.rejectCertificate();
            }
            onFullScreenRequested: function (request) {
                request.reject();
            }
            onRegisterProtocolHandlerRequested: function (request) {
                request.reject();
            }
            onFileSystemAccessRequested: function (request) {
                request.reject();
            }
            onDesktopMediaRequested: function (request) {
                request.cancel();
            }
            onWebAuthUxRequested: function (request) {
                request.cancel();
            }
            onSelectClientCertificate: function (selection) {
                selection.selectNone();
            }
            onJavaScriptDialogRequested: function (request) {
                request.accepted = true;
                request.dialogReject();
            }
            onAuthenticationDialogRequested: function (request) {
                request.accepted = true;
                request.dialogReject();
            }
            onFileDialogRequested: function (request) {
                request.accepted = true;
                request.dialogReject();
            }
            onColorDialogRequested: function (request) {
                request.accepted = true;
                request.dialogReject();
            }
            // No menu of the engine's (back, reload, save, view source,
            // inspect): the application draws its own, if any.
            onContextMenuRequested: function (request) {
                request.accepted = true;
            }
            onTouchSelectionMenuRequested: function (request) {
                request.accepted = true;
            }
            onTooltipRequested: function (request) {
                request.accepted = true;
            }
            onPrintRequested: {}
            onPrintRequestedByFrame: function (frame) {}
            onWindowCloseRequested: {}
            onGeometryChangeRequested: function (geometry, frameGeometry) {}
        }
    }
}
