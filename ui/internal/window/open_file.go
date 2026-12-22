// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

// WriteOpenFile writes data as name into a fresh private directory of the
// directory for opened attachments (writeOpenFile) and returns its path:
// compose.Manager.WritePrivateFile, for a picture pasted into an editor.
func WriteOpenFile(name string, data []byte) (string, error) {
	return writeOpenFile(name, data)
}
