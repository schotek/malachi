// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QColor>
#include <QObject>

class Theme;

// What every component of the window draws with beyond the theme's three
// named colors: the palette's brighter and dimmer text, a hairline, the
// selection, and the factor sizes written for the desktop's default text
// size are multiplied by. Derived from the Theme and following it, so that
// a component reads `look.dim` wherever it is, without reaching the window.
class Look : public QObject {
    Q_OBJECT
    Q_PROPERTY(QColor bright READ bright NOTIFY changed)
    Q_PROPERTY(QColor dim READ dim NOTIFY changed)
    Q_PROPERTY(QColor line READ line NOTIFY changed)
    Q_PROPERTY(QColor selection READ selection NOTIFY changed)
    // A match of a search under its text, and the paper of a toast.
    Q_PROPERTY(QColor mark READ mark NOTIFY changed)
    Q_PROPERTY(QColor raised READ raised NOTIFY changed)
    Q_PROPERTY(QColor danger READ danger NOTIFY changed)
    Q_PROPERTY(qreal scale READ scale NOTIFY changed)
    // The family the system's "monospace" (Omarchy's font) resolves to.
    Q_PROPERTY(QString systemFont READ systemFont NOTIFY changed)

public:
    explicit Look(Theme *theme, QObject *parent = nullptr);

    QColor bright() const;
    QColor dim() const;
    QColor line() const;
    QColor selection() const;
    QColor mark() const;
    QColor raised() const;
    QColor danger() const;
    qreal scale() const;
    QString systemFont() const;

    // The least contrast of text and its paper (WCAG 2, level AA).
    static constexpr double MinContrast = 4.5;
    // The contrast ratio of two opaque colours (WCAG 2).
    static double contrast(const QColor &a, const QColor &b);
    // The paper of a capsule whose text is the theme's foreground: tint at
    // alpha laid on under, as internal/style paints its pills, made
    // fainter (alpha down in small steps) while the foreground would not
    // read on it at MinContrast; under itself when no tint is faint
    // enough. Opaque.
    Q_INVOKABLE QColor pillPaper(const QColor &tint, qreal alpha, const QColor &under) const;

signals:
    void changed();

private:
    QColor named(const char *key, const QColor &fallback) const;
    Theme *m_theme;
};
