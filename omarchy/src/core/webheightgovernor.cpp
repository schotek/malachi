// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/webheightgovernor.h"

#include <algorithm>
#include <cmath>

namespace malachi {
namespace convview {

namespace {

double zoomOrOne(double zoom) {
    return zoom > 0 ? zoom : 1; // NaN compares false
}

} // namespace

WebHeightGovernor::WebHeightGovernor(double zoom, double maxHeight, int growthLimit)
    : m_maxHeight(maxHeight), m_growthLimit(growthLimit), m_zoom(zoomOrOne(zoom)) {}

std::optional<double> WebHeightGovernor::content() const {
    if (!m_css)
        return std::nullopt;
    return std::ceil(*m_css * m_zoom);
}

bool WebHeightGovernor::fits() const {
    const std::optional<double> c = content();
    if (!c || !m_applied)
        return true;
    return *c <= *m_applied + 1;
}

void WebHeightGovernor::reset() {
    m_css.reset();
    m_frozen = false;
    m_streak = 0;
}

void WebHeightGovernor::widthChanged() {
    m_frozen = false;
    m_streak = 0;
}

std::optional<double> WebHeightGovernor::setZoom(double zoom) {
    zoom = zoomOrOne(zoom);
    if (zoom == m_zoom)
        return std::nullopt;
    m_zoom = zoom;
    m_frozen = false;
    m_streak = 0;
    return apply();
}

std::optional<double> WebHeightGovernor::report(double css, bool viewport) {
    if (std::isnan(css) || std::isinf(css) || css < 0)
        return std::nullopt;
    m_css = css;
    if (m_frozen)
        return std::nullopt;
    const double target = std::min(std::max(std::ceil(css * m_zoom), 1.0), m_maxHeight);
    if (viewport && m_applied && target > *m_applied) {
        ++m_streak;
        if (m_streak > m_growthLimit) {
            m_frozen = true;
            return std::nullopt;
        }
    } else {
        m_streak = 0;
    }
    return apply();
}

std::optional<double> WebHeightGovernor::applied() const {
    return m_applied;
}

std::optional<double> WebHeightGovernor::apply() {
    const std::optional<double> c = content();
    if (!c)
        return std::nullopt;
    const double target = std::min(std::max(*c, 1.0), m_maxHeight);
    if (m_applied && target == *m_applied)
        return std::nullopt;
    m_applied = target;
    return target;
}

} // namespace convview
} // namespace malachi
