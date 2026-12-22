// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
	"slices"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/tasks"
)

// The card of tasks the assistant proposed (docs/plans/tasks.md U17, W4):
// tasks.ProposalCardOf over the application's
// assistantpanel.TaskProposalStore (the daemon's proposal, never the
// model's words), with the list chosen among the writable task lists of
// the Calendar bridge's tasks source; Add, Edit… (New Task prefilled in
// the chosen list; once saved the proposal hears the task was made in
// the editor) and Dismiss. Nothing is created before Add or Save. The
// card of events (assistant_calendar.go) is its model; this client is the
// first with tasks, so only its panel shows the card
// (assistantpanel.Controller.ShowsTaskProposals).

// PanelTaskProposal is a card of tasks the assistant proposed: Phase
// "loading", "ready" or "missing" (Title says it is gone); Title, Note,
// ListLabel ("List:") and the list chosen (List, ListTitle) among Lists,
// which the user may change while ListEnabled; Items the tasks; Add with
// ShowAdd and CanAdd, Dismiss likewise; Busy while tasks are added;
// Status the line once nothing is open; ShowInTasks the button of a card
// with an added task ("" none); Edit each open task's Edit….
type PanelTaskProposal struct {
	ID          string          `json:"id"`
	Phase       string          `json:"phase"`
	Title       string          `json:"title"`
	Note        string          `json:"note"`
	ListLabel   string          `json:"listLabel"`
	List        string          `json:"list"`
	ListTitle   string          `json:"listTitle"`
	Lists       []PanelTaskList `json:"lists"`
	ListEnabled bool            `json:"listEnabled"`
	Items       []PanelTaskItem `json:"items"`
	Add         string          `json:"add"`
	ShowAdd     bool            `json:"showAdd"`
	CanAdd      bool            `json:"canAdd"`
	Dismiss     string          `json:"dismiss"`
	ShowDismiss bool            `json:"showDismiss"`
	CanDismiss  bool            `json:"canDismiss"`
	Busy        bool            `json:"busy"`
	Status      string          `json:"status"`
	ShowInTasks string          `json:"showInTasks"`
	Edit        string          `json:"edit"`
}

// PanelTaskList is a choice of the card's list: "List · CAPSULE".
type PanelTaskList struct {
	ID    string `json:"id"`
	Title string `json:"title"`
}

// PanelTaskItem is one task of a card (tasks.ProposalItemView).
type PanelTaskItem struct {
	Index      int    `json:"index"`
	Title      string `json:"title"`
	Due        string `json:"due"`
	Quote      string `json:"quote"`
	Importance string `json:"importance"`
	State      string `json:"state"`
	Failed     bool   `json:"failed"`
	CanEdit    bool   `json:"canEdit"`
}

// taskLists are the task lists of the Calendar bridge's tasks source
// (none without a Calendar).
func taskLists() []api.TaskList {
	if b := calendarBridge(); b != nil {
		return b.TaskSource().Snapshot().Lists
	}
	return nil
}

// taskNow is the Calendar bridge's clock (the tests' fixed one), else
// the machine's.
func taskNow() time.Time {
	if b := calendarBridge(); b != nil {
		return b.now()
	}
	return time.Now()
}

// taskCard is the card of proposal id now; nil without the store.
func (a *AssistantBridge) taskCard(id string) *PanelTaskProposal {
	s := a.panel.tasks
	if s == nil {
		return nil
	}
	tr := translator{a.host}
	out := &PanelTaskProposal{ID: id, Lists: []PanelTaskList{}, Items: []PanelTaskItem{}}
	q, phase := s.Proposal(id)
	switch phase {
	case assistantpanel.ProposalMissing:
		out.Phase, out.Title = "missing", tasks.ProposalExpired(tr)
		return out
	case assistantpanel.ProposalLoading:
		out.Phase, out.Title = "loading", a.host.T("Loading…")
		return out
	}
	env := a.calendarEnv()
	c := tasks.ProposalCardOf(q, taskNow(), env)
	out.Phase, out.Title, out.Note, out.ListLabel = "ready", c.Title, c.Note, c.ListLabel
	chosen := s.List(id)
	for _, l := range tasks.ProposalListsOf(taskLists(), chosen) {
		out.Lists = append(out.Lists, PanelTaskList{ID: string(l.ID), Title: tasks.ListWithCapsule(l, tr)})
	}
	out.List = string(chosen)
	for _, l := range out.Lists {
		if l.ID == out.List {
			out.ListTitle = l.Title
		}
	}
	out.ListEnabled = c.CanAdd && len(out.Lists) > 1
	for _, v := range c.Items {
		out.Items = append(out.Items, PanelTaskItem{Index: v.Index, Title: v.Title, Due: v.Due, Quote: v.Quote,
			Importance: v.Importance, State: v.State, Failed: v.Failed, CanEdit: v.CanEdit})
	}
	out.Add, out.CanAdd, out.ShowAdd = c.Add, c.CanAdd, c.CanAdd || c.Busy
	out.Dismiss, out.CanDismiss, out.ShowDismiss = c.Dismiss, c.CanDismiss, c.CanDismiss || c.Busy
	out.Busy, out.Status = c.Busy, c.Status
	if !c.Busy {
		out.ShowInTasks = c.ShowInTasks
	}
	out.Edit = tasks.ProposalEdit(tr)
	return out
}

// panelTaskAction runs the card's actions; handled says whether name is
// one, ok whether it was taken.
func (a *AssistantBridge) panelTaskAction(name string, args AssistantArgs) (ok, handled bool) {
	switch name {
	case "panelTaskAdd", "panelTaskDismiss", "panelTaskEdit", "panelTaskList", "panelTaskShow":
	default:
		return false, false
	}
	card := a.taskCard(args.ID)
	if card == nil || card.Phase != "ready" || !a.hasTaskCard(args.ID) {
		return false, true
	}
	s := a.panel.tasks
	switch name {
	case "panelTaskAdd":
		if !card.CanAdd {
			return false, true
		}
		s.Add(args.ID, nil, func(err error) {
			if err != nil {
				a.cfg.Log.Info("task proposal: add", "err", err)
			}
		})
	case "panelTaskDismiss":
		if !card.CanDismiss {
			return false, true
		}
		s.Dismiss(args.ID, nil)
	case "panelTaskEdit":
		return a.editProposedTask(args.ID, args.Index, card), true
	case "panelTaskList":
		if !card.ListEnabled || !slices.ContainsFunc(card.Lists, func(l PanelTaskList) bool { return l.ID == args.List }) {
			return false, true
		}
		s.SetList(args.ID, api.TaskListID(args.List))
	case "panelTaskShow":
		return a.showProposedTask(args.ID), true
	}
	return true, true
}

// hasTaskCard says whether the transcript has the card of proposal id.
func (a *AssistantBridge) hasTaskCard(id string) bool {
	for _, it := range a.panel.ctl.Items() {
		if it.Content.Kind == assistantpanel.ContentTaskProposal && it.Content.Proposal == id {
			return true
		}
	}
	return false
}

// editProposedTask is a task's Edit…: New Task filled with it in the
// card's list; once saved the proposal hears the task was made in the
// editor.
func (a *AssistantBridge) editProposedTask(id string, index int, card *PanelTaskProposal) bool {
	cal := calendarBridge()
	s := a.panel.tasks
	if cal == nil || index < 0 || index >= len(card.Items) || card.Items[index].Index != index || !card.Items[index].CanEdit {
		return false
	}
	q, _ := s.Proposal(id)
	f, ok := tasks.FromProposalItem(q, index, s.List(id), taskNow(), a.calendarEnv())
	if !ok {
		return false
	}
	cal.openTaskForm(f, func(api.Task) {
		if !a.stopped {
			s.Edited(id, index, nil)
		}
	})
	return true
}

// showProposedTask is the card's Show in Tasks: the main window turns to
// the Tasks view on the list the tasks went to, the first task added
// selected.
func (a *AssistantBridge) showProposedTask(id string) bool {
	cal := calendarBridge()
	if cal == nil {
		return false
	}
	q, _ := a.panel.tasks.Proposal(id)
	for _, it := range q.Items {
		if it.State == api.ProposalItemCreated && it.TaskID != "" {
			// Its list is the scope: a task due later or with no date
			// is not in Today.
			scope := ""
			if q.ListID != "" {
				scope = tasks.ListScope(q.ListID).Key()
			}
			a.emit(eventAssistantCalendarFollow, struct{}{})
			return cal.revealTasks(scope, it.TaskID)
		}
	}
	return false
}

// taskProposalChanged is notify.taskProposalChanged: the proposal is read
// again.
func (a *AssistantBridge) taskProposalChanged(params json.RawMessage) {
	if a.panel == nil || a.panel.tasks == nil {
		return
	}
	var n api.TaskProposalChangedNotification
	if json.Unmarshal(params, &n) != nil || n.ID == "" {
		return
	}
	a.panel.tasks.Changed(n.ID)
}
