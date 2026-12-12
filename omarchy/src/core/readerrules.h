// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the pure rules of the GTK reading pane: what the header, the
// body area and the two bars over a body show for a message
// (ui/internal/window/message_view.go, remote.go, addresses.go,
// message_view_fit.go). Every text is a GTK msgid.
#pragma once

#include "core/catalog.h"
#include "core/loadedmessage.h"

#include <QJsonObject>
#include <QList>
#include <QString>

namespace malachi::reading {

// The delay before the body area shows a spinner, in milliseconds: bodies
// come from the local store, so most render sooner.
inline constexpr int BodySpinnerDelayMs = 400;
// The time message.get may take, and a call that may reach a mail server
// (message.body under a policy that fetches, sender.add's follow-up).
inline constexpr int RpcTimeoutMs = 5000;
inline constexpr int RemoteTimeoutMs = 30000;

// The subject line; "(No subject)" for a blank one.
QString subjectText(const QString &subject, const Catalog &catalog);

// What the body label shows for a message.body result (null: none).
QString bodyText(const MessageBody *body, const Catalog &catalog);

// The body area's text when message.body failed.
QString bodyErrorText(const CallError &error, const Catalog &catalog);

// The line over a body whose HTML the sanitiser withheld.
QString withheldHint(const Catalog &catalog);

// The verdict a header shows for s as lm holds it (signature.go
// shownSignature): message.get's summary once it answered; before that
// none, so the badge does not change its sentence a moment later; after
// a failed message.get the list's verdict alone (kind and status, no
// signer). As the API writes it; empty for none.
QJsonObject shownSignature(const MessageSummary &s, const LoadedMessage *lm);
// The From address a mismatch's explanation names (fromAddress): the
// full message's, else the summary's; "" without one.
QString signatureFrom(const MessageSummary &s, const LoadedMessage *lm);

// Whether the message reads without a body: a status or assignee change
// of an issue, whose changes are the whole message.
bool readsWithoutBody(const MessageSummary &summary);

// --- the remote images bar ------------------------------------------------

struct RemoteBarState {
    bool visible = false;
    bool loading = false;
    int blocked = 0;

    bool operator==(const RemoteBarState &o) const {
        return visible == o.visible && loading == o.loading && blocked == o.blocked;
    }
};

// The remote images a body could load: those blocked under the policy
// "block" of an HTML body; 0 otherwise.
int loadableImages(const MessageBody *body);
RemoteBarState remoteBarStateFor(const LoadedMessage *lm);
// The bar's label; "" when it has none to show.
QString remoteBarText(const RemoteBarState &state, const Catalog &catalog);
// The bar's buttons: "Load _Images", "Always From This _Sender" and the
// latter's tooltip.
QString loadImagesLabel(const Catalog &catalog);
QString trustSenderLabel(const Catalog &catalog);
QString trustSenderTooltip(const Catalog &catalog);

// --- the pictures bar (pictures kept on the mail server only) -----------------

struct PicturesBarState {
    bool visible = false;
    bool loading = false;
    int remote = 0;

    bool operator==(const PicturesBarState &o) const {
        return visible == o.visible && loading == o.loading && remote == o.remote;
    }
};

int remotePictures(const MessageBody *body);
PicturesBarState picturesBarStateFor(const LoadedMessage *lm);
QString picturesBarText(const PicturesBarState &state, const Catalog &catalog);
QString downloadPicturesLabel(const Catalog &catalog); // "_Download Pictures"

// Whether a picture of the body that the daemon said is not on this
// computer (message.part's 1504 for `partId`) is a reason to ask for the
// body again: once between downloads, with nothing in flight, for a part
// the HTML shows and a body that says none of its pictures is remote.
bool recheckPictures(const LoadedMessage *lm, const QString &partId);
// Whether the body is asked for again after a download of the message: it
// shows pictures that were on the server only.
bool reloadAfterDownload(const LoadedMessage *lm);

// --- the address rows -------------------------------------------------------

// A row of more addresses than this folds to this many and "+N more".
inline constexpr int AddressChipsFolded = 5;
// A chip's name is cut to this many characters (the tooltip has it whole).
inline constexpr int AddressNameChars = 28;

struct FoldedAddresses {
    QList<Address> shown;
    int more = 0;
};

// The addresses a row shows: entries with nothing to show are skipped; a
// folded row shows the first five unless only one more would be hidden.
FoldedAddresses foldAddresses(const QList<Address> &list, bool expanded);
// What a row was built from, for telling whether it must be built again.
QString addressKey(const QString &accountId, const QList<Address> &shown, int more);
// "+%d more".
QString moreAddressesText(int more, const Catalog &catalog);

// Whether an HTML body of `px` pixels fits the room the pane has for it.
bool fitsBody(int px, int room);

} // namespace malachi::reading
