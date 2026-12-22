// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"fmt"
	"strings"
	"time"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/data"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/style"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
)

// The New Task / Edit Task window (docs/plans/tasks.md W3; the Omarchy
// client's TaskEditorWindow.qml; task_editor.blp) over a
// tasksctl.EditorController: one for the window, an Adw.Window of 620×620
// transient for the main window but not modal. The fields are written
// from the controller's form when the editor opens, when the task arrives
// and after a conflict's Reload; what is typed goes back through the
// controller's setters. Repeat shows the server's recurrence, read only.
// Nothing is stored before Save; closing with changes asks Save / Discard
// / Cancel (tasks.CloseQuestion). Every text comes from ui/internal/tasks
// (Cancel from ui/internal/calendar, Remove from the event editor's).

// taskEditor is the window and its controller.
type taskEditor struct {
	w   *Window
	id  api.TaskID
	ctl *tasksctl.EditorController
	win *adw.Window

	titleWidget *adw.WindowTitle
	title       *gtk.Entry
	list        *gtk.DropDown
	dueDate     *gtk.MenuButton
	duePopover  *gtk.Popover
	dueCalendar *gtk.Calendar
	dueClear    *gtk.Button
	dueTime     *gtk.Entry
	remind      *gtk.DropDown
	repeatLabel *gtk.Label
	repeatBox   *gtk.Box
	repeat      *gtk.Label
	repeatNote  *gtk.Label
	importance  *gtk.DropDown
	notes       *gtk.TextView
	msgLabel    *gtk.Label
	msgLine     *gtk.Box
	message     *gtk.Label
	msgRemove   *gtk.Button
	problems    *gtk.Label
	conflict    *gtk.Label
	reload      *gtk.Button
	cancel      *gtk.Button
	save        *gtk.Button

	// focus is the field the window opens at; saved runs after a save.
	focus tasks.FieldLabel
	saved func(api.Task)
	// written: the form's fields are in the widgets (the task arrived);
	// syncing: the widgets are being set, their signals are not edits;
	// closing: the window goes without the question; asking: the close
	// question is up.
	written, syncing, closing, asking bool
	// refused is the last refused save's sentence ("" none).
	refused string

	lists     []api.TaskList
	listsKey  string
	reminders []tasks.ReminderChoice
	remindKey string
}

// newTaskEditor builds the window over r's controller.
func newTaskEditor(w *Window, r tasksctl.EditorRequest, saved func(api.Task)) *taskEditor {
	style.EnsureCalendarCSS()
	src, opts := w.tasksSource(), w.taskOptions()
	var ctl *tasksctl.EditorController
	if r.TaskID != "" {
		ctl = tasksctl.EditEditor(src, opts, r.TaskID)
	} else {
		ctl = tasksctl.NewEditor(src, opts, r.Form)
	}
	ed := &taskEditor{w: w, id: r.TaskID, ctl: ctl, focus: r.Focus, saved: saved}
	b := data.Builder("task_editor.ui")
	ed.bind(b)
	if w.ApplicationWindow != nil {
		ed.win.SetTransientFor(&w.ApplicationWindow.ApplicationWindow.Window)
	}
	if w.app != nil {
		ed.win.SetApplication(&w.app.Application)
	}
	ed.win.SetModal(false)
	ed.setTexts(b)
	ed.wire()
	ed.wireKeys()
	ed.wireController()
	ed.render()
	return ed
}

// bind takes the window's widgets from its builder.
func (ed *taskEditor) bind(b *gtk.Builder) {
	get := func(id string) any { return b.GetObject(id).Cast() }
	ed.win = get("task_editor_window").(*adw.Window)
	ed.titleWidget = get("te_title_widget").(*adw.WindowTitle)
	ed.title = get("te_title").(*gtk.Entry)
	ed.list = get("te_list").(*gtk.DropDown)
	ed.dueDate = get("te_due_date").(*gtk.MenuButton)
	ed.duePopover = get("te_due_popover").(*gtk.Popover)
	ed.dueCalendar = get("te_due_calendar").(*gtk.Calendar)
	ed.dueClear = get("te_due_clear").(*gtk.Button)
	ed.dueTime = get("te_due_time").(*gtk.Entry)
	ed.remind = get("te_remind").(*gtk.DropDown)
	ed.repeatLabel = get("te_repeat_label").(*gtk.Label)
	ed.repeatBox = get("te_repeat_box").(*gtk.Box)
	ed.repeat = get("te_repeat").(*gtk.Label)
	ed.repeatNote = get("te_repeat_note").(*gtk.Label)
	ed.importance = get("te_importance").(*gtk.DropDown)
	ed.notes = get("te_notes").(*gtk.TextView)
	ed.msgLabel = get("te_message_label").(*gtk.Label)
	ed.msgLine = get("te_message_line").(*gtk.Box)
	ed.message = get("te_message").(*gtk.Label)
	ed.msgRemove = get("te_message_remove").(*gtk.Button)
	ed.problems = get("te_problems").(*gtk.Label)
	ed.conflict = get("te_conflict").(*gtk.Label)
	ed.reload = get("te_reload").(*gtk.Button)
	ed.cancel = get("te_cancel").(*gtk.Button)
	ed.save = get("te_save").(*gtk.Button)
}

// setTexts writes the fixed texts (all from ui/internal/tasks).
func (ed *taskEditor) setTexts(b *gtk.Builder) {
	tr := i18n.Tr
	labels := map[string]tasks.FieldLabel{
		"te_title_label": tasks.FieldTitle, "te_list_label": tasks.FieldList, "te_due_label": tasks.FieldDue,
		"te_remind_label": tasks.FieldRemind, "te_repeat_label": tasks.FieldRepeat,
		"te_importance_label": tasks.FieldImportance, "te_notes_label": tasks.FieldNotes,
		"te_message_label": tasks.FieldMessage,
	}
	for id, f := range labels {
		l := b.GetObject(id).Cast().(*gtk.Label)
		l.SetUseMarkup(false)
		l.SetLabel(tasks.LabelText(f, tr))
	}
	ed.dueClear.SetLabel(tasks.NoDueDate(tr))
	ed.msgRemove.SetLabel(editorRemoveText())
	ed.cancel.SetLabel(calendar.Cancel(tr))
	ed.save.SetLabel(tasks.CloseQuestion(false, tr).Confirm)
	ed.reload.SetLabel(tasks.Reload(tr))
	imps := make([]string, len(tasks.Importances))
	for i, imp := range tasks.Importances {
		imps[i] = tasks.ImportanceTitle(imp, tr)
	}
	ed.importance.SetModel(gtk.NewStringList(imps))
}

// wire connects the fields to the controller's setters.
func (ed *taskEditor) wire() {
	c := ed.ctl
	ed.title.SetActivatesDefault(true)
	ed.win.SetDefaultWidget(ed.save)
	ed.title.ConnectChanged(func() {
		if !ed.syncing {
			c.SetTitle(ed.title.Text())
		}
	})
	ed.list.NotifyProperty("selected", func() {
		i := int(ed.list.Selected())
		if !ed.syncing && i >= 0 && i < len(ed.lists) {
			c.SetList(ed.lists[i].ID)
		}
	})
	ed.dueCalendar.ConnectDaySelected(func() {
		if ed.syncing {
			return
		}
		day := time.Date(ed.dueCalendar.Year(), time.Month(ed.dueCalendar.Month()+1), ed.dueCalendar.Day(), 0, 0, 0, 0, time.Local)
		c.SetDueDate(calendar.DateOf(day, time.Local))
		ed.duePopover.Popdown()
		ed.writeDue()
	})
	ed.dueClear.ConnectClicked(func() {
		c.SetDueDate("")
		ed.duePopover.Popdown()
		ed.writeDue()
	})
	ed.dueTime.ConnectChanged(func() {
		if ed.syncing {
			return
		}
		if t, ok := taskClock(ed.dueTime.Text()); ok {
			c.SetDueTime(t)
		}
	})
	ed.remind.NotifyProperty("selected", func() {
		i := int(ed.remind.Selected())
		if !ed.syncing && i >= 0 && i < len(ed.reminders) {
			c.SetReminder(ed.reminders[i])
		}
	})
	ed.importance.NotifyProperty("selected", func() {
		i := int(ed.importance.Selected())
		if !ed.syncing && i >= 0 && i < len(tasks.Importances) {
			c.SetImportance(tasks.Importances[i])
		}
	})
	buf := ed.notes.Buffer()
	buf.ConnectChanged(func() {
		if ed.syncing {
			return
		}
		start, end := buf.Bounds()
		c.SetNotes(buf.Text(start, end, false))
	})
	ed.msgRemove.ConnectClicked(c.RemoveMessage)
	ed.reload.ConnectClicked(func() {
		c.Reload()
		ed.written = false
		ed.render()
	})
	ed.cancel.ConnectClicked(func() { ed.win.Close() })
	ed.save.ConnectClicked(ed.doSave)
	ed.win.ConnectCloseRequest(func() bool {
		if ed.closing {
			ed.teardown()
			return false
		}
		if !ed.asking {
			ed.asking = true
			c.Close(func(bool) { ed.asking = false })
		}
		return true
	})
}

// taskClock reads the time field: "" (no time) or "H:MM" / "HH:MM" of a
// day as "HH:MM"; false while it is neither.
func taskClock(s string) (string, bool) {
	s = strings.TrimSpace(s)
	if s == "" {
		return "", true
	}
	if len(s) == 4 && s[1] == ':' {
		s = "0" + s
	}
	h, m, ok := tasks.ParseClock(s)
	if !ok {
		return "", false
	}
	return fmt.Sprintf("%02d:%02d", h, m), true
}

// wireKeys: Ctrl+Return and Ctrl+S save, Escape closes (with the question).
func (ed *taskEditor) wireKeys() {
	sc := gtk.NewShortcutController()
	sc.SetPropagationPhase(gtk.PhaseCapture)
	sc.AddShortcut(gtk.NewShortcut(gtk.NewShortcutTriggerParseString("<Control>Return|<Control>KP_Enter|<Control>s"),
		gtk.NewCallbackAction(func(gtk.Widgetter, *glib.Variant) bool {
			ed.doSave()
			return true
		})))
	ed.win.AddController(sc)
	esc := gtk.NewShortcutController()
	esc.AddShortcut(gtk.NewShortcut(gtk.NewShortcutTriggerParseString("Escape"),
		gtk.NewCallbackAction(func(gtk.Widgetter, *glib.Variant) bool {
			ed.win.Close()
			return true
		})))
	ed.win.AddController(esc)
}

// wireController connects the controller's hooks.
func (ed *taskEditor) wireController() {
	c := ed.ctl
	c.OnChange = ed.render
	c.OnQuestion = ed.askClose
	c.OnError = func(m tasksctl.Message) {
		ed.refused = m.Text
		ed.render()
	}
	c.OnSaved = func(t api.Task) {
		if p := ed.w.cal.tasks.page; p != nil && ed.id == "" {
			p.ctl.Select(t.ID)
		}
		if ed.saved != nil {
			ed.saved(t)
		}
	}
	c.OnClose = ed.closeUnasked
}

// present shows the window and starts the controller.
func (ed *taskEditor) present() {
	ed.w.cal.tasks.editor = ed
	ed.win.Present()
	ed.ctl.Start()
	ed.render()
	ed.focusField()
}

// focusField puts the keyboard in the field the request named.
func (ed *taskEditor) focusField() {
	if ed.focus == tasks.FieldDue && ed.dueDate.IsSensitive() {
		ed.dueDate.GrabFocus()
		return
	}
	ed.title.GrabFocus()
	if ed.ctl.Form().SelectTitle {
		ed.title.SelectRegion(0, -1)
	} else {
		ed.title.SetPosition(-1)
	}
}

// doSave is Save, Ctrl+Return and Ctrl+S.
func (ed *taskEditor) doSave() {
	if !ed.ctl.CanSave() {
		return
	}
	ed.refused = ""
	ed.ctl.Save()
}

// render shows the controller's state; the form's fields go into the
// widgets once the task is there (and again after Reload).
func (ed *taskEditor) render() {
	if ed.closing {
		return
	}
	c := ed.ctl
	env := ed.w.calendarEnv()
	tr := env.Tr
	title := c.Title()
	ed.win.SetTitle(title)
	ed.titleWidget.SetTitle(title)
	f := c.Form()
	ready := c.Ready()

	ed.syncing = true
	ed.applyLists(f)
	ed.applyReminders()
	if ready && !ed.written {
		ed.written = true
		ed.title.SetText(f.Title)
		ed.notes.Buffer().SetText(f.Notes)
		ed.dueTime.SetText(f.DueTime)
		for i, imp := range tasks.Importances {
			if imp == f.Importance {
				ed.importance.SetSelected(uint(i))
			}
		}
		glib.IdleAdd(ed.focusField)
	}
	ed.syncing = false
	ed.writeDue()

	editable := ready && !c.Saving()
	for _, wdg := range []gtk.Widgetter{ed.title, ed.list, ed.dueDate, ed.remind, ed.importance, ed.notes, ed.msgRemove} {
		gtk.BaseWidget(wdg).SetSensitive(editable)
	}
	ed.dueTime.SetSensitive(editable && f.DueDate != "" && c.KeepsTime())

	rep, note := c.Repeat()
	ed.repeatLabel.SetVisible(rep != "")
	ed.repeatBox.SetVisible(rep != "")
	ed.repeat.SetLabel(rep)
	ed.repeatNote.SetLabel(note)
	ed.repeatNote.SetVisible(note != "")

	hasMsg := f.Message != nil
	ed.msgLabel.SetVisible(hasMsg)
	ed.msgLine.SetVisible(hasMsg)
	if hasMsg {
		ed.message.SetLabel(f.MessageSubject)
		ed.message.SetTooltipText(f.MessageSubject)
	}

	var lines []string
	if lf := c.LoadFailed(); lf != "" && !ready {
		lines = append(lines, lf)
	}
	if !c.Saving() && ready {
		lines = append(lines, c.Problems()...)
	}
	if ed.refused != "" && !c.Conflict() {
		lines = append(lines, ed.refused)
	}
	ed.problems.SetLabel(strings.Join(lines, "\n"))
	ed.problems.SetVisible(len(lines) > 0)
	if c.Conflict() {
		ed.conflict.SetLabel(tasks.ConflictText(tr))
	} else {
		ed.conflict.SetLabel("")
	}
	ed.reload.SetVisible(c.Conflict())
	ed.save.SetSensitive(c.CanSave())
}

// applyLists fills the List field (its choices change with the lists).
func (ed *taskEditor) applyLists(f tasks.Form) {
	tr := i18n.Tr
	ls := ed.ctl.Lists()
	names := make([]string, len(ls))
	key := ""
	for i, l := range ls {
		names[i] = tasks.ListWithCapsule(l, tr)
		key += string(l.ID) + "\x00" + names[i] + "\x01"
	}
	if key != ed.listsKey {
		ed.listsKey, ed.lists = key, ls
		ed.list.SetModel(gtk.NewStringList(names))
	}
	for i, l := range ed.lists {
		if l.ID == f.ListID && ed.list.Selected() != uint(i) {
			ed.list.SetSelected(uint(i))
		}
	}
}

// applyReminders fills the Remind field (its choices follow the due date).
func (ed *taskEditor) applyReminders() {
	cs, texts := ed.ctl.ReminderChoices()
	key := strings.Join(texts, "\x00")
	if key != ed.remindKey {
		ed.remindKey, ed.reminders = key, cs
		ed.remind.SetModel(gtk.NewStringList(texts))
	}
	cur := ed.ctl.Form().Reminder
	for i, ch := range ed.reminders {
		if ch == cur && ed.remind.Selected() != uint(i) {
			ed.remind.SetSelected(uint(i))
		}
	}
}

// writeDue shows the due date on its button, in the calendar and the time
// field.
func (ed *taskEditor) writeDue() {
	f := ed.ctl.Form()
	ed.dueDate.SetLabel(tasks.DueFieldText(f, ed.w.calendarEnv()))
	ed.syncing = true
	defer func() { ed.syncing = false }()
	if day, ok := calendar.ParseDate(f.DueDate, time.Local); ok {
		ed.dueCalendar.SelectDay(glib.NewDateTimeLocal(day.Year(), int(day.Month()), day.Day(), 0, 0, 0))
	}
	if f.DueDate == "" && ed.dueTime.Text() != "" {
		ed.dueTime.SetText("")
	}
	ed.dueClear.SetVisible(f.DueDate != "")
}

// askClose is the close question (Save / Discard / Cancel) on the window.
func (ed *taskEditor) askClose(q tasksctl.Question) {
	d := adw.NewAlertDialog(q.Heading, q.Body)
	d.SetHeadingUseMarkup(false)
	d.SetBodyUseMarkup(false)
	d.AddResponse("cancel", calendar.Cancel(i18n.Tr))
	if q.Alternative != "" {
		d.AddResponse("alternative", q.Alternative)
		d.SetResponseAppearance("alternative", adw.ResponseDestructive)
	}
	d.AddResponse("confirm", q.Confirm)
	d.SetResponseAppearance("confirm", adw.ResponseSuggested)
	d.SetDefaultResponse("confirm")
	d.SetCloseResponse("cancel")
	d.ConnectResponse(func(r string) {
		if q.Answer != nil {
			q.Answer(editorAnswer(r))
		}
	})
	d.Present(ed.win)
}

// closeUnasked closes the window without the question (saved,
// discarded).
func (ed *taskEditor) closeUnasked() {
	if ed.closing {
		return
	}
	ed.closing = true
	ed.teardown()
	ed.win.Close()
}

// teardown leaves the window's registry (once).
func (ed *taskEditor) teardown() {
	ed.closing = true
	if t := &ed.w.cal.tasks; t.editor == ed {
		t.editor = nil
	}
	ed.ctl.OnChange = nil
}
