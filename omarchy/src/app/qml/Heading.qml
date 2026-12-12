// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// A section's heading in the shape of Omarchy's apps: small capitals.
Txt {
    font.pixelSize: Math.round(11 * look.scale)
    font.letterSpacing: 1.5
    font.capitalization: Font.AllUppercase
    color: look.dim
}
