// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package style

// The Tasks view's static rules (window/tasks_page.go, docs/plans/tasks.md
// W1): the section headings, a task's row (selected, done and struck
// through, overdue due text, the importance mark, the chips), the
// sidebar's count, and the detail's rows (window/tasks_detail.go). The
// lists' colours are drawn, never put in the stylesheet.
const tasksCSS = `
.tasks-section-title { font-weight: bold; margin-top: 14px; margin-bottom: 2px; margin-left: 8px; }
.tasks-list { background: none; }
.tasks-list row.tasks-row { min-height: 34px; padding: 2px 8px; border-radius: 6px; }
.tasks-list row.tasks-row.tasks-selected { background-color: alpha(@accent_bg_color, 0.18); }
.tasks-title-done { text-decoration-line: line-through; opacity: 0.6; }
.tasks-high { color: @error_color; font-weight: bold; }
.tasks-due { font-size: 0.9em; font-feature-settings: 'tnum'; }
.tasks-overdue { color: @error_color; opacity: 1; }
.tasks-chip { border-radius: 999px; padding: 0 7px; font-size: 0.8em; background-color: alpha(currentColor, 0.1); }
.tasks-sidebar-list row.tasks-sidebar-heading { min-height: 0; padding-top: 10px; padding-bottom: 2px; }
.tasks-count { font-size: 0.85em; font-feature-settings: 'tnum'; }
.tasks-count.tasks-overdue { font-weight: bold; }
.tasks-detail-title { font-weight: bold; font-size: 1.1em; }
.tasks-detail-warn { color: @error_color; }
`

func init() { registerCalendarCSS(tasksCSS) }
