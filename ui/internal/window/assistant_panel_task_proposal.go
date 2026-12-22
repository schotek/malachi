// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"encoding/json"
	"reflect"
	"slices"
	"strings"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The assistant panel's card of tasks the assistant proposed
// (ContentTaskProposal; docs/plans/tasks.md U17, W6; the Omarchy client's
// assistant_tasks.go and AssistantItem.qml): tasks.ProposalCardOf over the
// application's TaskProposalStore, never the model's words. Each task with
// its due date, quote and importance and Edit…; the list drop-down among
// the writable lists of the window's tasks source; Add and Dismiss; the
// status line; Show in Tasks once a task was added. Every label is plain
// text. The event card (assistant_panel_event_proposal.go) is its model.

// taskCardSourceObserved: the panel's task cards observe the window's
// tasks source (made on the first card that asks for its lists).
var taskCardSourceObserved = map[*assistantPanel]bool{}

// bindProposals binds the panel's proposal cards: the event cards, and the
// task cards, which this panel shows (Controller.ShowsTaskProposals).
func (p *assistantPanel) bindProposals() {
	p.bindEventProposals()
	if p.ctl != nil {
		p.ctl.ShowsTaskProposals = true
	}
	if p.w.assist != nil {
		p.w.assist.OnTaskProposalChange(p.refreshRows)
	}
}

// proposalCardRow is the card of an event or task proposal item.
func (p *assistantPanel) proposalCardRow(c assistantpanel.Content) *transcriptRow {
	if c.Kind == assistantpanel.ContentTaskProposal {
		return p.taskProposalRow(c.Proposal)
	}
	return p.eventProposalRow(c.Proposal)
}

// taskProposalNotification is notify.taskProposalChanged.
func (w *Window) taskProposalNotification(params json.RawMessage) {
	var n api.TaskProposalChangedNotification
	if err := json.Unmarshal(params, &n); err != nil || n.ID == "" {
		w.log.Warn("bad notify.taskProposalChanged payload", "err", err)
		return
	}
	if w.assist != nil {
		w.assist.TaskProposalChanged(n.ID)
	}
}

// taskCardLists are the lists of the card's drop-down: the window's tasks
// source's, observed the first time a card asks.
func (p *assistantPanel) taskCardLists() []api.TaskList {
	src := p.w.tasksSource()
	if !taskCardSourceObserved[p] {
		taskCardSourceObserved[p] = true
		src.Observe(func(tasksdata.Change) { p.refreshRows() })
	}
	return src.Snapshot().Lists
}

// taskProposalRow is the card of the proposal id.
func (p *assistantPanel) taskProposalRow(id string) *transcriptRow {
	box := gtk.NewBox(gtk.OrientationVertical, 8)
	box.AddCSSClass("assistant-card")
	head := gtk.NewBox(gtk.OrientationHorizontal, 8)
	head.Append(gtk.NewImageFromIconName("checkbox-checked-symbolic"))
	title := transcriptLabel("caption", "dim-label")
	title.SetHExpand(true)
	head.Append(title)
	note := transcriptLabel("caption", "dim-label")
	items := gtk.NewBox(gtk.OrientationVertical, 10)
	listLabel := transcriptLabel("caption")
	listLabel.SetHExpand(false)
	listDrop := gtk.NewDropDown(nil, nil)
	listRow := gtk.NewBox(gtk.OrientationHorizontal, 6)
	listRow.Append(listLabel)
	listRow.Append(listDrop)
	status := transcriptLabel("caption", "dim-label")
	add := gtk.NewButtonWithLabel("")
	add.AddCSSClass("suggested-action")
	dismiss := gtk.NewButtonWithLabel("")
	show := gtk.NewButtonWithLabel("")
	spinner := gtk.NewSpinner()
	buttons := adw.NewWrapBox()
	buttons.SetChildSpacing(6)
	buttons.SetLineSpacing(6)
	buttons.SetHAlign(gtk.AlignStart)
	for _, b := range []*gtk.Button{add, dismiss, show} {
		b.AddCSSClass("chip-action")
	}
	buttons.Append(add)
	buttons.Append(dismiss)
	buttons.Append(spinner)
	buttons.Append(show)
	// Omarchy's order: the tasks, then the list they go to.
	for _, w := range []gtk.Widgetter{head, note, items, listRow, status, buttons} {
		box.Append(w)
	}

	store := func() *assistantpanel.TaskProposalStore { return p.w.assist.TaskProposalStore() }
	var (
		listIDs []api.TaskListID
		listKey string
		syncing bool
		shown   *tasks.ProposalCard
	)
	listDrop.NotifyProperty("selected", func() {
		i := int(listDrop.Selected())
		if syncing || i < 0 || i >= len(listIDs) {
			return
		}
		if s := store(); s != nil {
			s.SetList(id, listIDs[i])
		}
	})
	renderLists := func(s *assistantpanel.TaskProposalStore, locked bool) {
		chosen := s.List(id)
		lists := tasks.ProposalListsOf(p.taskCardLists(), chosen)
		titles := make([]string, len(lists))
		ids := make([]api.TaskListID, len(lists))
		for i, l := range lists {
			titles[i], ids[i] = tasks.ListWithCapsule(l, i18n.Tr), l.ID
		}
		syncing = true
		defer func() { syncing = false }()
		if key := strings.Join(titles, "\x00"); key != listKey || !slices.Equal(ids, listIDs) {
			listKey, listIDs = key, ids
			listDrop.SetModel(gtk.NewStringList(titles))
		}
		if i := slices.Index(listIDs, chosen); i >= 0 && int(listDrop.Selected()) != i {
			listDrop.SetSelected(uint(i))
		}
		listDrop.SetSensitive(!locked && len(listIDs) > 1)
		listRow.SetVisible(len(listIDs) > 0)
	}
	renderItems := func(c tasks.ProposalCard) {
		for child := items.FirstChild(); child != nil; child = items.FirstChild() {
			items.Remove(child)
		}
		for _, v := range c.Items {
			items.Append(taskProposalItem(v, func(index int) { p.editProposedTask(id, index) }))
		}
	}
	refresh := func() {
		s := store()
		if s == nil {
			box.SetVisible(false)
			return
		}
		q, phase := s.Proposal(id)
		if phase != assistantpanel.ProposalReady {
			if phase == assistantpanel.ProposalMissing {
				title.SetText(tasks.ProposalExpired(i18n.Tr))
			} else {
				title.SetText(i18n.T("Loading…"))
			}
			for _, w := range []gtk.Widgetter{note, listRow, items, status, buttons} {
				gtk.BaseWidget(w).SetVisible(false)
			}
			return
		}
		c := tasks.ProposalCardOf(q, p.w.taskOptions().Clock(), p.w.calendarEnv())
		title.SetText(c.Title)
		note.SetText(c.Note)
		note.SetVisible(c.Note != "")
		listLabel.SetText(c.ListLabel)
		renderLists(s, !c.CanAdd)
		if shown == nil || !reflect.DeepEqual(*shown, c) {
			renderItems(c)
		}
		cc := c
		shown = &cc
		items.SetVisible(true)
		status.SetText(c.Status)
		status.SetVisible(c.Status != "")
		add.SetLabel(c.Add)
		add.SetVisible(c.CanAdd || c.Busy)
		add.SetSensitive(c.CanAdd)
		dismiss.SetLabel(c.Dismiss)
		dismiss.SetVisible(c.CanDismiss || c.Busy)
		dismiss.SetSensitive(c.CanDismiss)
		show.SetLabel(c.ShowInTasks)
		show.SetVisible(c.ShowInTasks != "" && !c.Busy)
		spinner.SetVisible(c.Busy)
		spinner.SetSpinning(c.Busy)
		buttons.SetVisible(add.Visible() || dismiss.Visible() || show.Visible() || c.Busy)
	}
	add.ConnectClicked(func() {
		if s := store(); s != nil {
			s.Add(id, nil, func(err error) {
				if err != nil {
					p.w.log.Info("task proposal: add", "err", err)
					box.ErrorBell()
				}
			})
		}
	})
	dismiss.ConnectClicked(func() {
		if s := store(); s != nil {
			s.Dismiss(id, nil)
		}
	})
	show.ConnectClicked(func() { p.showProposedTask(id) })
	refresh()
	return &transcriptRow{root: box, update: func(assistantpanel.Content) {}, refresh: refresh}
}

// taskProposalItem is one task of the card: its title with Edit…, the due
// date, the quote and the importance that are not empty, and its line
// after the user acted.
func taskProposalItem(v tasks.ProposalItemView, edit func(int)) gtk.Widgetter {
	box := gtk.NewBox(gtk.OrientationVertical, 2)
	head := gtk.NewBox(gtk.OrientationHorizontal, 6)
	name := transcriptLabel("heading")
	name.SetText(v.Title)
	name.SetHExpand(true)
	head.Append(name)
	if v.CanEdit {
		e := gtk.NewButtonWithLabel(tasks.ProposalEdit(i18n.Tr))
		e.AddCSSClass("chip-action")
		e.SetVAlign(gtk.AlignStart)
		index := v.Index
		e.ConnectClicked(func() { edit(index) })
		head.Append(e)
	}
	box.Append(head)
	for _, line := range []string{v.Due, v.Quote, v.Importance} {
		if line == "" {
			continue
		}
		l := transcriptLabel("caption")
		l.SetText(line)
		box.Append(l)
	}
	if v.State != "" {
		l := transcriptLabel("caption")
		if v.Failed {
			l.AddCSSClass("error")
		} else {
			l.AddCSSClass("dim-label")
		}
		l.SetText(v.State)
		box.Append(l)
	}
	return box
}

// editProposedTask is a task's Edit…: New Task filled with it in the
// card's list; once saved the proposal hears the task was made in the
// editor.
func (p *assistantPanel) editProposedTask(id string, index int) bool {
	s := p.w.assist.TaskProposalStore()
	if s == nil {
		return false
	}
	q, phase := s.Proposal(id)
	if phase != assistantpanel.ProposalReady || index < 0 || index >= len(q.Items) {
		return false
	}
	if st := q.Items[index].State; st != api.ProposalItemPending && st != api.ProposalItemFailed {
		return false
	}
	f, ok := tasks.FromProposalItem(q, index, s.List(id), p.w.taskOptions().Clock(), p.w.calendarEnv())
	if !ok {
		return false
	}
	p.w.openTaskEditorWith(tasksctl.EditorRequest{Form: f}, func(api.Task) { s.Edited(id, index, nil) })
	return true
}

// proposedTaskTarget is where Show in Tasks goes: the list the tasks went
// to (the proposal's, else the card's choice) and the first task added;
// false while no task was added.
func proposedTaskTarget(q api.TaskProposal, chosen api.TaskListID) (tasks.Scope, api.TaskID, bool) {
	for _, it := range q.Items {
		if it.State != api.ProposalItemCreated || it.TaskID == "" {
			continue
		}
		// Its list is the scope: a task due later or with no date is not
		// in Today.
		list := q.ListID
		if list == "" {
			list = chosen
		}
		if list == "" {
			return tasks.DefaultScope(), it.TaskID, true
		}
		return tasks.ListScope(list), it.TaskID, true
	}
	return tasks.Scope{}, "", false
}

// showProposedTask is the card's Show in Tasks: the main window turns to
// the Tasks view on the list the tasks went to, the first task added
// selected.
func (p *assistantPanel) showProposedTask(id string) bool {
	s := p.w.assist.TaskProposalStore()
	if s == nil {
		return false
	}
	q, _ := s.Proposal(id)
	scope, task, ok := proposedTaskTarget(q, s.List(id))
	if !ok {
		return false
	}
	p.w.revealTasks(scope, task)
	return true
}
