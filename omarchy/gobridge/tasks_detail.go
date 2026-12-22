// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
)

// A task's detail (W3, a popover beside its row or line) and the New
// Task / Edit Task window (W3): one of each at a time, over
// tasksctl.DetailController and tasksctl.EditorController. The editor's
// fields are written into its window only when Serial changes (a new
// editor, a conflict's Reload); what is typed comes back as actions.
// Nothing is stored before Save.

// taskDetailSession is the detail open.
type taskDetailSession struct {
	id  api.TaskID
	ctl *tasksctl.DetailController
}

// taskEditorSession is the editor open.
type taskEditorSession struct {
	id     api.TaskID
	ctl    *tasksctl.EditorController
	serial int
	focus  tasks.FieldLabel
	// ready: the form holds the task (or is a new one).
	ready bool
}

// openTaskDetail opens id's detail (Return, a click, a line of the
// calendar); the detail of another task closes first.
func (b *Bridge) openTaskDetail(id api.TaskID) {
	if id == "" {
		return
	}
	t := &b.tasks
	if t.detail != nil && t.detail.id == id {
		b.taskDetailChanged()
		return
	}
	b.closeTaskDetail()
	c := tasksctl.NewDetailController(b.TaskSource(), b.taskOptions(), id)
	s := &taskDetailSession{id: id, ctl: c}
	c.OnChange = b.taskDetailChanged
	c.OnClose = func() {
		if t.detail == s {
			b.closeTaskDetail()
		}
	}
	c.OnQuestion = func(q tasksctl.Question) { b.taskQuestion(ownerTaskDetail, q) }
	c.OnError = b.taskMessage
	c.OnOpenEditor = func(r tasksctl.EditorRequest) {
		b.closeTaskDetail()
		b.openTaskEditor(r)
	}
	c.OnShowMessage = func(acc api.AccountID, msg api.MessageID) {
		b.closeTaskDetail()
		b.showTaskMessage(acc, msg)
	}
	t.detail = s
	c.Start()
	b.taskDetailChanged()
}

// closeTaskDetail closes the detail and withdraws its question.
func (b *Bridge) closeTaskDetail() {
	t := &b.tasks
	if t.detail == nil {
		return
	}
	s := t.detail
	t.detail = nil
	s.ctl.Close()
	b.withdraw(ownerTaskDetail)
	b.taskDetailChanged()
}

func (b *Bridge) taskDetailChanged() {
	if b.stopped {
		return
	}
	b.schedule(&b.tasks.detailOut, eventTaskDetailState, func() any { return b.taskDetailState() })
}

// TaskDetailState is the detail (W3). Open false: none.
type TaskDetailState struct {
	Open      bool   `json:"open"`
	ID        string `json:"id"`
	Loading   bool   `json:"loading"`
	Failed    string `json:"failed"`
	Title     string `json:"title"`
	Checked   bool   `json:"checked"`
	Cancelled bool   `json:"cancelled"`
	CanToggle bool   `json:"canToggle"`
	// ReadOnly says why the task cannot be changed ("" it can).
	ReadOnly   string           `json:"readOnly"`
	Rows       []TaskDetailRow  `json:"rows"`
	NotesLabel string           `json:"notesLabel"`
	Notes      string           `json:"notes"`
	Links      []string         `json:"links"`
	Subtasks   string           `json:"subtasks"`
	Message    *TaskMessageLink `json:"message"`
	Case       *TaskCaseLink    `json:"case"`
	CanEdit    bool             `json:"canEdit"`
	CanDelete  bool             `json:"canDelete"`
	CanShow    bool             `json:"canShowInMail"`
	Keys       []KeyHintText    `json:"keys"`
	Texts      TasksTexts       `json:"texts"`
}

// TaskDetailRow is a labelled row.
type TaskDetailRow struct {
	Label string `json:"label"`
	Value string `json:"value"`
	Warn  bool   `json:"warn"`
	Color string `json:"color"`
}

// TaskMessageLink is the message a task was made from.
type TaskMessageLink struct {
	Label   string `json:"label"`
	Subject string `json:"subject"`
	Line    string `json:"line"`
	CanShow bool   `json:"canShow"`
	// Note says why Show in Mail is not offered (the message is not
	// stored), "" when it is.
	Note string `json:"note"`
}

// TaskCaseLink is the board case a task was made from.
type TaskCaseLink struct {
	Label   string `json:"label"`
	State   string `json:"state"`
	Subject string `json:"subject"`
	Done    bool   `json:"done"`
}

func (b *Bridge) taskDetailState() TaskDetailState {
	s := b.tasks.detail
	if s == nil {
		return TaskDetailState{Rows: []TaskDetailRow{}, Links: []string{}, Keys: []KeyHintText{}}
	}
	tr := b.taskEnv().Tr
	out := TaskDetailState{Open: true, ID: string(s.id), Rows: []TaskDetailRow{}, Links: []string{},
		Keys: []KeyHintText{}, Texts: TasksTexts{NewTask: tasks.NewTask(tr), ShowInMail: tasks.ShowInMail(tr),
			Edit: tasks.EditTask(tr), Delete: tr.T("Delete Task")}}
	d, ok := s.ctl.Detail()
	if !ok {
		out.Failed = s.ctl.Failed()
		out.Loading = out.Failed == ""
		return out
	}
	out.Title, out.Checked, out.Cancelled, out.CanToggle = d.Title, d.Checked, d.Cancelled, d.CanToggle
	out.ReadOnly, out.NotesLabel, out.Notes, out.Subtasks = d.ReadOnly, d.NotesLabel, d.Notes, d.Subtasks
	out.CanEdit, out.CanDelete, out.CanShow = d.CanEdit, d.CanDelete, d.CanShowInMail
	for _, r := range d.Rows {
		out.Rows = append(out.Rows, TaskDetailRow{Label: r.Label, Value: r.Value, Warn: r.Warn, Color: r.Color})
	}
	out.Links = append(out.Links, d.Links...)
	if m := d.Message; m != nil {
		out.Message = &TaskMessageLink{Label: m.Label, Subject: m.Subject, Line: m.Line, CanShow: m.CanShow, Note: m.Note}
	}
	if c := d.Case; c != nil {
		out.Case = &TaskCaseLink{Label: c.Label, State: c.State, Subject: c.Subject, Done: c.Done}
	}
	for _, k := range tasks.Keys(tr) {
		switch {
		case k.Action == tasks.KeyToggle && d.CanToggle, k.Action == tasks.KeyEdit && d.CanEdit,
			k.Action == tasks.KeyShowInMail && d.CanShowInMail, k.Action == tasks.KeyDelete && d.CanDelete:
			out.Keys = append(out.Keys, KeyHintText{Key: tasks.KeyLabel(k, tr), Text: k.Hint})
		}
	}
	return out
}

// taskDetailAction is the detail's actions.
func (b *Bridge) taskDetailAction(name string, a Args) (taken, ok bool) {
	s := b.tasks.detail
	switch name {
	case "taskDetailClose":
		b.closeTaskDetail()
		return true, true
	case "taskDetailOpenLink":
		// Only a link the detail shows (of the task's notes or its links).
		if s == nil || a.URL == "" {
			return false, true
		}
		for _, l := range b.taskDetailState().Links {
			if l == a.URL {
				b.emit(eventOpenLink, linkEvent{URL: a.URL})
				return true, true
			}
		}
		return false, true
	case "taskDetailToggle", "taskDetailEdit", "taskDetailShowInMail", "taskDetailDelete":
		if s == nil {
			return false, true
		}
	default:
		return false, false
	}
	switch name {
	case "taskDetailToggle":
		s.ctl.Toggle()
	case "taskDetailEdit":
		s.ctl.Edit()
	case "taskDetailShowInMail":
		s.ctl.ShowInMail()
	case "taskDetailDelete":
		s.ctl.Delete()
	}
	return true, true
}

// deleteTaskAsked is Delete on a task outside the view's rows (a search
// result): the same question, then task.delete.
func (b *Bridge) deleteTaskAsked(t api.Task, owner string) {
	tr := b.taskEnv().Tr
	src := b.TaskSource()
	q := tasks.DeleteQuestion(t, src.Snapshot().Lists, tr)
	b.eventQuestion(owner, q, func(a tasksctl.Answer) {
		if a != tasksctl.AnswerConfirm {
			return
		}
		src.Delete(api.TaskDeleteParams{TaskID: t.ID, Version: t.Version}, func(e *api.Error) {
			if e != nil && e.Code != api.CodeTaskNotFound {
				b.taskMessage(tasksctl.Message{Text: b.taskOptions().ErrorMessage(e)})
			}
		})
	})
}

// --- The editor --------------------------------------------------------------

// openTaskEditor opens New Task (no TaskID) or Edit Task; the editor of
// the same task is raised; another editor goes through its own close
// question first.
func (b *Bridge) openTaskEditor(r tasksctl.EditorRequest) { b.openTaskEditorWith(r, nil) }

// openTaskEditorWith is openTaskEditor with onSaved called after the
// task was saved (the assistant's card marks its item edited).
func (b *Bridge) openTaskEditorWith(r tasksctl.EditorRequest, onSaved func(api.Task)) {
	t := &b.tasks
	if s := t.editor; s != nil {
		if r.TaskID != "" && s.id == r.TaskID {
			b.emit(eventTaskEditorRaise, struct{}{})
			return
		}
		s.ctl.Close(func(closed bool) {
			if closed {
				b.openTaskEditorWith(r, onSaved)
			} else {
				b.emit(eventTaskEditorRaise, struct{}{})
			}
		})
		return
	}
	opts := b.taskOptions()
	var c *tasksctl.EditorController
	if r.TaskID != "" {
		c = tasksctl.EditEditor(b.TaskSource(), opts, r.TaskID)
	} else {
		c = tasksctl.NewEditor(b.TaskSource(), opts, r.Form)
	}
	t.editorNo++
	s := &taskEditorSession{id: r.TaskID, ctl: c, serial: t.editorNo, focus: r.Focus}
	c.OnChange = func() {
		if t.editor != s {
			return
		}
		if !s.ready && c.Ready() {
			// The task arrived: its fields go into the window.
			s.ready = true
			t.editorNo++
			s.serial = t.editorNo
		}
		b.taskEditorChanged()
	}
	c.OnQuestion = func(q tasksctl.Question) {
		b.editorCloseQuestionOwned(ownerTaskEditor, q.Question, func(a tasksctl.Answer) {
			if q.Answer != nil {
				q.Answer(a)
			}
		})
	}
	c.OnError = b.taskMessage
	c.OnSaved = func(task api.Task) {
		if b.tasks.ctl != nil && s.id == "" {
			b.tasks.ctl.Select(task.ID)
		}
		if onSaved != nil {
			onSaved(task)
		}
	}
	c.OnClose = func() {
		if t.editor == s {
			t.editor = nil
			b.withdraw(ownerTaskEditor)
			b.taskEditorChanged()
		}
	}
	t.editor = s
	s.ready = c.Ready()
	c.Start()
	b.taskEditorChanged()
	b.emit(eventTaskEditorRaise, struct{}{})
}

// closeTaskEditor closes the editor without a question (Stop).
func (b *Bridge) closeTaskEditor() {
	t := &b.tasks
	if t.editor == nil {
		return
	}
	t.editor = nil
	b.withdraw(ownerTaskEditor)
	b.taskEditorChanged()
}

func (b *Bridge) taskEditorChanged() {
	if b.stopped {
		return
	}
	b.schedule(&b.tasks.editorOut, eventTaskEditorState, func() any { return b.taskEditorState() })
}

// TaskEditorState is the editor (W3). Open false: none.
type TaskEditorState struct {
	Open bool `json:"open"`
	// Serial changes when the fields are to be written into the window
	// (a new editor, the task arrived, a conflict's Reload).
	Serial      int    `json:"serial"`
	WindowTitle string `json:"windowTitle"`
	Editing     bool   `json:"editing"`
	Ready       bool   `json:"ready"`
	LoadFailed  string `json:"loadFailed"`
	// Focus is the field the window opens at: "title" or "due";
	// SelectTitle selects the whole title.
	Focus       string            `json:"focus"`
	SelectTitle bool              `json:"selectTitle"`
	Labels      map[string]string `json:"labels"`

	Title       string       `json:"title"`
	List        string       `json:"list"`
	Lists       []TaskChoice `json:"lists"`
	DueDate     string       `json:"dueDate"`
	DueTime     string       `json:"dueTime"`
	DueText     string       `json:"dueText"`
	KeepsTime   bool         `json:"keepsTime"`
	Reminder    string       `json:"reminder"`
	Reminders   []TaskChoice `json:"reminders"`
	Importance  string       `json:"importance"`
	Importances []TaskChoice `json:"importances"`
	Repeat      string       `json:"repeat"`
	RepeatNote  string       `json:"repeatNote"`
	Notes       string       `json:"notes"`
	// Message is the message a new task is made from ("" none).
	Message string `json:"message"`

	Problems     []string        `json:"problems"`
	Conflict     bool            `json:"conflict"`
	ConflictText string          `json:"conflictText"`
	Dirty        bool            `json:"dirty"`
	CanSave      bool            `json:"canSave"`
	Saving       bool            `json:"saving"`
	Texts        TaskEditorTexts `json:"texts"`
}

// TaskChoice is a choice of a field.
type TaskChoice struct {
	ID    string `json:"id"`
	Title string `json:"title"`
	Color string `json:"color,omitempty"`
}

// TaskEditorTexts are the editor's fixed texts.
type TaskEditorTexts struct {
	Save   string `json:"save"`
	Cancel string `json:"cancel"`
	Reload string `json:"reload"`
	NoDue  string `json:"noDue"`
	Remove string `json:"remove"`
}

func (b *Bridge) taskEditorState() TaskEditorState {
	s := b.tasks.editor
	if s == nil {
		return TaskEditorState{Labels: map[string]string{}, Lists: []TaskChoice{}, Reminders: []TaskChoice{},
			Importances: []TaskChoice{}, Problems: []string{}}
	}
	env := b.taskEnv()
	tr := env.Tr
	c := s.ctl
	f := c.Form()
	out := TaskEditorState{Open: true, Serial: s.serial, WindowTitle: c.Title(), Editing: c.Editing(),
		Ready: c.Ready(), LoadFailed: c.LoadFailed(), Focus: "title", SelectTitle: f.SelectTitle,
		Labels: map[string]string{}, Title: f.Title, List: string(f.ListID), Lists: []TaskChoice{},
		DueDate: string(f.DueDate), DueTime: f.DueTime, DueText: tasks.DueFieldText(f, env), KeepsTime: c.KeepsTime(),
		Reminder: reminderID(f.Reminder), Reminders: []TaskChoice{}, Importance: string(f.Importance),
		Importances: []TaskChoice{}, Notes: f.Notes, Problems: []string{}, Conflict: c.Conflict(),
		Dirty: c.Dirty(), CanSave: c.CanSave(), Saving: c.Saving(),
		Texts: TaskEditorTexts{Save: tr.T("Save"), Cancel: calendar.Cancel(tr), Reload: tasks.Reload(tr),
			NoDue: tasks.NoDueDate(tr), Remove: tr.T("Remove")}}
	if s.focus == tasks.FieldDue {
		out.Focus = "due"
	}
	for _, field := range []struct {
		key string
		f   tasks.FieldLabel
	}{{"title", tasks.FieldTitle}, {"list", tasks.FieldList}, {"due", tasks.FieldDue}, {"remind", tasks.FieldRemind},
		{"repeat", tasks.FieldRepeat}, {"importance", tasks.FieldImportance}, {"notes", tasks.FieldNotes},
		{"message", tasks.FieldMessage}} {
		out.Labels[field.key] = tasks.LabelText(field.f, tr)
	}
	for _, l := range c.Lists() {
		out.Lists = append(out.Lists, TaskChoice{ID: string(l.ID), Title: tasks.ListWithCapsule(l, tr), Color: l.Color})
	}
	choices, texts := c.ReminderChoices()
	for i, ch := range choices {
		out.Reminders = append(out.Reminders, TaskChoice{ID: reminderID(ch), Title: texts[i]})
	}
	for _, i := range tasks.Importances {
		out.Importances = append(out.Importances, TaskChoice{ID: string(i), Title: tasks.ImportanceTitle(i, tr)})
	}
	out.Repeat, out.RepeatNote = c.Repeat()
	if f.Message != nil {
		out.Message = board.CleanLine(f.MessageSubject, api.MaxTaskTitleBytes)
	}
	if !c.Saving() {
		out.Problems = append(out.Problems, c.Problems()...)
	}
	if out.Conflict {
		out.ConflictText = tasks.ConflictText(tr)
	}
	return out
}

// reminderID is a reminder choice's id in the window.
func reminderID(c tasks.ReminderChoice) string { return string(rune('0' + int(c))) }

// reminderOf reads it back.
func reminderOf(id string) (tasks.ReminderChoice, bool) {
	if len(id) != 1 || id[0] < '0' || id[0] > '9' {
		return 0, false
	}
	return tasks.ReminderChoice(id[0] - '0'), true
}

// taskEditorAction is the editor's actions.
func (b *Bridge) taskEditorAction(name string, a Args) (taken, ok bool) {
	s := b.tasks.editor
	switch name {
	case "taskEditorTitle", "taskEditorList", "taskEditorDueDate", "taskEditorDueTime", "taskEditorReminder",
		"taskEditorImportance", "taskEditorNotes", "taskEditorRemoveMessage", "taskEditorSave", "taskEditorReload",
		"taskEditorClose":
		if s == nil {
			return false, true
		}
	default:
		return false, false
	}
	c := s.ctl
	switch name {
	case "taskEditorTitle":
		c.SetTitle(a.Text)
	case "taskEditorList":
		c.SetList(api.TaskListID(a.List))
	case "taskEditorDueDate":
		if a.Date != "" {
			if _, ok := b.day(a.Date); !ok {
				return false, true
			}
		}
		c.SetDueDate(api.Date(a.Date))
	case "taskEditorDueTime":
		if a.Text != "" && !validClock(a.Text) {
			return false, true
		}
		c.SetDueTime(a.Text)
	case "taskEditorReminder":
		r, ok := reminderOf(a.Text)
		if !ok {
			return false, true
		}
		c.SetReminder(r)
	case "taskEditorImportance":
		c.SetImportance(api.TaskImportance(a.Text))
	case "taskEditorNotes":
		c.SetNotes(a.Text)
	case "taskEditorRemoveMessage":
		c.RemoveMessage()
	case "taskEditorSave":
		if !c.CanSave() {
			return false, true
		}
		c.Save()
	case "taskEditorReload":
		c.Reload()
		b.tasks.editorNo++
		s.serial = b.tasks.editorNo
		b.taskEditorChanged()
	case "taskEditorClose":
		c.Close(nil)
	}
	return true, true
}

// validClock reports "HH:MM" of a day.
func validClock(s string) bool {
	if len(s) != 5 || s[2] != ':' {
		return false
	}
	h := int(s[0]-'0')*10 + int(s[1]-'0')
	m := int(s[3]-'0')*10 + int(s[4]-'0')
	for _, i := range []int{0, 1, 3, 4} {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return h < 24 && m < 60
}
