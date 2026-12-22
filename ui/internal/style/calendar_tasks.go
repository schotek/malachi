// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package style

import (
	"strings"

	"github.com/diamondburned/gotk4/pkg/gdk/v4"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"
)

// A day's line of tasks in the Week, the Day and the Month
// (window/calendar_tasks.go, docs/plans/tasks.md W2): a dashed outline
// under the all-day bars or the pills, the check box, the title (struck
// through when done, red when overdue, tasks.go's classes) and "+N tasks".
// The outline and the fill are the colour of the task's list
// (TaskLineClass), the accent's on the count line and for a list without
// a colour.
const calendarTasksCSS = `
.cal-task-line { min-height: 18px; margin: 1px 2px; padding: 0 2px; border: 1px dashed alpha(@accent_color, 0.5); border-radius: 4px; background-color: alpha(@accent_color, 0.08); font-size: 0.85em; }
.cal-task-line-month { margin: 0 3px; font-size: 0.8em; }
.cal-task-line checkbutton.cal-task-check { min-height: 0; min-width: 0; padding: 0; margin: 0; }
.cal-task-line checkbutton.cal-task-check check { min-width: 12px; min-height: 12px; margin: 0; }
.cal-task-line button.cal-task-open { min-height: 0; min-width: 0; padding: 0 2px; margin: 0; font-weight: normal; box-shadow: none; }
.cal-task-line .cal-task-more { font-size: 0.9em; }
`

func init() { registerCalendarCSS(calendarTasksCSS) }

// TaskLineClass is the class of a task line in its list's colour c: the
// colour's hex digits in the name, "" when c is not "#rrggbb" exactly
// (the accent's look stays). The colour reaches the stylesheet only
// through TaskLinesCSS, as the calendars' (CalendarColor).
func TaskLineClass(c string) string {
	if !calendarColorPattern.MatchString(c) {
		return ""
	}
	return "cal-task-c-" + strings.ToLower(c[1:])
}

// TaskLinesCSS are the rules of the lists' colours (TaskLineClass), one
// per distinct valid colour in the order given; the others are left out.
func TaskLinesCSS(colors []string) string {
	var b strings.Builder
	seen := map[string]bool{}
	for _, raw := range colors {
		cls := TaskLineClass(raw)
		if cls == "" || seen[cls] {
			continue
		}
		seen[cls] = true
		c := "#" + strings.TrimPrefix(cls, "cal-task-c-")
		b.WriteString(".cal-task-line." + cls + " { border-color: alpha(" + c + ", 0.5); background-color: alpha(" + c + ", 0.08); }\n")
	}
	return b.String()
}

// taskLinesProvider is the lists' colours' provider, installed on the
// first ApplyTaskLines one step above the calendar's, so its colours win
// over the line's accent.
var taskLinesProvider *gtk.CSSProvider

// taskLinesLoaded is the stylesheet taskLinesProvider has.
var taskLinesLoaded string

// ApplyTaskLines loads the rules of the lists' colours (TaskLinesCSS);
// an unchanged stylesheet is not loaded again. Main loop only.
func ApplyTaskLines(colors []string) {
	css := TaskLinesCSS(colors)
	if taskLinesProvider == nil {
		d := gdk.DisplayGetDefault()
		if d == nil {
			return
		}
		taskLinesProvider = gtk.NewCSSProvider()
		gtk.StyleContextAddProviderForDisplay(d, taskLinesProvider, uint(gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)+1)
	} else if css == taskLinesLoaded {
		return
	}
	taskLinesLoaded = css
	taskLinesProvider.LoadFromString(css)
}
