// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
	"fmt"
	"slices"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/integrations"
	"github.com/schotek/malachi/ui/internal/jira"
	"github.com/schotek/malachi/ui/internal/rules"
	"github.com/schotek/malachi/ui/internal/rulesctl"
)

// The mail rules (docs/plans/rules.md R14) for the Qt window: the GTK
// client's ui/internal/window/preferences_rules.go, rules_editor.go and
// rules_menus.go without their widgets, over ui/internal/rulesctl's
// controllers and ui/internal/rules' texts as they are:
//
//   - the window's controller (rules_menus.go rulesController): what the
//     context menus offer (Offer, synchronous: Create Rule from Message…
//     of a message, Apply Rules… of a folder), Create Rule from Message…
//     (createFromMessage: the editor prefilled by rules.FromMessage) and
//     Apply Rules… (apply: its question, the progress line "rules.busy",
//     the result as "rules.toast");
//   - Preferences → Rules (preferences_rules.go) while the page shows
//     (pageEnter … pageLeave): its state "rules.page"; toggle (a rule that
//     sends mail asks first), move (Ctrl+Up/Down, Alt+Up/Down), remove
//     (asked first), edit, add; its toasts "rules.prefsToast";
//   - the editor of one rule (rules_editor.go), one at a time: its state
//     "rules.editor", its window asked for with "rules.editorShow", the
//     editor* actions.
//
// Every question ("rules.question", owner "main", "prefs" or "editor"; in
// the Calendar's shape, questions.go) is answered with answerQuestion; one
// whose window went is withdrawn ("rules.questionClosed").
// notify.rulesChanged reads the rules again, notify.accountsChanged the
// accounts and folders the page and the editor name.

// The kinds of the events (rulesbridge.h).
const (
	eventRulesPage           = "rules.page"
	eventRulesEditor         = "rules.editor"
	eventRulesEditorShow     = "rules.editorShow"
	eventRulesToast          = "rules.toast"
	eventRulesPrefsToast     = "rules.prefsToast"
	eventRulesBusy           = "rules.busy"
	eventRulesQuestion       = "rules.question"
	eventRulesQuestionClosed = "rules.questionClosed"
)

// The owners of a question: the main window (Apply Rules…), Preferences
// (a switch, Remove), the editor's window (Save).
const (
	rulesOwnerMain   = "main"
	rulesOwnerPrefs  = "prefs"
	rulesOwnerEditor = "editor"
)

// RulesBridge is the mail rules of the window.
type RulesBridge struct {
	host    Host
	loop    *Loop
	call    board.Caller
	loc     *time.Location
	stopped bool
	// spawn runs a call off the loop (rulesctl.Options.Spawn); nil is a
	// goroutine. The tests count the calls in flight with it.
	spawn func(func())

	// menu is the main window's controller (rules_menus.go); page
	// Preferences → Rules' while it shows (nil otherwise).
	menu    *rulesctl.Controller
	page    *rulesctl.Controller
	pageErr string
	// editor is the open editor (nil none).
	editor *ruleEditor

	pageOut, editorOut channel

	questions    map[int]rulesPending
	nextQuestion int
}

// ruleEditor is the open editor and the accounts and folders it offers:
// Preferences' (the page's Directory, as GTK's openEditor) or its own,
// read from the daemon (a message's Create Rule…).
type ruleEditor struct {
	ctl       *rulesctl.Editor
	dir       *rulesctl.Directory
	ownDir    bool
	fromPrefs bool
}

// rulesPending is a question asked and not answered yet.
type rulesPending struct {
	owner  string
	answer func(ok bool)
}

// NewRulesBridge is the mail rules over host, their calls through call;
// the window's controller reads the rules at once (again at connecting).
func NewRulesBridge(host Host, loop *Loop, call board.Caller) *RulesBridge {
	r := &RulesBridge{host: host, loop: loop, call: call, loc: time.Local, questions: map[int]rulesPending{}}
	r.menu = rulesctl.NewController(r.opts())
	r.menu.OnQuestion = func(q rules.Question, answer func(bool)) { r.ask(rulesOwnerMain, q, answer) }
	r.menu.OnToast = func(text string) { r.emit(eventRulesToast, textEvent{Text: text}) }
	r.menu.OnBusy = func(text string) { r.emit(eventRulesBusy, textEvent{Text: text}) }
	r.menu.Refresh()
	return r
}

func (r *RulesBridge) tr() translator { return translator{r.host} }

// opts are what every controller runs with (window/rules_notify.go
// rulesOptions): the loop, the catalogs, the headers' date, the folders'
// names (ruleFolderName) and the usual sentence of a failed call.
func (r *RulesBridge) opts() rulesctl.Options {
	tr := r.tr()
	return rulesctl.Options{
		Caller:      r.call,
		Loop:        r.loop,
		Spawn:       r.spawn,
		Tr:          tr,
		Date:        func(t time.Time) string { return boardDates{host: r.host, loc: r.loc}.DateTime(t) },
		AccountName: ruleAccountName,
		FolderName:  func(f api.Folder) string { return ruleFolderName(f, tr) },
		RPCText:     func(what string, err error) string { return r.host.RPCText(what, FailureJSON(err)) },
	}
}

// ruleAccountName names an account as the sidebar does (window/model.go
// accountLabel): its name, else its address.
func ruleAccountName(a api.Account) string {
	if name := strings.TrimSpace(a.Config.Name); name != "" {
		return name
	}
	return strings.TrimSpace(a.Config.Email)
}

// ruleFolderName names a folder in the rules' choices
// (window/rules_notify.go rulesFolderName over folders.go folderTitle): a
// role folder or an issue tracker's view by its localised name, any other
// by its display path, so that two subfolders of one name differ.
func ruleFolderName(f api.Folder, tr translator) string {
	if f.Role != api.RoleNone && f.Role != "" || f.Virtual != "" {
		switch f.Role {
		case api.RoleInbox:
			return tr.C("folder", "Inbox")
		case api.RoleDrafts:
			return tr.C("folder", "Drafts")
		case api.RoleSent:
			return tr.C("folder", "Sent")
		case api.RoleTrash:
			return tr.C("folder", "Trash")
		case api.RoleJunk:
			return tr.C("folder", "Junk")
		case api.RoleArchive:
			return tr.C("folder", "Archive")
		case api.RoleAll:
			return tr.C("folder", "All Mail")
		case api.RoleOutbox:
			return tr.C("folder", "Outbox")
		}
		if view := jira.VirtualFolderTitle(f.Virtual, tr); view != "" {
			return view
		}
		return f.Name
	}
	if f.Path != "" {
		return f.Path
	}
	return f.Name
}

// --- the menus -------------------------------------------------------------------

// rulesOfferArgs are Offer's arguments: the account (its kind), its folder
// (id, role, selectable, virtual) and how many messages are selected (0
// for a folder's menu).
type rulesOfferArgs struct {
	AccountID   string     `json:"accountId"`
	AccountKind string     `json:"accountKind"`
	Folder      api.Folder `json:"folder"`
	Count       int        `json:"count"`
}

// RulesOffer is what the context menus offer (rules_menus.go):
// CreateRule, Create Rule from Message… of one message of a mail account
// in a folder other than the outbox, the drafts and the sent mail
// (rules.CanCreateFrom); ApplyRules, Apply Rules… of a mail account's
// folder that holds messages (rules.CanApplyIn), ApplyEnabled when an
// enabled rule runs on the account's mail. Nothing for an older daemon
// without the rules.
type RulesOffer struct {
	CreateRule   bool `json:"createRule"`
	ApplyRules   bool `json:"applyRules"`
	ApplyEnabled bool `json:"applyEnabled"`
}

// Offer is what the menus of raw's message or folder offer.
func (r *RulesBridge) Offer(raw []byte) RulesOffer {
	var a rulesOfferArgs
	if r.stopped || json.Unmarshal(raw, &a) != nil || !r.menu.Available() {
		return RulesOffer{}
	}
	acc := api.Account{ID: api.AccountID(a.AccountID), Config: api.AccountConfig{Kind: api.AccountKind(a.AccountKind)}}
	if acc.ID == "" || !integrations.ShowsInAccounts(acc) {
		return RulesOffer{}
	}
	var out RulesOffer
	out.CreateRule = a.Count == 1 && rules.CanCreateFrom(a.Folder.Role)
	if rules.CanApplyIn(a.Folder) {
		out.ApplyRules = true
		out.ApplyEnabled = r.menu.AppliesTo(acc.ID)
	}
	return out
}

// --- actions -------------------------------------------------------------------

// rulesArgs are the actions' arguments; each reads its own.
type rulesArgs struct {
	ID         string          `json:"id"`
	On         bool            `json:"on"`
	Delta      int             `json:"delta"`
	Index      int             `json:"index"`
	Choice     int             `json:"choice"`
	Text       string          `json:"text"`
	Kind       string          `json:"kind"`
	AccountID  string          `json:"accountId"`
	FolderID   string          `json:"folderId"`
	FolderName string          `json:"folderName"`
	Message    json.RawMessage `json:"message"`
}

// Action runs an action with its arguments' JSON; false when it was none
// or did nothing.
func (r *RulesBridge) Action(name string, raw []byte) bool {
	if r.stopped {
		return false
	}
	if name == "answerQuestion" {
		var a sigAnswerArgs
		if json.Unmarshal(raw, &a) != nil {
			return false
		}
		return r.answer(a.ID, a.Choice)
	}
	var a rulesArgs
	if len(raw) > 0 && json.Unmarshal(raw, &a) != nil {
		return false
	}
	switch name {
	case "pageEnter":
		r.pageEnter()
		return true
	case "pageLeave":
		return r.pageLeave()
	case "toggle":
		if r.page == nil {
			return false
		}
		if _, ok := r.page.Rule(a.ID); !ok {
			return false
		}
		r.page.Toggle(a.ID, a.On)
		return true
	case "move":
		return r.page != nil && r.page.MoveBy(a.ID, a.Delta)
	case "remove":
		if r.page == nil {
			return false
		}
		if _, ok := r.page.Rule(a.ID); !ok {
			return false
		}
		r.page.Remove(a.ID)
		return true
	case "edit":
		return r.editRule(a.ID)
	case "add":
		return r.addRule()
	case "createFromMessage":
		return r.createFromMessage(a.Message)
	case "apply":
		if a.AccountID == "" || a.FolderID == "" || !r.menu.Available() {
			return false
		}
		r.menu.Apply(api.AccountID(a.AccountID), api.FolderID(a.FolderID), a.FolderName)
		return true
	case "retranslate":
		r.publishPage()
		r.publishEditor()
		return true
	}
	return r.editorAction(name, a)
}

// Notify: notify.rulesChanged reads the rules again (rules_notify.go
// dispatchRules).
func (r *RulesBridge) Notify(method string, params json.RawMessage) {
	if r.stopped || method != api.NotifyRulesChanged {
		return
	}
	r.menu.Handle(method, params)
	if r.page != nil {
		r.page.Handle(method, params)
	}
}

// AccountsChanged is notify.accountsChanged: the page's accounts and
// folders, and an editor's own, are read again.
func (r *RulesBridge) AccountsChanged() {
	if r.stopped {
		return
	}
	if r.page != nil {
		r.page.Handle(api.NotifyAccountsChanged, nil)
	}
	if ed := r.editor; ed != nil && ed.ownDir && ed.dir.Loaded() {
		ed.dir.Load()
	}
}

// ConnectionChanged: the rules are read again after connecting
// (rules_menus.go rulesRefresh), the page's too.
func (r *RulesBridge) ConnectionChanged(connected bool) {
	if r.stopped || !connected {
		return
	}
	r.menu.Refresh()
	if r.page != nil {
		r.page.Dir.Load()
		r.page.Refresh()
	}
}

// Stop ends it: no answer is taken any more.
func (r *RulesBridge) Stop() {
	if r.stopped {
		return
	}
	r.stopped = true
	r.menu.Stop()
	if r.page != nil {
		r.page.Stop()
		r.page = nil
	}
	if ed := r.editor; ed != nil {
		ed.ctl.Close()
		if ed.ownDir {
			ed.dir.Stop()
		}
		r.editor = nil
	}
	r.questions = map[int]rulesPending{}
}

// --- Preferences → Rules ---------------------------------------------------------

// pageEnter makes the page's controller as the page shows (bindRules):
// it reads the rules and the accounts and folders they name.
func (r *RulesBridge) pageEnter() {
	if r.page != nil {
		r.publishPage()
		return
	}
	c := rulesctl.NewController(r.opts())
	c.OnChange = func() {
		if r.page != c {
			return
		}
		// The last failed load as a toast, once (preferences_rules.go
		// render).
		if e := c.Error(); e != r.pageErr {
			r.pageErr = e
			if e != "" {
				r.emit(eventRulesPrefsToast, textEvent{Text: e})
			}
		}
		r.publishPage()
	}
	c.OnToast = func(text string) { r.emit(eventRulesPrefsToast, textEvent{Text: text}) }
	c.OnQuestion = func(q rules.Question, answer func(bool)) { r.ask(rulesOwnerPrefs, q, answer) }
	r.page, r.pageErr = c, ""
	c.Start()
	r.publishPage()
}

// pageLeave stops the page's controller as the window closes; an editor
// opened from it goes with it (GTK's dialog goes with its parent).
func (r *RulesBridge) pageLeave() bool {
	if r.page == nil {
		return false
	}
	r.page.Stop()
	r.page = nil
	r.withdraw(rulesOwnerPrefs)
	if r.editor != nil && r.editor.fromPrefs {
		r.closeEditor()
	}
	r.publishPage()
	return true
}

// editRule is a row's Edit…: the editor of the stored rule.
func (r *RulesBridge) editRule(id string) bool {
	page := r.page
	if page == nil {
		return false
	}
	rule, ok := page.Rule(id)
	if !ok {
		return false
	}
	return r.openEditor(rules.FromRule(rule), &rule, page.Dir, false, true, func() {
		if r.page == page {
			page.Refresh()
		}
	})
}

// addRule is Add Rule…: a new rule for the first mail account
// (preferences_rules.go openEditor).
func (r *RulesBridge) addRule() bool {
	page := r.page
	if page == nil {
		return false
	}
	var account api.AccountID
	if accounts := page.Dir.Accounts(); len(accounts) > 0 {
		account = accounts[0].ID
	}
	return r.openEditor(rules.NewForm(account), nil, page.Dir, false, true, func() {
		if r.page == page {
			page.Refresh()
		}
	})
}

// RulesPageState is Preferences → Rules: Shown while the page is entered;
// Available false for a daemon without the rules; the texts of the page
// (ui/internal/rules) and its rows in the order the rules run, once
// rules.list answered.
type RulesPageState struct {
	Shown            bool           `json:"shown"`
	Available        bool           `json:"available"`
	Loaded           bool           `json:"loaded"`
	Title            string         `json:"title"`
	Description      string         `json:"description"`
	EmptyTitle       string         `json:"emptyTitle"`
	EmptyDescription string         `json:"emptyDescription"`
	AddLabel         string         `json:"addLabel"`
	EditLabel        string         `json:"editLabel"`
	RemoveLabel      string         `json:"removeLabel"`
	EnabledTip       string         `json:"enabledTip"`
	Rows             []RuleRowState `json:"rows"`
}

// RuleRowState is a rule's row (rules.Row): its name, the lines under it
// (Subtitle: the conditions, the actions, then the account · how often it
// acted, as GTK's subtitle), why the daemon turned it off (Problem, a
// warning), whether it sends mail, its switch, and whether a write of it
// runs (Busy: dimmed).
type RuleRowState struct {
	ID          string `json:"id"`
	Title       string `json:"title"`
	Subtitle    string `json:"subtitle"`
	Conditions  string `json:"conditions"`
	Actions     string `json:"actions"`
	Scope       string `json:"scope"`
	Status      string `json:"status"`
	Problem     string `json:"problem"`
	Outgoing    bool   `json:"outgoing"`
	Enabled     bool   `json:"enabled"`
	Busy        bool   `json:"busy"`
	CanMoveUp   bool   `json:"canMoveUp"`
	CanMoveDown bool   `json:"canMoveDown"`
}

// PageState is the page's state.
func (r *RulesBridge) PageState() RulesPageState {
	tr := r.tr()
	out := RulesPageState{Title: rules.PageTitle(tr), Description: rules.PageDescription(tr),
		EmptyTitle: rules.EmptyTitle(tr), EmptyDescription: rules.EmptyDescription(tr),
		AddLabel: rules.AddRule(tr), EditLabel: rules.EditRule(tr), RemoveLabel: rules.RemoveRule(tr),
		EnabledTip: rules.EnabledTooltip(tr), Rows: []RuleRowState{}}
	c := r.page
	if c == nil {
		return out
	}
	out.Shown, out.Available, out.Loaded = true, c.Available(), c.Loaded()
	if !c.Loaded() {
		return out
	}
	rows := c.Rows()
	for i, row := range rows {
		// The scope and the status are not a sentence: a name and a count.
		lines := []string{row.Conditions, row.Actions, row.Scope + " · " + row.Status}
		out.Rows = append(out.Rows, RuleRowState{ID: row.ID, Title: row.Title, Subtitle: strings.Join(lines, "\n"),
			Conditions: row.Conditions, Actions: row.Actions, Scope: row.Scope, Status: row.Status,
			Problem: row.Problem, Outgoing: row.Outgoing, Enabled: row.Enabled, Busy: c.Busy(row.ID),
			CanMoveUp: i > 0, CanMoveDown: i < len(rows)-1})
	}
	return out
}

func (r *RulesBridge) publishPage() {
	r.schedule(&r.pageOut, eventRulesPage, func() any { return r.PageState() })
}

// --- Create Rule from Message… ----------------------------------------------------

// createFromMessage is Create Rule from Message… (rules_menus.go
// createRuleFromSelection): the editor of a new rule made from raw, the
// message's summary (api.MessageSummary: its account, sender and bulk
// classification), with the accounts and folders read from the daemon.
func (r *RulesBridge) createFromMessage(raw json.RawMessage) bool {
	var m api.MessageSummary
	if len(raw) == 0 || json.Unmarshal(raw, &m) != nil || m.AccountID == "" || !r.menu.Available() {
		return false
	}
	dir := rulesctl.NewDirectory(r.opts())
	menu := r.menu
	if !r.openEditor(rules.FromMessage(m, m.AccountID, r.tr()), nil, dir, true, false, func() { menu.Refresh() }) {
		return false
	}
	dir.Load()
	return true
}

// --- the editor ------------------------------------------------------------------

// openEditor opens the editor of form over dir (old: the stored rule, nil
// for a new one); saved runs once the daemon stored it, after the editor
// closed. With an editor open already its window is raised and nothing
// else happens (one editor at a time, as every dialog of this client).
func (r *RulesBridge) openEditor(form rules.Form, old *api.Rule, dir *rulesctl.Directory, ownDir, fromPrefs bool, saved func()) bool {
	if r.editor != nil {
		if ownDir {
			dir.Stop()
		}
		r.loop.Post(func() { r.emit(eventRulesEditorShow, struct{}{}) })
		return false
	}
	ed := &ruleEditor{dir: dir, ownDir: ownDir, fromPrefs: fromPrefs}
	ctl := rulesctl.NewEditor(r.opts(), dir, form, old)
	ed.ctl = ctl
	ctl.OnChange = func() {
		if r.editor == ed {
			r.publishEditor()
		}
	}
	ctl.OnQuestion = func(q rules.Question, answer func(bool)) { r.ask(rulesOwnerEditor, q, answer) }
	ctl.OnSaved = func(api.Rule) {
		if r.editor != ed {
			return
		}
		r.closeEditor()
		if saved != nil {
			saved()
		}
	}
	r.editor = ed
	r.publishEditor()
	// After the state: the window draws it as it is made.
	r.loop.Post(func() { r.emit(eventRulesEditorShow, struct{}{}) })
	return true
}

// closeEditor closes the editor (Cancel, Escape, the window closed, or
// saved): what runs comes to nothing.
func (r *RulesBridge) closeEditor() bool {
	ed := r.editor
	if ed == nil {
		return false
	}
	r.editor = nil
	ed.ctl.Close()
	if ed.ownDir {
		ed.dir.Stop()
	}
	r.withdraw(rulesOwnerEditor)
	r.publishEditor()
	return true
}

// choiceValues are the values a condition of the field is chosen from
// (a bulk kind, attachments present or none); nil for a typed value.
func choiceValues(f api.RuleField) []string {
	switch rules.ValueKindOf(f) {
	case rules.ValueBulk:
		return rules.BulkValues
	case rules.ValueBool:
		return []string{rules.ValueTrue, rules.ValueFalse}
	}
	return nil
}

// editorAction runs an action of the editor (rules_editor.go wire and the
// rows' handlers); choices are positions in the state's lists.
func (r *RulesBridge) editorAction(name string, a rulesArgs) bool {
	ed := r.editor
	if ed == nil {
		return false
	}
	c := ed.ctl
	f := c.Form()
	condition := a.Index >= 0 && a.Index < len(f.Conditions)
	action := a.Index >= 0 && a.Index < len(f.Actions)
	switch name {
	case "editorClose":
		return r.closeEditor()
	case "editorName":
		c.SetName(a.Text)
	case "editorAccount":
		choices := c.AccountChoices()
		if a.Choice < 0 || a.Choice >= len(choices) {
			return false
		}
		c.SetAccount(choices[a.Choice].ID)
	case "editorMatch":
		m := api.RuleMatchAll
		if a.Choice == 1 {
			m = api.RuleMatchAny
		}
		c.SetMatch(m)
	case "editorStop":
		c.SetStop(a.On)
	case "editorEnabled":
		c.SetEnabled(a.On)
	case "editorAddCondition":
		if len(f.Conditions) >= api.MaxRuleConditions {
			return false
		}
		c.AddCondition()
	case "editorRemoveCondition":
		if !condition {
			return false
		}
		c.RemoveCondition(a.Index)
	case "editorConditionField":
		if !condition || a.Choice < 0 || a.Choice >= len(rules.Fields) {
			return false
		}
		c.SetConditionField(a.Index, rules.Fields[a.Choice])
	case "editorConditionOp":
		if !condition {
			return false
		}
		ops := rules.OperatorsFor(f.Conditions[a.Index].Field)
		if a.Choice < 0 || a.Choice >= len(ops) {
			return false
		}
		c.SetConditionOp(a.Index, ops[a.Choice])
	case "editorConditionValue":
		if !condition || choiceValues(f.Conditions[a.Index].Field) != nil {
			return false
		}
		c.SetConditionValue(a.Index, a.Text)
	case "editorConditionChoice":
		if !condition {
			return false
		}
		values := choiceValues(f.Conditions[a.Index].Field)
		if a.Choice < 0 || a.Choice >= len(values) {
			return false
		}
		c.SetConditionValue(a.Index, values[a.Choice])
	case "editorAddAction":
		before := len(f.Actions)
		c.AddAction(api.RuleActionKind(a.Kind))
		return len(c.Form().Actions) > before
	case "editorRemoveAction":
		if !action {
			return false
		}
		c.RemoveAction(a.Index)
	case "editorActionFolder":
		folders := c.MoveFolders()
		if !action || a.Choice < 0 || a.Choice > len(folders) {
			return false
		}
		var id api.FolderID
		if a.Choice > 0 {
			id = folders[a.Choice-1].ID
		}
		c.SetActionFolder(a.Index, id)
	case "editorActionTo":
		if !action {
			return false
		}
		c.SetActionTo(a.Index, a.Text)
	case "editorActionSubject":
		if !action {
			return false
		}
		c.SetActionSubject(a.Index, a.Text)
	case "editorActionText":
		if !action {
			return false
		}
		c.SetActionText(a.Index, a.Text)
	case "editorTestFolder":
		c.SetTest(a.Choice)
	case "editorTest":
		if !c.CanTest() {
			return false
		}
		c.Test()
	case "editorSave":
		if !c.CanSave() {
			return false
		}
		c.Save()
	default:
		return false
	}
	return true
}

// RuleEditorState is the editor (rules_editor.blp): Open while there is
// one; Key what the rows are built from (structureKey: the conditions'
// fields, the actions' kinds, the account and the folders a Move To
// offers), so that the window builds its rows anew only when it changes
// and a field being typed in keeps the keyboard; the rest what each row
// shows, every text ui/internal/rules', every value of the rule as
// typed. A choice is its labels and the position chosen.
type RuleEditorState struct {
	Open              bool                 `json:"open"`
	Key               string               `json:"key"`
	Title             string               `json:"title"`
	Cancel            string               `json:"cancel"`
	Save              string               `json:"save"`
	CanSave           bool                 `json:"canSave"`
	Saving            bool                 `json:"saving"`
	Error             string               `json:"error"`
	NameLabel         string               `json:"nameLabel"`
	Name              string               `json:"name"`
	NameProblem       string               `json:"nameProblem"`
	AccountLabel      string               `json:"accountLabel"`
	Accounts          []string             `json:"accounts"`
	Account           int                  `json:"account"`
	MatchLabel        string               `json:"matchLabel"`
	Matches           []string             `json:"matches"`
	Match             int                  `json:"match"`
	Conditions        []RuleConditionState `json:"conditions"`
	ConditionsProblem string               `json:"conditionsProblem"`
	AddCondition      string               `json:"addCondition"`
	CanAddCondition   bool                 `json:"canAddCondition"`
	ActionsHeading    string               `json:"actionsHeading"`
	Actions           []RuleActionState    `json:"actions"`
	ActionsProblem    string               `json:"actionsProblem"`
	AddAction         string               `json:"addAction"`
	Available         []RuleKindChoice     `json:"available"`
	RemoveRow         string               `json:"removeRow"`
	StopLabel         string               `json:"stopLabel"`
	StopHint          string               `json:"stopHint"`
	Stop              bool                 `json:"stop"`
	EnabledLabel      string               `json:"enabledLabel"`
	Enabled           bool                 `json:"enabled"`
	TestLabel         string               `json:"testLabel"`
	TestFolders       []string             `json:"testFolders"`
	TestFolder        int                  `json:"testFolder"`
	TestButton        string               `json:"testButton"`
	CanTest           bool                 `json:"canTest"`
	Testing           bool                 `json:"testing"`
	TestText          string               `json:"testText"`
	TestFailed        bool                 `json:"testFailed"`
}

// RuleConditionState is a row of the conditions: the field, the operator
// (the field's own), and the value typed (Value, with its Placeholder) or
// chosen (Choice: Choices, ChoiceIndex); the problem under it.
type RuleConditionState struct {
	Fields      []string `json:"fields"`
	Field       int      `json:"field"`
	Ops         []string `json:"ops"`
	Op          int      `json:"op"`
	Choice      bool     `json:"choice"`
	Choices     []string `json:"choices"`
	ChoiceIndex int      `json:"choiceIndex"`
	Value       string   `json:"value"`
	Placeholder string   `json:"placeholder"`
	Problem     string   `json:"problem"`
}

// RuleActionState is a row of the actions: its kind and name; Move To's
// folders (Choose a Folder first) and the one chosen; Forward To's
// address; Reply Automatically's subject and text; the line under an
// outgoing action (Hint); the problem under it.
type RuleActionState struct {
	Kind               string   `json:"kind"`
	Title              string   `json:"title"`
	Folders            []string `json:"folders"`
	Folder             int      `json:"folder"`
	To                 string   `json:"to"`
	ToPlaceholder      string   `json:"toPlaceholder"`
	Subject            string   `json:"subject"`
	SubjectPlaceholder string   `json:"subjectPlaceholder"`
	Text               string   `json:"text"`
	TextPlaceholder    string   `json:"textPlaceholder"`
	Hint               string   `json:"hint"`
	Problem            string   `json:"problem"`
}

// RuleKindChoice is an item of Add Action.
type RuleKindChoice struct {
	Kind  string `json:"kind"`
	Title string `json:"title"`
}

// editorKey is what the editor's rows are built from
// (rules_editor.go structureKey).
func editorKey(c *rulesctl.Editor) string {
	f := c.Form()
	var b strings.Builder
	for _, x := range f.Conditions {
		fmt.Fprintf(&b, "c:%s;", x.Field)
	}
	for _, a := range f.Actions {
		fmt.Fprintf(&b, "a:%s;", a.Kind)
	}
	fmt.Fprintf(&b, "acc:%s;", f.AccountID)
	for _, fo := range c.MoveFolders() {
		fmt.Fprintf(&b, "mf:%s;", fo.ID)
	}
	return b.String()
}

// EditorState is the editor's state.
func (r *RulesBridge) EditorState() RuleEditorState {
	ed := r.editor
	if ed == nil {
		return RuleEditorState{}
	}
	c := ed.ctl
	tr := r.tr()
	f := c.Form()
	out := RuleEditorState{Open: true, Key: editorKey(c), Title: c.Title(),
		Cancel: tr.T("_Cancel"), Save: tr.T("_Save"), CanSave: c.CanSave(), Saving: c.Saving(), Error: c.SaveError(),
		NameLabel: rules.NameLabel(tr), Name: f.Name, NameProblem: c.NameProblem(),
		AccountLabel: rules.AccountLabel(tr), Accounts: []string{},
		MatchLabel: rules.MatchLabel(tr),
		Matches:    []string{rules.MatchText(api.RuleMatchAll, tr), rules.MatchText(api.RuleMatchAny, tr)},
		Conditions: []RuleConditionState{}, ConditionsProblem: c.ConditionsProblem(),
		AddCondition: rules.AddCondition(tr), CanAddCondition: len(f.Conditions) < api.MaxRuleConditions,
		ActionsHeading: rules.ActionsHeading(tr), Actions: []RuleActionState{}, ActionsProblem: c.ActionsProblem(),
		AddAction: rules.AddAction(tr), Available: []RuleKindChoice{}, RemoveRow: rules.RemoveRow(tr),
		StopLabel: rules.StopLabel(tr), StopHint: rules.StopHint(tr), Stop: f.Stop,
		EnabledLabel: rules.EnabledLabel(tr), Enabled: f.Enabled,
		TestLabel: rules.TestFolderLabel(tr), TestFolders: []string{}, TestFolder: c.TestSelected(),
		TestButton: rules.TestButton(tr), CanTest: c.CanTest(), Testing: c.Testing(),
		TestText: c.TestText(), TestFailed: c.TestFailed()}
	for i, ch := range c.AccountChoices() {
		out.Accounts = append(out.Accounts, ch.Name)
		if ch.ID == f.AccountID {
			out.Account = i
		}
	}
	if f.Match == api.RuleMatchAny {
		out.Match = 1
	}
	fields := make([]string, len(rules.Fields))
	for k, field := range rules.Fields {
		fields[k] = rules.FieldText(field, tr)
	}
	for i, cond := range f.Conditions {
		ops := rules.OperatorsFor(cond.Field)
		cs := RuleConditionState{Fields: fields, Field: max(slices.Index(rules.Fields, cond.Field), 0),
			Ops: make([]string, len(ops)), Op: max(slices.Index(ops, cond.Op), 0), Choices: []string{},
			Value: cond.Value, Placeholder: rules.ValuePlaceholder(cond.Field, cond.Op, tr), Problem: c.ConditionProblem(i)}
		for k, op := range ops {
			cs.Ops[k] = rules.OperatorText(cond.Field, op, tr)
		}
		if values := choiceValues(cond.Field); values != nil {
			cs.Choice = true
			for _, v := range values {
				cs.Choices = append(cs.Choices, rules.ValueText(cond.Field, v, tr))
			}
			cs.ChoiceIndex = max(slices.Index(values, cond.Value), 0)
		}
		out.Conditions = append(out.Conditions, cs)
	}
	folders := c.MoveFolders()
	for i, a := range f.Actions {
		as := RuleActionState{Kind: string(a.Kind), Title: rules.ActionText(a.Kind, tr), Folders: []string{},
			Problem: c.ActionProblem(i)}
		switch a.Kind {
		case api.RuleActionMove:
			as.Folders = append(as.Folders, rules.FolderPlaceholder(tr))
			for k, fo := range folders {
				as.Folders = append(as.Folders, ruleFolderName(fo, tr))
				if fo.ID == a.FolderID {
					as.Folder = k + 1
				}
			}
		case api.RuleActionForward:
			as.To, as.ToPlaceholder = a.To, rules.ForwardPlaceholder(tr)
		case api.RuleActionAutoReply:
			as.Subject, as.SubjectPlaceholder = a.Subject, rules.ReplySubjectPlaceholder(tr)
			as.Text, as.TextPlaceholder = a.Text, rules.ReplyTextPlaceholder(tr)
		}
		if a.Kind.IsOutgoing() {
			as.Hint = rules.OutgoingHint(a.Kind, tr)
		}
		out.Actions = append(out.Actions, as)
	}
	// Add Action offers nothing once the rule has as many as it may.
	if len(f.Actions) < api.MaxRuleActions {
		for _, k := range c.AvailableActions() {
			out.Available = append(out.Available, RuleKindChoice{Kind: string(k), Title: rules.ActionText(k, tr)})
		}
	}
	for _, t := range c.TestChoices() {
		out.TestFolders = append(out.TestFolders, t.Title)
	}
	return out
}

func (r *RulesBridge) publishEditor() {
	r.schedule(&r.editorOut, eventRulesEditor, func() any { return r.EditorState() })
}

// --- questions -----------------------------------------------------------------

// ask asks q over owner's window (rules_editor.go askRulesQuestion): Cancel
// is the default and Escape's answer, the button that goes ahead
// destructive when q says so, else suggested; answer hears the reply.
func (r *RulesBridge) ask(owner string, q rules.Question, answer func(bool)) {
	if r.stopped {
		return
	}
	r.nextQuestion++
	id := r.nextQuestion
	cancel := r.tr().T("_Cancel")
	style := styleSuggested
	if q.Destructive {
		style = styleDestructive
	}
	ev := questionEvent{ID: id, Owner: owner, Heading: q.Heading, Body: q.Body, Confirm: q.Confirm, Cancel: cancel,
		Default: choiceCancel,
		Choices: []questionChoice{{ID: choiceCancel, Title: cancel, Style: styleDefault}, {ID: choiceConfirm, Title: q.Confirm, Style: style}}}
	r.questions[id] = rulesPending{owner: owner, answer: answer}
	r.emit(eventRulesQuestion, ev)
}

// answer is the answer to question id; one answered or withdrawn does
// nothing. Anything but confirm is no (a switch goes back).
func (r *RulesBridge) answer(id int, choice string) bool {
	p, ok := r.questions[id]
	if !ok {
		return false
	}
	delete(r.questions, id)
	if p.answer != nil {
		p.answer(choice == choiceConfirm)
	}
	return true
}

// withdraw takes back owner's questions not answered.
func (r *RulesBridge) withdraw(owner string) {
	ids := make([]int, 0, len(r.questions))
	for id, p := range r.questions {
		if p.owner == owner {
			ids = append(ids, id)
		}
	}
	slices.Sort(ids)
	for _, id := range ids {
		delete(r.questions, id)
		r.emit(eventRulesQuestionClosed, questionClosedEvent{ID: id})
	}
}

// --- publishing ------------------------------------------------------------------

// schedule publishes ch's state as kind in the next drain, once for every
// change before it, only when it differs (Bridge.schedule).
func (r *RulesBridge) schedule(ch *channel, kind string, state func() any) {
	if ch.queued || r.stopped {
		return
	}
	ch.queued = true
	r.loop.Post(func() {
		ch.queued = false
		if r.stopped {
			return
		}
		raw, err := json.Marshal(state())
		if err == nil && string(raw) != string(ch.last) {
			ch.last = raw
			r.host.Emit(kind, raw)
		}
	})
}

func (r *RulesBridge) emit(kind string, payload any) {
	if r.stopped {
		return
	}
	raw, err := json.Marshal(payload)
	if err == nil {
		r.host.Emit(kind, raw)
	}
}
