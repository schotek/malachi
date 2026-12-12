// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the Mail group of ui/internal/window/preferences.go (bindMail,
// bindStorage, storageTexts, nearestInterval, indexOfRetention,
// indexOfAttachmentDays, attachmentDaysToSave, attachmentDaysApply,
// indexOfPolicy and the choices of preferences.blp) with the tests of
// preferences_test.go and notify_test.go that concern it.
//
// The preferences the daemon owns (config.get / config.set, docs/api.md
// §4.8): how often mail is checked, remote images, how long mail and its
// attachments are kept offline, whether attachments are never stored,
// whether stored mail is compressed; the Disk Space Used row
// (system.storage); and, beyond GTK, the known senders behind the "From
// Known Senders" policy (sender.list, sender.remove; no other client lists
// them in its preferences).
//
// A change is shown at once and saved with the whole set (config.set is
// read-modify-write); a refusal reverts every row to what the daemon last
// confirmed and says why in failed(). Nothing is accepted while the set is
// not loaded or a save runs, as GTK makes the group insensitive then.
#pragma once

#include "core/apiconfig.h"
#include "core/apitypes.h"
#include "core/catalog.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QTimer;

namespace malachi {

class RpcClient;
struct CallError;

namespace daemonprefs {

// The rows' choices in the order of their labels (preferences.blp).
// syncIntervalSeconds: Manually, every 5, 15, 30 minutes.
const QList<int> &intervalChoices();
// remoteContent: Never, From Known Senders, Always.
const QStringList &remoteChoices();
// offlineDays: 1 week, 1 month, 3 months, 1 year, Everything (0).
const QList<int> &retentionChoices();
// attachmentOfflineDays: Small Attachments Only (-1), 1 week, 1 month,
// 3 months, Everything (0).
const QList<int> &attachmentChoices();

// api.AttachmentOfflineDaysMax.
inline constexpr int AttachmentOfflineDaysMax = 3650;

// The labels of the choices, translated.
QStringList intervalLabels(const Catalog &tr);
QStringList remoteLabels(const Catalog &tr);
QStringList retentionLabels(const Catalog &tr);
QStringList attachmentLabels(const Catalog &tr);

// The position of a sync interval: the closest offered one, 0 and less
// "Manually".
int nearestInterval(int seconds);
// The position of offlineDays: the closest offered one; 0 and less
// "Everything".
int indexOfRetention(int days);
// The position of attachmentOfflineDays: negative "Small Attachments
// Only", 0 "Everything", else the nearest offered, a tie to the shorter.
int indexOfAttachmentDays(int days);
// attachmentOfflineDays for config.set while the row shows `selected` and
// the daemon last confirmed `current`: current while the row still shows
// it (or nothing valid is selected), else the chosen row's value.
int attachmentDaysToSave(int current, int selected);
// Whether attachmentOfflineDays decides anything: not while the daemon
// confirms that attachments are never stored.
bool attachmentDaysApply(const ConfigPreferences &p);
// The position of a remote content policy; an unknown one is "Never".
int indexOfPolicy(const QString &policy);

// The Disk Space Used row for a system.storage answer: the total, and one
// line each for a conversion under way or stopped, what compression saves
// and how much of the attachments is on the server only.
struct StorageTexts {
    QString value;
    QString details;
};
StorageTexts storageTexts(const SystemStorage &storage, const Catalog &tr);

// How often the storage is asked again while polling, in milliseconds
// (storagePollSeconds).
inline constexpr int StoragePollMs = 5000;

} // namespace daemonprefs

class DaemonPreferences : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool editable READ editable NOTIFY changed)
    Q_PROPERTY(QString loadError READ loadError NOTIFY changed)
    Q_PROPERTY(int syncInterval READ syncInterval WRITE setSyncInterval NOTIFY changed)
    Q_PROPERTY(int remoteContent READ remoteContent WRITE setRemoteContent NOTIFY changed)
    Q_PROPERTY(int offlineDays READ offlineDays WRITE setOfflineDays NOTIFY changed)
    Q_PROPERTY(int attachmentDays READ attachmentDays WRITE setAttachmentDays NOTIFY changed)
    Q_PROPERTY(bool hasAttachmentDays READ hasAttachmentDays NOTIFY changed)
    Q_PROPERTY(bool attachmentDaysApply READ attachmentDaysApply NOTIFY changed)
    Q_PROPERTY(bool neverStoreAttachments READ neverStoreAttachments WRITE setNeverStoreAttachments NOTIFY changed)
    Q_PROPERTY(bool hasNeverStoreAttachments READ hasNeverStoreAttachments NOTIFY changed)
    Q_PROPERTY(bool compressStore READ compressStore WRITE setCompressStore NOTIFY changed)
    Q_PROPERTY(bool hasCompressStore READ hasCompressStore NOTIFY changed)
    Q_PROPERTY(bool storageShown READ storageShown NOTIFY storageChanged)
    Q_PROPERTY(QString storageValue READ storageValue NOTIFY storageChanged)
    Q_PROPERTY(QString storageDetails READ storageDetails NOTIFY storageChanged)
    Q_PROPERTY(bool polling READ polling WRITE setPolling NOTIFY storageChanged)

public:
    // `client` and `catalog` outlive this.
    DaemonPreferences(RpcClient *client, const Catalog *catalog, QObject *parent = nullptr);
    ~DaemonPreferences() override;

    // config.get; called on construction over a ready connection, and
    // again whenever the connection becomes ready while nothing is loaded.
    Q_INVOKABLE void load();

    bool loaded() const { return m_loaded; }
    bool busy() const { return m_saving; }
    // Rows can be changed: loaded, no save under way.
    bool editable() const { return m_loaded && !m_saving; }
    // Why config.get failed (rpcErrorText "Loading mail settings"); empty
    // otherwise.
    QString loadError() const { return m_loadError; }
    // What the daemon last confirmed.
    ConfigPreferences confirmed() const { return m_current; }

    // The rows as shown: positions of the choices, and the switches.
    int syncInterval() const { return m_interval; }
    int remoteContent() const { return m_remote; }
    int offlineDays() const { return m_offline; }
    int attachmentDays() const { return m_attachment; }
    bool hasAttachmentDays() const { return m_current.attachmentOfflineDays.has_value(); }
    // From what the daemon confirmed, so a failed save reverts it too.
    bool attachmentDaysApply() const { return daemonprefs::attachmentDaysApply(m_current); }
    bool neverStoreAttachments() const { return m_neverStore; }
    bool hasNeverStoreAttachments() const { return m_current.neverStoreAttachments.has_value(); }
    bool compressStore() const { return m_compress; }
    bool hasCompressStore() const { return m_current.compressStore.has_value(); }

    // Each shows the change and saves the set; ignored while not editable,
    // for a position out of range, for a row the daemon does not report,
    // and for no change.
    void setSyncInterval(int index);
    void setRemoteContent(int index);
    void setOfflineDays(int index);
    void setAttachmentDays(int index);
    void setNeverStoreAttachments(bool on);
    void setCompressStore(bool on);

    // Disk Space Used. Hidden for good once the daemon lacks
    // system.storage; a failure takes the details until the next answer,
    // the value stays.
    bool storageShown() const { return m_storageShown; }
    QString storageValue() const { return m_storageValue; }
    QString storageDetails() const { return m_storageDetails; }
    // Asks system.storage now; one call at a time, a refresh asked for
    // while one runs follows it.
    Q_INVOKABLE void refreshStorage();
    // While on (the window shows the row), the storage is asked now and
    // every StoragePollMs.
    bool polling() const;
    void setPolling(bool on);

    // The known senders, as sender.list last listed them.
    QList<KnownSender> knownSenders() const { return m_senders; }
    bool sendersLoaded() const { return m_sendersLoaded; }
    // Why sender.list failed; empty otherwise.
    QString sendersError() const { return m_sendersError; }
    Q_INVOKABLE void loadSenders();
    // sender.remove, then the list again; the row goes at once and comes
    // back with failed() when the daemon refuses.
    Q_INVOKABLE void removeSender(const QString &address);

signals:
    void changed();
    void storageChanged();
    void sendersChanged();
    // A save or a removal failed: a sentence for a toast.
    void failed(const QString &text);

private:
    void apply(const ConfigPreferences &p);
    void save();
    QString errorText(const char *what, const CallError &error) const;

    RpcClient *m_client;
    const Catalog *m_catalog;
    ConfigPreferences m_current;
    bool m_loaded = false;
    bool m_loading = false;
    bool m_saving = false;
    QString m_loadError;
    int m_interval = 0;
    int m_remote = 0;
    int m_offline = 0;
    int m_attachment = 0;
    bool m_neverStore = false;
    bool m_compress = false;

    bool m_storageShown = true;
    bool m_storageInFlight = false;
    bool m_storageAgain = false;
    QString m_storageValue;
    QString m_storageDetails;
    QTimer *m_poll = nullptr;

    QList<KnownSender> m_senders;
    bool m_sendersLoaded = false;
    QString m_sendersError;
};

} // namespace malachi
