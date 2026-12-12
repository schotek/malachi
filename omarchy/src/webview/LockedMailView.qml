// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The locked HTML view: shows one document (the application's wrapper
// around the daemon's sanitised HTML of a message) in a browser view where
// the document can run no script, reach no network and navigate nowhere.
// Layer 2 of docs/security.md §3.2; README.md, "The locked HTML view".
//
//     LockedMailView {
//         document: reading.html           // the whole page, as a string
//         partPrefix: "acc_1/m_2/"         // whose malachi-cid: pictures it may show
//         sized: true                      // a card: as tall as its document
//         height: sized ? documentHeight : parent.height
//         onLinkActivated: (address) => links.ask(address)
//     }
//
// A card of a conversation or a bubble of the chat takes contentHeight
// (or contentMeasured) and gives it to its own governor (the cap and the
// freezing are the core's), lets the wheel go to the column while its
// document fits (passWheel, wheelPassed) and lets the view go when the pool
// says so (live). README.md, "The sized view".
//
// The profile, the request gate and the scheme handlers behind it are
// LockedWeb's (lockedweb.h); what is set here is what Qt WebEngine has per
// view only: the settings and the answers to everything a page can ask a
// view for. Every such request is refused.

import QtQuick
import QtWebEngine
import Malachi.WebView

Item {
    id: root

    // The document to show: a whole HTML page. An empty string shows an
    // empty page. Nothing but the application's wrapper around the
    // sanitiser's output may ever be put here.
    property string document: ""

    // Limits the document's pictures to malachi-cid: URLs whose path
    // starts with this ("<accountId>/<messageId>/"). A document without a
    // prefix shows no such picture at all.
    property string partPrefix: ""

    // Sized mode: the view measures its document, for a caller that makes
    // the view as tall as documentHeight (a card of a conversation).
    // Otherwise the document scrolls in whatever height the view has, and
    // documentHeight is measured all the same.
    property bool sized: false

    // The document's height in pixels, at most LockedWeb.maximumHeight
    // (beyond it the document scrolls inside the view); -1 while it is not
    // known (no document yet, a new one still loading). A document that
    // is loaded and cannot be measured has LockedWeb.unmeasuredHeight.
    readonly property alias documentHeight: internal.documentHeight

    // The document was loaded and laid out.
    readonly property alias loaded: internal.loaded

    // The document's height as the view's own script last reported it (or
    // the measuring script found it), in pixels at the view's zoom (fixed
    // at 1, so CSS pixels): a whole number, validated, at most 1 048 576;
    // -1 while not known. Not capped at maximumHeight and never frozen:
    // that is the caller's governor. It stays when the view is let go
    // (live: false) and when the same document is shown again.
    readonly property alias contentHeight: internal.contentHeight

    // The view holds a browser view (true) or only its last measurements
    // (false): a pool of live views lets one go without losing the card's
    // height. Going back to true loads the same document again.
    property bool live: true

    // While true, the wheel over the view does not reach the document: it
    // is reported as wheelPassed for the caller to scroll its column (a
    // card whose document fits). Clicks, the pointer and the keyboard
    // still reach the document.
    property bool passWheel: false

    // The address of the link under the pointer, or "": encoded, ASCII
    // only (LockedWeb.encoded). Still the message's: show it as plain
    // text only.
    readonly property alias hoveredLink: internal.hoveredLink

    // The view shows documents; false when the locked profile could not
    // be had, and then nothing is ever shown.
    readonly property bool available: LockedWeb.profile !== null

    // The canvas under a document that paints none.
    property color backgroundColor: "white"

    // The user activated a link of the document. The view never follows
    // one; the application decides what to do with it (its rules for
    // which links may be opened, and the question it asks first). The
    // address is encoded, ASCII only (LockedWeb.encoded).
    signal linkActivated(string address)

    // A right click on a picture of the document's own parts: its
    // malachi-cid: URL. The application decides what to offer (the
    // part's Save As…); the engine's menu never shows.
    signal imageMenuRequested(string url)

    // The view cannot show its document: the profile is not available,
    // the document failed to load, or its renderer died twice.
    signal unavailable()

    // contentHeight changed to height (never -1). followsView: the report
    // came within followWindowMs of a change of the view's height alone
    // (its width the same), so a document whose height follows the
    // view's (100vh) can be told from one that grew by itself; the host
    // decides it, the page has no say. widthChanged: the view's width is
    // not the one of the previous report.
    signal contentMeasured(int height, bool followsView, bool widthChanged)

    // The wheel over the view while passWheel (a QWheelEvent's deltas).
    signal wheelPassed(point angleDelta, point pixelDelta, bool inverted)

    // printToPdf ended: the PDF at path was written (success) or not.
    signal pdfPrinted(string path, bool success)

    // How long after a change of the view's height alone a report counts
    // as following it, in milliseconds.
    readonly property int followWindowMs: 250

    implicitHeight: sized && internal.documentHeight >= 0 ? internal.documentHeight : 0

    QtObject {
        id: internal

        property int documentHeight: -1
        property int contentHeight: -1
        // Measurements asked of the view and not answered yet: the view
        // stays until they are (Loader below). QtWebEngine hands a late
        // answer to the view's QML engine, which a view the Loader dropped
        // no longer has: the answer then crashes the application.
        property int measuring: 0
        // The size channel of the document on display: its token, "" for
        // none.
        property string token: ""
        // The document and prefix last published, to know whether a new
        // load is the same document (live going back to true).
        property string shownDocument: ""
        property string shownPrefix: ""
        property bool shownOnce: false
        // When the view's height last changed alone (Date.now()), and the
        // width of the last report.
        property real heightOnlyAt: 0
        property real lastWidth: -1
        property real reportWidth: -1
        property bool loaded: false
        property string hoveredLink: ""
        // The address of the document on display, or "".
        property url address: ""
        // Counts documents, so that an answer for an earlier one is dropped.
        property int generation: 0
        // Reports of the view's own script so far: a measurement asked
        // before the latest of them is older than it and is dropped.
        property int pushes: 0
        property bool retried: false
        // The height governor: a document whose height follows the view's
        // (100vh, height: 100%) would grow a sized view without end; after
        // three growths in a row that followed a change of the view's
        // height alone, the height stays until the document or the width
        // changes.
        property int growths: 0
        property bool frozen: false
        property real measuredWidth: -1
        property real measuredHeight: -1
        // A change of the document or of its prefix waits to be shown.
        property bool pending: false
    }

    // The document and its prefix change together (another message): they
    // are published once, after both have their new values, never a new
    // document under the old prefix or the old one under the new.
    // What the view says of the document it had ends at once: it is never
    // "loaded" with a document it no longer shows.
    function changed() {
        internal.pending = true;
        internal.generation += 1;
        internal.loaded = false;
        internal.documentHeight = -1;
        internal.contentHeight = -1;
        internal.hoveredLink = "";
        internal.token = "";
        Qt.callLater(root.flush);
    }
    function flush() {
        if (internal.pending)
            show();
    }

    function show() {
        internal.pending = false;
        retireShown();
        const same = internal.shownOnce && internal.shownDocument === root.document
            && internal.shownPrefix === root.partPrefix;
        internal.generation += 1;
        internal.loaded = false;
        if (!same) {
            internal.documentHeight = -1;
            internal.contentHeight = -1;
            internal.growths = 0;
            internal.frozen = false;
        }
        internal.hoveredLink = "";
        internal.retried = false;
        internal.token = "";
        // Before the view exists there is nothing to load into; it shows
        // the document as soon as it does.
        if (loader.item === null)
            return;
        internal.shownDocument = root.document;
        internal.shownPrefix = root.partPrefix;
        internal.shownOnce = true;
        internal.token = LockedWeb.newToken();
        internal.address = LockedWeb.publish(root.document, root.partPrefix);
        loader.item.load(internal.address, internal.token);
    }

    function retireShown() {
        if (internal.address.toString() !== "")
            LockedWeb.retire(internal.address);
        internal.address = "";
    }

    // A validated height of the document on display (css pixels): the
    // same for the report of the view's script and for the measuring
    // script's answer.
    function report(css) {
        const pixels = LockedWeb.contentPixels(css, 1.0);
        if (pixels < 0 || pixels === internal.contentHeight)
            return;
        const width = loader.item !== null ? loader.item.width : -1;
        // The first height of a document follows nothing: the view had
        // none of its own yet.
        const followsView = internal.contentHeight >= 0 && Date.now() - internal.heightOnlyAt < root.followWindowMs;
        const widthChanged = internal.reportWidth >= 0 && width !== internal.reportWidth;
        internal.reportWidth = width;
        internal.contentHeight = pixels;
        root.contentMeasured(pixels, followsView, widthChanged);
    }

    // Writes the document on display, once loaded, as a PDF to path (the
    // application's print, app/printbridge.h): pageSizeId a
    // WebEngineView.PrintedPageSizeId (QPageSize's numbers), landscape the
    // orientation; pdfPrinted says how it ended. The engine paginates the
    // page the document already is: nothing of it runs, nothing more is
    // loaded, and the file is the application's choice. False when there
    // is no loaded document to write.
    function printToPdf(path, pageSizeId, landscape) {
        if (loader.item === null || !internal.loaded)
            return false;
        loader.item.printToPdf(path, pageSizeId, landscape ? WebEngineView.Landscape : WebEngineView.Portrait);
        return true;
    }

    // Scrolls the document by most of the view's height: 1 for a page
    // down, -1 for a page up. For a window that is driven by the keyboard
    // while the view does not have it. One of two fixed scripts of the
    // application, run in the application's own world like the measuring
    // one: nothing of the document is read, and nothing of it runs.
    function scrollPage(direction) {
        if (loader.item === null || !internal.loaded)
            return;
        loader.item.runJavaScript(direction < 0 ? "window.scrollBy(0, -0.85 * window.innerHeight)"
                                                : "window.scrollBy(0, 0.85 * window.innerHeight)",
                                  WebEngineScript.ApplicationWorld);
    }

    onDocumentChanged: changed()
    onPartPrefixChanged: changed()
    Component.onCompleted: {
        if (!root.available)
            root.unavailable();
    }
    Component.onDestruction: retireShown()

    onLiveChanged: {
        if (root.live) {
            // The view stayed for an answer: it shows the document again.
            if (loader.item !== null && !internal.loaded)
                root.show();
            return;
        }
        // The browser view goes (the Loader drops it); what was measured
        // stays.
        internal.generation += 1;
        internal.loaded = false;
        internal.hoveredLink = "";
        internal.token = "";
        retireShown();
    }

    Loader {
        id: loader
        anchors.fill: parent
        // Kept, out of sight, while a measurement is on its way.
        active: root.available && (root.live || internal.measuring > 0)
        visible: root.live
        sourceComponent: view
        onLoaded: root.show()
    }

    // Where the browser draws without the GPU (Apple silicon, main.cpp),
    // the view is black until its first frame of a document: paper covers
    // it from a new document until a moment after it loaded. A view on a
    // transparent background (a bubble) has no paper to show.
    property bool covered: true
    onLoadedChanged: {
        if (root.loaded) {
            uncover.restart();
        } else {
            uncover.stop();
            root.covered = true;
        }
    }
    Timer {
        id: uncover
        interval: 60
        onTriggered: root.covered = false
    }
    Rectangle {
        anchors.fill: parent
        visible: root.covered && loader.item !== null && root.backgroundColor.a > 0
        color: root.backgroundColor
    }

    // Some GPU drivers (Asahi on the M1) lose the view's picture while its
    // window is out of sight (another workspace) and leave it black when
    // it comes back. When the window shows or takes the focus again after
    // it was away, the page changes for one frame by nothing one can see,
    // and the browser draws it anew (hiding the view would flicker).
    property bool away: false
    Connections {
        target: root.Window.window
        ignoreUnknownSignals: true
        function onVisibilityChanged() { root.lookAtWindow(); }
        function onActiveChanged() { root.lookAtWindow(); }
    }
    function lookAtWindow() {
        const window = root.Window.window;
        if (!window)
            return;
        if (!window.active || window.visibility === Window.Hidden || window.visibility === Window.Minimized) {
            root.away = true;
            return;
        }
        if (!root.away || !loader.item)
            return;
        root.away = false;
        loader.item.runJavaScript("(function () { var s = document.documentElement.style; s.opacity = '0.999';"
                                  + " requestAnimationFrame(function () { requestAnimationFrame(function () { s.opacity = ''; }); }); })()",
                                  WebEngineScript.ApplicationWorld);
    }

    // Over the view while passWheel: takes the wheel before the document
    // does, and nothing else (no press, no hover).
    Item {
        anchors.fill: parent
        visible: root.passWheel && loader.item !== null
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            target: null
            onWheel: function (event) {
                event.accepted = true;
                root.wheelPassed(event.angleDelta, event.pixelDelta, event.inverted);
            }
        }
    }

    Component {
        id: view

        WebEngineView {
            id: web
            objectName: "lockedWebEngineView"

            profile: LockedWeb.profile
            backgroundColor: root.backgroundColor
            zoomFactor: 1.0
            onZoomFactorChanged: if (zoomFactor !== 1.0) zoomFactor = 1.0

            // No script of the document; every switch a view has that
            // could let a document reach further is off. See README.md
            // for the reason of each.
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
            // A mailto: link the user clicked is asked about like any other
            // navigation, and refused like any other; the engine opens
            // nothing by itself.
            settings.unknownUrlSchemePolicy: WebEngineSettings.AllowUnknownUrlSchemesFromUserInteraction
            settings.autoLoadImages: true
            settings.showScrollBars: true
            settings.defaultTextEncoding: "utf-8"

            // The document and its size script change together: the
            // script of the document that is about to load, then the
            // document.
            function load(address, token) {
                const script = LockedWeb.sizeScript(token);
                userScripts.collection = script === "" ? [] : [{
                    name: LockedWeb.sizeScriptName,
                    sourceCode: script,
                    injectionPoint: WebEngineScript.DocumentReady,
                    worldId: LockedWeb.sizeWorld,
                    runsOnSubFrames: false
                }];
                url = address;
            }

            function measure() {
                if (!internal.loaded)
                    return;
                const generation = internal.generation;
                const pushes = internal.pushes;
                internal.measuring += 1;
                runJavaScript(LockedWeb.measureScript, LockedWeb.sizeWorld, function (result) {
                    internal.measuring -= 1;
                    if (generation === internal.generation && pushes === internal.pushes) {
                        root.report(result);
                        took(result);
                    }
                });
            }

            function took(result) {
                const measured = LockedWeb.sizedHeight(result, zoomFactor);
                if (measured < 0) {
                    // Loaded, and its height cannot be had: a height of
                    // the application's choosing, in which it scrolls. A
                    // sized view never stays without one.
                    if (internal.documentHeight < 0)
                        internal.documentHeight = LockedWeb.unmeasuredHeight;
                    return;
                }
                if (internal.frozen || measured === internal.documentHeight)
                    return;
                // Grew, in a view as wide as at the last change but not as
                // high: the view's own height is what moved it.
                const followed = internal.documentHeight >= 0 && measured > internal.documentHeight
                    && internal.measuredWidth === width && internal.measuredHeight !== height;
                internal.measuredWidth = width;
                internal.measuredHeight = height;
                if (followed) {
                    internal.growths += 1;
                    if (internal.growths >= 3) {
                        internal.frozen = true;
                        return;
                    }
                } else {
                    internal.growths = 0;
                }
                internal.documentHeight = measured;
            }

            onWidthChanged: {
                internal.growths = 0;
                internal.frozen = false;
                internal.lastWidth = width;
                measure();
            }
            onHeightChanged: {
                if (width === internal.lastWidth)
                    internal.heightOnlyAt = Date.now();
                internal.lastWidth = width;
                measure();
            }
            onContentsSizeChanged: measure()

            // Only the document the view was given is ever loaded. A link
            // the user activated is reported and refused like the rest.
            onNavigationRequested: function (request) {
                // Refused first: a request nothing answered is accepted.
                request.reject();
                const address = internal.address.toString();
                if (request.isMainFrame && address !== "" && request.url.toString() === address && LockedWeb.isPublished(request.url)) {
                    request.accept();
                    return;
                }
                if (request.isMainFrame && request.navigationType === WebEngineNavigationRequest.LinkClickedNavigation)
                    root.linkActivated(LockedWeb.encoded(request.url));
            }
            // Never opened, in any destination. One the user asked for is
            // a link like any other.
            onNewWindowRequested: function (request) {
                if (request.userInitiated)
                    root.linkActivated(LockedWeb.encoded(request.requestedUrl));
            }

            onLoadingChanged: function (info) {
                // The document that is on its way out says nothing more.
                if (internal.pending || info.url.toString() !== internal.address.toString())
                    return;
                if (info.status === WebEngineView.LoadSucceededStatus) {
                    internal.loaded = true;
                    measure();
                } else if (info.status === WebEngineView.LoadFailedStatus) {
                    internal.loaded = false;
                    root.unavailable();
                }
            }

            // The renderer died: the same document once more, then no more.
            onRenderProcessTerminated: function (terminationStatus, exitCode) {
                if (terminationStatus === WebEngineView.NormalTerminationStatus)
                    return;
                internal.loaded = false;
                if (!internal.retried && internal.address.toString() !== "") {
                    internal.retried = true;
                    url = internal.address;
                    return;
                }
                root.unavailable();
            }

            onLinkHovered: function (hoveredUrl) {
                if (internal.pending)
                    return;
                internal.hoveredLink = LockedWeb.encoded(hoveredUrl);
            }

            // The console is the size script's way to the application:
            // the one line it takes is the document's token and a whole
            // number from the script's own source (LockedWeb.sizeReport).
            // The rest (the engine's reports of what the policy refused,
            // which quote the message) is dropped, never logged.
            onJavaScriptConsoleMessage: function (level, message, lineNumber, sourceID) {
                if (internal.pending || internal.token === "")
                    return;
                const css = LockedWeb.sizeReport(internal.token, sourceID, message);
                if (css < 0)
                    return;
                ++internal.pushes;
                root.report(css);
                took(css);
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
            // inspect, search): the application draws its own, if any.
            onContextMenuRequested: function (request) {
                request.accepted = true;
                if (request.mediaType !== ContextMenuRequest.MediaTypeImage)
                    return;
                const url = request.mediaUrl.toString();
                if (url.toLowerCase().startsWith("malachi-cid:"))
                    root.imageMenuRequested(url);
            }
            onTouchSelectionMenuRequested: function (request) {
                request.accepted = true;
            }
            // A title attribute is the message's text; the engine's
            // tooltip is not a plain-text item of the application's.
            onTooltipRequested: function (request) {
                request.accepted = true;
            }
            // The application's own printToPdf (above) ended.
            onPdfPrintingFinished: function (filePath, success) {
                root.pdfPrinted(filePath, success);
            }
            // Not printed, not closed, not moved by a page.
            onPrintRequested: {}
            onPrintRequestedByFrame: function (frame) {}
            onWindowCloseRequested: {}
            onGeometryChangeRequested: function (geometry, frameGeometry) {}
        }
    }
}
