// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"encoding/json"
	"fmt"
	"log/slog"
	"strings"
	"sync"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
)

// The sample assistant: the panel of In App over the samples
// (MALACHI_OMARCHY_SAMPLES=1), so that the panel and its proposal cards can
// be seen and tried without anyone's assistant. Everything runs in this
// process: no Claude Code, Codex, malachi-mcp, daemon or network is
// reached, nothing of the user's settings is read for it or written (the
// target is In App and the consent given, in memory only), and its answers
// are canned. Only main.cpp's run over the samples attaches it
// (MailApp::Options::assistantSamples); the tests over samples keep the
// Assistant unattached unless they ask.
//
// The panel and the card are the real ones: the controller runs the
// provider below (sampleProvider), whose session streams a canned answer
// and, for a question about tasks, a propose_task tool result naming a
// proposal that sampleCaller holds. The application's store reads and
// resolves it through sampleCaller as it would through the daemon; Add
// creates the tasks in the Calendar bridge's sample tasks source, whose
// writes change the samples. No event is proposed: the sample calendar
// does not write (its edits are a preview).
//
// The texts are the samples' only, so they stay English and untranslated.

// sampleAssistant is what the samples' Assistant runs on.
type sampleAssistant struct {
	provider *sampleProvider
	caller   *sampleCaller
}

// sampleStep is the pause between the sample session's steps (the tests'
// shorter).
var sampleStep = 40 * time.Millisecond

// AttachSampleAssistant attaches the sample assistant (omassistantAttachSamples):
// only over the samples, before any attach, not after Stop.
func (a *AssistantBridge) AttachSampleAssistant(language string) bool {
	if !a.samples || a.stopped || a.attached {
		return false
	}
	caller := &sampleCaller{loop: a.loop, tasks: map[string]api.TaskProposal{}}
	a.sample = &sampleAssistant{caller: caller, provider: &sampleProvider{caller: caller}}
	a.cfg = AssistantConfig{Log: slog.New(slog.DiscardHandler), Prompter: samplePrompter{}, Proposals: caller,
		Language: language}
	a.language = language
	a.attached = true
	a.initPanel()
	a.changed()
	return true
}

// sampleFooter is the panel field's tooltip over the samples.
const sampleFooter = "The sample assistant answers inside Malachi Mail: nothing is sent anywhere."

// --- the prompts -----------------------------------------------------------------

// samplePrompter builds no prompt: the turn's message is its text.
type samplePrompter struct{}

func (samplePrompter) Prompt(_ context.Context, p api.AssistantPromptParams) (api.PromptResult, error) {
	res := api.PromptResult{SystemPrompt: "sample"}
	if p.Input != nil {
		res.Message = p.Input.Text
	}
	return res, nil
}

// --- the provider and its session ----------------------------------------------------

// sampleProvider is the panel's provider over the samples.
type sampleProvider struct{ caller *sampleCaller }

func (*sampleProvider) Name() string     { return "Sample assistant" }
func (*sampleProvider) Model() string    { return "offline" }
func (*sampleProvider) HasConsent() bool { return true }
func (*sampleProvider) AcceptConsent()   {}

func (p *sampleProvider) Open(context.Context, assistantpanel.SessionSpec) (assistantpanel.Session, error) {
	return &sampleSession{caller: p.caller, done: make(chan struct{})}, nil
}

// sampleSession answers each turn with a canned answer.
type sampleSession struct {
	caller *sampleCaller
	done   chan struct{}

	mu     sync.Mutex
	ended  bool
	events func([]assistant.Event)
	turns  int
}

func (s *sampleSession) Running() bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	return !s.ended
}

func (s *sampleSession) Completion() <-chan struct{} { return s.done }

func (s *sampleSession) SetHandlers(events func([]assistant.Event), _ func(assistantpanel.Exit)) {
	s.mu.Lock()
	s.events = events
	s.mu.Unlock()
}

func (s *sampleSession) Terminate() {
	s.mu.Lock()
	defer s.mu.Unlock()
	if !s.ended {
		s.ended = true
		close(s.done)
	}
}

// Submit plays the turn's answer on a goroutine of its own.
func (s *sampleSession) Submit(_ context.Context, input api.PromptInput) error {
	s.mu.Lock()
	s.turns++
	turn := s.turns
	s.mu.Unlock()
	go s.play(sampleTopicOf(input.Text), turn)
	return nil
}

// emit hands the controller events, false once the session ended.
func (s *sampleSession) emit(events ...assistant.Event) bool {
	s.mu.Lock()
	f, ended := s.events, s.ended
	s.mu.Unlock()
	if ended {
		return false
	}
	if f != nil {
		f(events)
	}
	return true
}

// wait pauses n steps, false once the session ended.
func (s *sampleSession) wait(n int) bool {
	select {
	case <-s.done:
		return false
	case <-time.After(time.Duration(n) * sampleStep):
		return true
	}
}

// play streams the answer word by word, then the topic's proposal.
func (s *sampleSession) play(topic sampleTopic, turn int) {
	if !s.wait(8) {
		return
	}
	text := sampleAnswers[topic]
	for _, w := range strings.SplitAfter(text, " ") {
		if !s.emit(assistant.Event{Kind: assistant.EventTextDelta, Text: w}) || !s.wait(1) {
			return
		}
	}
	if !s.emit(assistant.Event{Kind: assistant.EventText, Text: text}) {
		return
	}
	if topic == sampleTasks {
		use := fmt.Sprintf("sample_%d", turn)
		if !s.emit(assistant.Event{Kind: assistant.EventToolUse, Tool: "propose_task", ToolUseID: use}) || !s.wait(6) {
			return
		}
		result, ok := s.caller.propose(s.done)
		if !ok {
			return
		}
		if !s.emit(assistant.Event{Kind: assistant.EventToolResult, ToolUseID: use, ResultText: result}) {
			return
		}
	}
	s.emit(assistant.Event{Kind: assistant.EventResult, Success: true, ResultText: text})
}

// sampleTopic is what an answer is about.
type sampleTopic int

const (
	sampleGeneral sampleTopic = iota
	sampleTasks
)

// sampleTopicOf reads the question: tasks and deadlines (also the Tasks
// and Deadlines action, in English or Czech) are tasks; the calendar's
// quick actions (whose Czech words name dates too) are not.
func sampleTopicOf(text string) sampleTopic {
	t := strings.ToLower(text)
	if strings.Contains(t, "list_events") || strings.Contains(t, "find_free_time") {
		return sampleGeneral
	}
	for _, w := range []string{"task", "deadline", "to-do", "todo", "úkol", "termín", "lhůt"} {
		if strings.Contains(t, w) {
			return sampleTasks
		}
	}
	return sampleGeneral
}

var sampleAnswers = map[sampleTopic]string{
	sampleGeneral: "**This is the sample assistant.** It answers inside Malachi Mail over the invented sample " +
		"mail: no model is asked, and nothing you type or select is sent anywhere.\n\n" +
		"To see what the assistant can propose:\n\n" +
		"- ask about **tasks** or **deadlines**, or press *Tasks and Deadlines* with a message selected: " +
		"a card of tasks to add follows the answer",
	sampleTasks: "**Sample answer:** nothing was read or sent, the tasks below are invented.\n\n" +
		"The mail about the offer for example.com leaves three things to do:\n\n" +
		"1. Send the revised offer, by Friday\n" +
		"2. Book a room for the kick-off\n" +
		"3. Ask for the signed contract\n\n" +
		"The card below adds them to your tasks; nothing is created until you press **Add**.",
}

// --- the proposals ---------------------------------------------------------------

// sampleCaller stands in for the daemon's task proposals
// (assistant.taskProposal*): it holds the sample session's proposals and
// adds what is accepted to the Calendar bridge's sample tasks. Its map is
// touched on the loop only; the event proposals are not found.
type sampleCaller struct {
	loop  *Loop
	next  int
	tasks map[string]api.TaskProposal
}

// sampleOnLoop runs f on the loop and waits for the value it hands done (false
// when stop closed first).
func sampleOnLoop[T any](l *Loop, stop <-chan struct{}, f func(done func(T))) (T, bool) {
	ch := make(chan T, 1)
	l.Post(func() { f(func(v T) { ch <- v }) })
	select {
	case v := <-ch:
		return v, true
	case <-stop:
		var zero T
		return zero, false
	}
}

// propose makes a proposal of tasks and is the tool's result text.
func (c *sampleCaller) propose(stop <-chan struct{}) (string, bool) {
	return sampleOnLoop(c.loop, stop, func(done func(string)) {
		c.next++
		done(c.proposeTasks())
	})
}

func (c *sampleCaller) proposeTasks() string {
	now := taskNow()
	loc := c.zone()
	day := func(n int) *api.TaskDue {
		return &api.TaskDue{Date: api.Date(now.In(loc).AddDate(0, 0, n).Format("2006-01-02"))}
	}
	text := func(s string) *string { return &s }
	high := api.TaskImportanceHigh
	var list api.TaskListID
	for _, l := range taskLists() {
		if l.IsDefault && !l.ReadOnly {
			list = l.ID
		}
	}
	id := fmt.Sprintf("tp_sample_%d", c.next)
	c.tasks[id] = api.TaskProposal{ID: id, CreatedAt: now, ExpiresAt: now.Add(api.TaskProposalLifetime), ListID: list,
		Note: "From the invented mail about the offer for example.com",
		Items: []api.TaskProposalItem{
			{Task: api.TaskInput{Title: text("Send the revised offer to example.com"), Due: day(2), Importance: &high},
				Quote: "Could you send us the revised offer by Friday?", State: api.ProposalItemPending},
			{Task: api.TaskInput{Title: text("Book a room for the kick-off"), Due: day(5)}, State: api.ProposalItemPending},
			{Task: api.TaskInput{Title: text("Ask for the signed contract")}, State: api.ProposalItemPending},
		}}
	return "task proposal " + id + " is pending: 3 tasks (sample)."
}

// zone is the Calendar's zone, else the local one.
func (c *sampleCaller) zone() *time.Location {
	if b := calendarBridge(); b != nil {
		return b.loc
	}
	return time.Local
}

// Call answers the proposal stores' calls; any other method is not found.
func (c *sampleCaller) Call(ctx context.Context, method string, params any, result any) error {
	raw, err := json.Marshal(params)
	if err != nil {
		return err
	}
	type answer struct {
		out any
		err error
	}
	v, ok := sampleOnLoop(c.loop, ctx.Done(), func(done func(answer)) {
		c.answer(method, raw, func(out any, err error) { done(answer{out, err}) })
	})
	if !ok {
		return ctx.Err()
	}
	if v.err != nil {
		return v.err
	}
	out, err := json.Marshal(v.out)
	if err != nil {
		return err
	}
	return json.Unmarshal(out, result)
}

// open says whether an item of a proposal still waits for the user.
func sampleOpen(s api.EventProposalItemState) bool {
	return s == api.ProposalItemPending || s == api.ProposalItemFailed
}

// samplePicked says whether item i is one of items (nil all).
func samplePicked(items []int, i int) bool {
	if items == nil {
		return true
	}
	for _, x := range items {
		if x == i {
			return true
		}
	}
	return false
}

// answer runs a call on the loop; done gets its result.
func (c *sampleCaller) answer(method string, raw []byte, done func(any, error)) {
	taskGone := &api.Error{Code: api.CodeTaskProposalNotFound, Message: "no such proposal"}
	switch method {
	case api.MethodAssistantTaskProposalGet:
		var p api.AssistantTaskProposalGetParams
		_ = json.Unmarshal(raw, &p)
		q, ok := c.tasks[p.ID]
		if !ok {
			done(nil, taskGone)
			return
		}
		done(api.AssistantTaskProposalGetResult{Proposal: q}, nil)
	case api.MethodAssistantTaskProposalResolve:
		var p api.AssistantTaskProposalResolveParams
		_ = json.Unmarshal(raw, &p)
		q, ok := c.tasks[p.ID]
		if !ok {
			done(nil, taskGone)
			return
		}
		q.Items = append([]api.TaskProposalItem(nil), q.Items...)
		if p.Action == api.ProposalAccept && p.ListID != "" {
			q.ListID = p.ListID
		}
		var todo []int
		for i := range q.Items {
			if !sampleOpen(q.Items[i].State) || !samplePicked(p.Items, i) {
				continue
			}
			switch p.Action {
			case api.ProposalAccept:
				todo = append(todo, i)
			case api.ProposalDismiss:
				q.Items[i].State = api.ProposalItemDismissed
			case api.ProposalEdited:
				q.Items[i].State = api.ProposalItemEdited
			}
		}
		c.addTasks(q, todo, func(q api.TaskProposal) {
			c.tasks[q.ID] = q
			done(api.AssistantTaskProposalResolveResult{Proposal: q}, nil)
		})
	default:
		done(nil, &api.Error{Code: api.CodeMethodNotFound, Message: "not over the samples"})
	}
}

// sampleFailed is an item's error from a source's.
func sampleFailed(e *api.Error) *api.EventProposalError {
	return &api.EventProposalError{Code: e.Code, Message: e.Message}
}

// addTasks creates items todo of q one after the other in the sample
// tasks source, then hands q on.
func (c *sampleCaller) addTasks(q api.TaskProposal, todo []int, done func(api.TaskProposal)) {
	if len(todo) == 0 {
		done(q)
		return
	}
	// Only into the sample tasks: never a daemon's.
	b := calendarBridge()
	if b == nil || !b.samples {
		for _, i := range todo {
			q.Items[i].State, q.Items[i].Error = api.ProposalItemFailed, sampleFailed(&api.Error{Code: api.CodeNotImplemented, Message: "no sample tasks"})
		}
		done(q)
		return
	}
	i := todo[0]
	it := q.Items[i]
	b.TaskSource().Create(api.TaskCreateParams{ListID: q.ListID, Task: it.Task, Message: it.Message}, func(t *api.Task, e *api.Error) {
		switch {
		case e != nil:
			q.Items[i].State, q.Items[i].Error = api.ProposalItemFailed, sampleFailed(e)
		case t != nil:
			q.Items[i].State, q.Items[i].TaskID, q.Items[i].Error = api.ProposalItemCreated, t.ID, nil
		}
		c.addTasks(q, todo[1:], done)
	})
}
