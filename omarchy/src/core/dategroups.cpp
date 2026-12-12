// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/dategroups.h"

namespace malachi {
namespace dategroups {

namespace {

quint64 groupId(const maildate::Group &g) {
    return (quint64(g.kind) << 32) | quint32(g.year);
}

} // namespace

bool used(const ListState &m) {
    return !m.search.active && m.usesDateSections(m.listFolder);
}

QList<maildate::Row<ListKey>> rows(const ListState &m) {
    QList<maildate::Row<ListKey>> out;
    const int n = m.rowCount();
    out.reserve(n);
    for (int i = 0; i < n; i++) {
        maildate::Row<ListKey> row;
        if (m.grouped) {
            const ListRow &r = m.rows.at(i);
            row.key = r.key;
            row.date = r.thread ? r.summary.latestDate : r.message.date;
            row.flagged = hasFlag(r.thread ? r.summary.flags : r.message.flags, flag::Flagged);
            row.member = r.member;
        } else {
            const MessageSummary &s = m.messages.at(i);
            row.key = ListKey{QString(), s.id};
            row.date = s.date;
            row.flagged = hasFlag(s.flags, flag::Flagged);
        }
        out.append(row);
    }
    return out;
}

QList<maildate::Section<ListKey>> sections(const ListState &m, const QDateTime &now, int weekStart) {
    return maildate::sections(rows(m), now, weekStart);
}

int Layout::indexOf(const ListKey &key) const {
    for (int i = 0; i < items.size(); i++) {
        if (!items.at(i).header && items.at(i).key == key)
            return i;
    }
    return -1;
}

std::optional<ListKey> neighbour(const Layout &layout, int prevIndex) {
    if (layout.visible.isEmpty())
        return std::nullopt;
    for (int i = qMax(prevIndex, 0); i < layout.items.size(); i++) {
        if (!layout.items.at(i).header)
            return layout.items.at(i).key;
    }
    return layout.visible.constLast();
}

QString toggleTooltip(const Catalog &tr, bool collapsed) {
    return collapsed ? tr.t(QStringLiteral("Collapsed")) : tr.t(QStringLiteral("Expanded"));
}

Layout State::sync(const ListState &m, const QList<ListKey> &selected, const QDateTime &now, int weekStart) {
    if (folder != m.listFolder) {
        folder = m.listFolder;
        collapsed.clear();
    }
    const QList<maildate::Section<ListKey>> list = sections(m, now, weekStart);
    const QSet<ListKey> chosen(selected.begin(), selected.end());
    if (!chosen.isEmpty() && !collapsed.isEmpty()) {
        for (const maildate::Section<ListKey> &section : list) {
            if (!collapsed.contains(groupId(section.group)))
                continue;
            for (const ListKey &key : section.keys) {
                if (chosen.contains(key)) {
                    collapsed.remove(groupId(section.group));
                    break;
                }
            }
        }
    }
    Layout out;
    for (const maildate::Section<ListKey> &section : list) {
        Item header;
        header.header = true;
        header.group = section.group;
        header.collapsed = collapsed.contains(groupId(section.group));
        out.items.append(header);
        if (header.collapsed)
            continue;
        const bool flagged = section.group.kind == maildate::Kind::Flagged;
        for (const ListKey &key : section.keys) {
            Item row;
            row.group = section.group;
            row.key = key;
            row.flaggedSection = flagged;
            out.items.append(row);
            out.visible.append(key);
        }
    }
    return out;
}

QList<ListKey> State::toggle(const maildate::Group &group, const ListState &m, const QList<ListKey> &selected,
                             const QDateTime &now, int weekStart) {
    const quint64 id = groupId(group);
    if (collapsed.contains(id)) {
        collapsed.remove(id);
        return selected;
    }
    collapsed.insert(id);
    QSet<ListKey> hidden;
    for (const maildate::Section<ListKey> &section : sections(m, now, weekStart)) {
        if (section.group != group)
            continue;
        hidden = QSet<ListKey>(section.keys.begin(), section.keys.end());
    }
    QList<ListKey> left;
    for (const ListKey &key : selected) {
        if (!hidden.contains(key))
            left.append(key);
    }
    return left;
}

bool State::isCollapsed(const maildate::Group &group) const {
    return collapsed.contains(groupId(group));
}

void State::reset() {
    collapsed.clear();
}

} // namespace dategroups
} // namespace malachi
