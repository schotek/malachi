// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/look.h"

#include "app/theme.h"

#include <QFont>
#include <QFontInfo>

#include <algorithm>
#include <cmath>

namespace {

double luminance(const QColor &c) {
    const auto linear = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * linear(c.redF()) + 0.7152 * linear(c.greenF()) + 0.0722 * linear(c.blueF());
}

QColor laid(const QColor &under, const QColor &tint, double alpha) {
    const auto mix = [alpha](double u, double t) { return float(t * alpha + u * (1 - alpha)); };
    return QColor::fromRgbF(mix(under.redF(), tint.redF()), mix(under.greenF(), tint.greenF()),
                            mix(under.blueF(), tint.blueF()));
}

} // namespace

Look::Look(Theme *theme, QObject *parent) : QObject(parent), m_theme(theme) {
    connect(theme, &Theme::changed, this, &Look::changed);
}

QColor Look::named(const char *key, const QColor &fallback) const {
    const QVariant value = m_theme->colors().value(QLatin1String(key));
    const QColor color = value.canConvert<QColor>() ? value.value<QColor>() : QColor(value.toString());
    return value.isValid() && color.isValid() ? color : fallback;
}

QColor Look::bright() const {
    return named("bright_foreground", m_theme->foreground());
}

QColor Look::dim() const {
    // The theme's dimmer text, drawn towards the foreground until it reads
    // on the background (WCAG's 4.5:1 for text): a light theme's
    // dark_foreground can be nearly as pale as its background.
    const QColor wanted = named("dark_foreground", named("muted", m_theme->foreground()));
    const QColor back = m_theme->background(), fore = m_theme->foreground();
    const auto contrast = [](const QColor &a, const QColor &b) {
        const double la = luminance(a), lb = luminance(b);
        return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
    };
    for (int step = 0; step <= 10; ++step) {
        const QColor c = laid(wanted, fore, step / 10.0);
        if (contrast(c, back) >= 4.5)
            return c;
    }
    return fore;
}

QColor Look::line() const {
    QColor c = m_theme->foreground();
    c.setAlphaF(0.10f);
    return c;
}

QColor Look::selection() const {
    return named("selection", line());
}

QColor Look::mark() const {
    QColor c = m_theme->accent();
    c.setAlphaF(0.28f);
    return c;
}

QColor Look::raised() const {
    // A step from the background towards the foreground: a surface that
    // lies on the window in a light theme as in a dark one.
    const QColor b = m_theme->background(), f = m_theme->foreground();
    const float t = 0.07f;
    return QColor::fromRgbF(b.redF() + (f.redF() - b.redF()) * t, b.greenF() + (f.greenF() - b.greenF()) * t,
                            b.blueF() + (f.blueF() - b.blueF()) * t);
}

QColor Look::danger() const {
    return named("red", named("color1", QColor(0xd0, 0x4a, 0x4a)));
}

qreal Look::scale() const {
    return m_theme->textSize() / 12.0;
}

double Look::contrast(const QColor &a, const QColor &b) {
    const double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

QColor Look::pillPaper(const QColor &tint, qreal alpha, const QColor &under) const {
    const QColor ink = m_theme->foreground();
    // A translucent under (a line, a faint selection) lies on the window.
    const QColor base = under.alphaF() < 1 ? laid(m_theme->background(), under, under.alphaF()) : under.toRgb();
    for (double a = std::clamp(double(alpha), 0.0, 1.0); a > 0.001; a -= 0.02) {
        const QColor paper = laid(base, tint, a);
        if (contrast(ink, paper) >= MinContrast)
            return paper;
    }
    return base;
}

QString Look::systemFont() const {
    return QFontInfo(QFont(QStringLiteral("monospace"))).family();
}
