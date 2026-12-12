// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the pure logic of ui/internal/window/date_groups.go (the widget
// side, the timer and the `locale` call are a view's and a controller's).
//
// The inbox (and All Inboxes) is listed in collapsible date sections with
// Flagged first (core/maildate.h), in flat and in conversation mode, never
// while searching. This file turns the rows of a ListState into those
// sections and into the layout a view mirrors: a heading per section and,
// unless the section is folded, its rows. Headings are never selectable
// message targets; selection is kept by key.
#pragma once

#include "core/catalog.h"
#include "core/liststate.h"
#include "core/maildate.h"

#include <QDateTime>
#include <QList>
#include <QSet>

#include <optional>

namespace malachi {
namespace dategroups {

// Whether the list on show is laid out in date sections: not while
// searching, and only a folder with usesDateSections.
bool used(const ListState &m);

// The rows of the list as maildate takes them: a conversation row by its
// latest date and its aggregated flags, every other row by its message's.
QList<maildate::Row<ListKey>> rows(const ListState &m);

// The sections of the list at `now` (which carries the user's time zone)
// in a week starting on weekStart (maildate weekday, 1 = Monday).
QList<maildate::Section<ListKey>> sections(const ListState &m, const QDateTime &now, int weekStart);

// One line of the laid-out list: a section's heading or a message row.
struct Item {
    bool header = false;
    maildate::Group group; // of the heading, or the section the row is in
    bool collapsed = false; // headings: the section is folded
    ListKey key;            // rows
    // Rows: the row lies in the Flagged section (the GTK list styles it
    // "flagged-section").
    bool flaggedSection = false;
};

struct Layout {
    QList<Item> items;
    // The keys of the rows on show, in order (folded sections left out).
    QList<ListKey> visible;

    // The position of a row in items, -1 when it is not on show.
    int indexOf(const ListKey &key) const;
};

// The row to select when the selection went away (syncDateRows with
// neighbour): the first row on show at or after position prevIndex of the
// layout before, else the last one; none in an empty list.
std::optional<ListKey> neighbour(const Layout &layout, int prevIndex);

// The tooltip of a heading's toggle: "Collapsed" or "Expanded".
QString toggleTooltip(const Catalog &tr, bool collapsed);

// Which sections are folded, for one window.
class State {
public:
    // Lays the list out. The folds are forgotten when the listed folder
    // changed since the last call, and a section holding a selected row
    // unfolds.
    Layout sync(const ListState &m, const QList<ListKey> &selected, const QDateTime &now, int weekStart);
    // Folds or unfolds a section and returns the selection that remains:
    // the selected rows a fold hides leave it (the reading pane follows),
    // or the next sync would unfold their section again. The caller
    // applies the selection and calls sync with it.
    QList<ListKey> toggle(const maildate::Group &group, const ListState &m, const QList<ListKey> &selected,
                          const QDateTime &now, int weekStart);
    bool isCollapsed(const maildate::Group &group) const;
    // Forgets every fold.
    void reset();

private:
    FolderKey folder;
    QSet<quint64> collapsed;
};

} // namespace dategroups
} // namespace malachi
