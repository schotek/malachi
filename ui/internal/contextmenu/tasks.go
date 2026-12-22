// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package contextmenu

import "github.com/schotek/malachi/ui/internal/tasks"

// tasksLabel is the label of the tasks' item (CreateTask), "" for any
// other id. Its text is the tasks package's.
func tasksLabel(tr Translator, id ItemID) string {
	if id == CreateTask {
		return tasks.CreateTaskFromMessage(tr)
	}
	return ""
}
