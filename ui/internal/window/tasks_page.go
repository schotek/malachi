// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"reflect"
	"strconv"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/cairo"
	"github.com/diamondburned/gotk4/pkg/gdk/v4"
	"github.com/diamondburned/gotk4/pkg/gio/v2"
	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"
	"github.com/diamondburned/gotk4/pkg/pango"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/data"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/style"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
)

// The Tasks view (docs/plans/tasks.md W1 as the owner approved it in the
// Omarchy client, §17; tasks_page.blp) over a tasksctl.TasksController:
// the window's bar with the mode switch, "Tasks" over "<scope> · N tasks",
// the search (task.search) and New Task; the left column only the tasks'
// (the smart groups with their counts, then the lists with their colour,
// capsule, open count and visibility); the main column the consent
// banners, the sections and their rows, the empty state and the quick-add
// row. A row: the check box, the importance mark, the title struck
// through when done, the chips, the list's dot and the due text, red when
// overdue; a click selects it, a double click or Return opens its detail,
// the right button, a long press, Shift+F10 or the Menu key its context
// menu (tasks.RowMenu). The keys are tasks.KeyFor's, never while typing.
// Every text of the server goes in with markup off.

// tasksPage is the Tasks view's page.
type tasksPage struct {
	w   *Window
	ctl *tasksctl.TasksController

	root         *adw.BreakpointBin
	modeSwitch   *adw.ToggleGroup
	sidebarBtn   *gtk.ToggleButton
	title        *adw.WindowTitle
	menuButton   *gtk.MenuButton
	newTask      *gtk.Button
	searchToggle *gtk.ToggleButton
	searchBar    *gtk.SearchBar
	searchEntry  *gtk.SearchEntry
	split        *adw.OverlaySplitView
	sidebarList  *gtk.ListBox
	content      *gtk.Box
	banners      *gtk.Box
	failed       *adw.Banner
	stack        *gtk.Stack
	sectionsBox  *gtk.Box
	empty        *adw.StatusPage
	quickEntry   *gtk.Entry
	quickSpinner *gtk.Spinner

	// The sidebar: its rows by scope key, rebuilt when the groups and
	// lists change (sidebarKey), else updated in place.
	sidebarKey     string
	sidebarRows    map[string]*tasksSidebarRow
	syncingSidebar bool

	// The rows shown: the sections they were made of (rebuilt only when
	// they change) and each task's row widget.
	shownSections []tasks.Section
	// shownBadges is the scope key and whether searching that the rows'
	// list badges were made for (tasks.ListBadge).
	shownBadges string
	rows        map[api.TaskID]*gtk.ListBoxRow
	consentKey  string

	// The search (Ctrl+F): its text, its answer, whether it came, its
	// generation and the search's own selection.
	search        string
	found         []api.Task
	hasFound      bool
	searchGen     int
	searchSel     api.TaskID
	settingSearch bool

	quickBusy bool
	// pendingSelect is revealTasks' task, selected once its row exists.
	pendingSelect api.TaskID

	menu      *gtk.PopoverMenu
	menuTask  api.TaskID
	actions   *gio.SimpleActionGroup
	menuItems map[tasks.MenuAction]*gio.SimpleAction
}

// tasksSidebarRow is a row of the sidebar.
type tasksSidebarRow struct {
	row    *gtk.ListBoxRow
	title  *gtk.Label
	count  *gtk.Label
	check  *gtk.CheckButton
	capsul *gtk.Label
}

// ensureTasksPage builds the Tasks view's page and its controller on the
// first show, and adds it to the mode stack.
func (w *Window) ensureTasksPage() *tasksPage {
	t := &w.cal.tasks
	if t.page != nil {
		return t.page
	}
	style.EnsureCalendarCSS()
	p := &tasksPage{w: w, sidebarRows: map[string]*tasksSidebarRow{}, rows: map[api.TaskID]*gtk.ListBoxRow{}}
	p.ctl = tasksctl.NewTasksController(w.tasksSource(), w.taskOptions(), tasks.DefaultScope())
	b := data.Builder("tasks_page.ui")
	p.bind(b)
	t.page = p
	p.wire()
	p.wireController()
	p.wireMenu()
	p.wireKeys()
	w.modeStack.AddNamed(p.root, tasks.ViewNick)
	p.ctl.Start()
	return p
}

// bind takes the page's widgets from its builder.
func (p *tasksPage) bind(b *gtk.Builder) {
	get := func(id string) any { return b.GetObject(id).Cast() }
	p.root = get("tasks_page_root").(*adw.BreakpointBin)
	p.modeSwitch = get("tasks_mode_switch").(*adw.ToggleGroup)
	p.sidebarBtn = get("tasks_sidebar_toggle").(*gtk.ToggleButton)
	p.title = get("tasks_title").(*adw.WindowTitle)
	p.menuButton = get("tasks_menu_button").(*gtk.MenuButton)
	p.newTask = get("tasks_new").(*gtk.Button)
	p.searchToggle = get("tasks_search_toggle").(*gtk.ToggleButton)
	p.searchBar = get("tasks_search_bar").(*gtk.SearchBar)
	p.searchEntry = get("tasks_search_entry").(*gtk.SearchEntry)
	p.split = get("tasks_split").(*adw.OverlaySplitView)
	p.sidebarList = get("tasks_sidebar_list").(*gtk.ListBox)
	p.content = get("tasks_content").(*gtk.Box)
	p.banners = get("tasks_banners").(*gtk.Box)
	p.failed = get("tasks_failed").(*adw.Banner)
	p.stack = get("tasks_stack").(*gtk.Stack)
	p.sectionsBox = get("tasks_sections").(*gtk.Box)
	p.empty = get("tasks_empty").(*adw.StatusPage)
	p.quickEntry = get("tasks_quick_entry").(*gtk.Entry)
	p.quickSpinner = get("tasks_quick_spinner").(*gtk.Spinner)
}

// wire connects the bar, the search, the sidebar and the quick-add row.
func (p *tasksPage) wire() {
	w, tr := p.w, i18n.Tr
	wireModeSwitch(w, p.modeSwitch)
	w.settingModeSwitch = true
	p.modeSwitch.SetActiveName(modeSwitchName(w.mode, w.cal.tasks.shown))
	w.settingModeSwitch = false
	if t := p.modeSwitch.ToggleByName(board.ModeBoard.Nick()); t != nil {
		t.SetEnabled(w.modeSwitchBoardOn)
	}
	p.newTask.SetTooltipText(tasks.NewTask(tr))
	p.newTask.ConnectClicked(p.ctl.NewTask)
	p.menuButton.SetTooltipText(mainMenuTooltip())
	if m := w.mainMenu; m != nil {
		p.menuButton.SetMenuModel(m)
	}
	p.sidebarBtn.SetTooltipText(tasks.ListsHeading(tr))

	p.searchEntry.ConnectSearchChanged(func() {
		if !p.settingSearch {
			p.setSearch(p.searchEntry.Text())
		}
	})
	p.searchEntry.ConnectStopSearch(func() {
		p.endSearch()
		p.focusList()
	})
	p.searchBar.NotifyProperty("search-mode-enabled", func() {
		if !p.searchBar.SearchMode() && !p.settingSearch {
			p.endSearch()
		}
	})

	p.sidebarList.ConnectRowActivated(func(row *gtk.ListBoxRow) {
		if p.syncingSidebar {
			return
		}
		if name := row.Name(); name != "" {
			p.endSearch()
			p.ctl.SetScope(tasks.ParseScope(name))
			if p.split.Collapsed() {
				p.split.SetShowSidebar(false)
			}
		}
	})

	p.quickEntry.SetPlaceholderText(tasks.QuickAddPlaceholder(tr))
	p.searchEntry.SetPlaceholderText(tasks.SearchTasks(tr))
	p.quickEntry.ConnectActivate(p.quickAdd)
}

// wireController connects the controller's hooks to the window.
func (p *tasksPage) wireController() {
	w, c := p.w, p.ctl
	c.OnChange = p.apply
	c.OnQuestion = w.askTaskQuestion
	c.OnError = w.tasksMessage
	c.OnOpenDetail = w.openTaskDetail
	c.OnOpenEditor = w.openTaskEditor
	c.OnShowMessage = w.showTaskMessage
	c.OnSignIn = w.tasksSignIn
}

// focusList gives the keyboard to the selected row, else to the list.
func (p *tasksPage) focusList() {
	if r := p.rows[p.selected()]; r != nil {
		r.GrabFocus()
		return
	}
	p.stack.GrabFocus()
}

// selected is the selection of what the view lists (the search's own
// while it shows).
func (p *tasksPage) selected() api.TaskID {
	if p.search != "" {
		return p.searchSel
	}
	return p.ctl.Selected()
}

// selectRow selects id (a click, a menu).
func (p *tasksPage) selectRow(id api.TaskID) {
	if p.search != "" {
		p.searchSel = id
		p.markSelection()
		return
	}
	p.ctl.Select(id)
}

// shownTasks are the sections the view lists: the search's results or
// the controller's.
func (p *tasksPage) shownTasks() []tasks.Section {
	if p.search == "" {
		return p.ctl.Sections()
	}
	o := tasks.SectionOptions{Now: p.w.taskOptions().Clock(), Env: p.w.calendarEnv(), WeekStart: p.w.dateWeekStart,
		HideDoneDays: tasks.HideDoneNever, Lists: p.w.tasksSource().Snapshot().Lists}
	return tasks.Sections(p.found, tasks.ListScope("search"), o)
}

// task is a task the view lists.
func (p *tasksPage) task(id api.TaskID) (tasks.Row, bool) {
	return tasks.FindRow(p.shownTasks(), id)
}

// apply is the controller's OnChange: the bar, the sidebar, the banners,
// the rows, the empty state and the quick-add row follow.
func (p *tasksPage) apply() {
	tr := i18n.Tr
	c := p.ctl
	sections := p.shownTasks()
	open := tasks.OpenRows(c.Sections())
	if p.search != "" {
		open = tasks.OpenTasks(p.found)
	}
	p.title.SetTitle(tasks.ViewTitle(tr))
	p.title.SetSubtitle(tasks.HeaderSubtitle(c.Title(), open, tr))
	p.applySidebar(c.Sidebar())
	p.applyConsents(c.Consents())
	failed := c.Failed()
	if failed != "" {
		p.failed.SetTitle(failed)
	}
	p.failed.SetRevealed(failed != "" && p.search == "")

	empty := false
	switch {
	case p.search != "":
		if p.hasFound && len(sections) == 0 {
			empty = true
			p.empty.SetTitle(tasks.NoSearchResults(tr))
			p.empty.SetDescription("")
		}
	default:
		if _, title, body, ok := c.Empty(); ok {
			empty = true
			p.empty.SetTitle(title)
			p.empty.SetDescription(body)
		}
	}
	if empty {
		p.stack.SetVisibleChildName("empty")
	} else {
		p.stack.SetVisibleChildName("list")
	}
	p.applyRows(sections)
	p.selectPending()

	f := c.NewForm()
	p.quickEntry.SetSensitive(f.ListID != "" && p.search == "" && !p.quickBusy)
	p.quickSpinner.SetVisible(p.quickBusy)
	p.quickSpinner.SetSpinning(p.quickBusy)
}

// selectPending selects revealTasks' task once the view lists it.
func (p *tasksPage) selectPending() {
	id := p.pendingSelect
	if id == "" {
		return
	}
	if _, ok := tasks.FindRow(p.ctl.Sections(), id); ok {
		p.pendingSelect = ""
		p.ctl.Select(id)
		glib.IdleAdd(func() {
			if r := p.rows[id]; r != nil {
				r.GrabFocus()
			}
		})
	}
}

// --- The sidebar -------------------------------------------------------------

// tasksSidebarShape is the sidebar's structure (its rows' scopes): the rows
// are made again only when it changes.
func tasksSidebarShape(s tasks.Sidebar) string {
	key := s.Heading + "\x00" + s.ListsHeading
	for _, g := range s.Groups {
		key += "\x00g" + g.Scope.Key()
	}
	for _, l := range s.Lists {
		key += "\x00l" + l.Scope.Key() + "\x01" + l.Color
	}
	return key
}

// applySidebar shows the groups and the lists.
func (p *tasksPage) applySidebar(s tasks.Sidebar) {
	p.syncingSidebar = true
	defer func() { p.syncingSidebar = false }()
	if key := tasksSidebarShape(s); key != p.sidebarKey {
		p.sidebarKey = key
		p.rebuildSidebar(s)
	}
	var selected *gtk.ListBoxRow
	for _, g := range s.Groups {
		r := p.sidebarRows[g.Scope.Key()]
		if r == nil {
			continue
		}
		r.title.SetLabel(g.Title)
		r.count.SetLabel(tasksGroupCount(g))
		setClass(&r.count.Widget, "tasks-overdue", g.Overdue > 0)
		if g.Selected {
			selected = r.row
		}
	}
	for _, l := range s.Lists {
		r := p.sidebarRows[l.Scope.Key()]
		if r == nil {
			continue
		}
		r.title.SetLabel(l.Title)
		r.capsul.SetLabel(l.Capsule)
		r.capsul.SetVisible(l.Capsule != "")
		r.count.SetLabel(tasksListCount(l))
		r.check.SetActive(l.Visible)
		r.row.SetTooltipText(tasks.ListWithCapsule(l.List, i18n.Tr))
		if l.Selected {
			selected = r.row
		}
	}
	if p.search != "" {
		selected = nil
	}
	if selected != nil {
		p.sidebarList.SelectRow(selected)
	} else {
		p.sidebarList.UnselectAll()
	}
}

// tasksGroupCount is a group's count ("" none).
func tasksGroupCount(g tasks.GroupRow) string {
	if !g.CountShown {
		return ""
	}
	return strconv.Itoa(g.Count)
}

// tasksListCount is a list's open count ("" none).
func tasksListCount(l tasks.ListRow) string {
	if l.OpenCount <= 0 {
		return ""
	}
	return strconv.Itoa(l.OpenCount)
}

// rebuildSidebar makes the sidebar's rows.
func (p *tasksPage) rebuildSidebar(s tasks.Sidebar) {
	for {
		r := p.sidebarList.RowAtIndex(0)
		if r == nil {
			break
		}
		p.sidebarList.Remove(r)
	}
	p.sidebarRows = map[string]*tasksSidebarRow{}
	if s.Heading != "" {
		p.sidebarList.Append(tasksSidebarHeading(s.Heading))
	}
	for _, g := range s.Groups {
		r := tasksSidebarEntry(g.Scope.Key(), nil, "")
		p.sidebarRows[g.Scope.Key()] = r
		p.sidebarList.Append(r.row)
	}
	if len(s.Lists) > 0 {
		p.sidebarList.Append(tasksSidebarHeading(s.ListsHeading))
	}
	for _, l := range s.Lists {
		id := l.ID
		check := gtk.NewCheckButton()
		check.SetVAlign(gtk.AlignCenter)
		check.ConnectToggled(func() {
			if !p.syncingSidebar {
				p.ctl.SetVisible(id, check.Active())
			}
		})
		r := tasksSidebarEntry(l.Scope.Key(), check, l.Color)
		p.sidebarRows[l.Scope.Key()] = r
		p.sidebarList.Append(r.row)
	}
}

// tasksSidebarHeading is a heading row.
func tasksSidebarHeading(text string) *gtk.ListBoxRow {
	row := gtk.NewListBoxRow()
	row.SetSelectable(false)
	row.SetActivatable(false)
	row.AddCSSClass("tasks-sidebar-heading")
	l := gtk.NewLabel(text)
	l.SetUseMarkup(false)
	l.SetXAlign(0)
	l.AddCSSClass("heading")
	l.AddCSSClass("dim-label")
	row.SetChild(l)
	return row
}

// tasksSidebarEntry is a group's or a list's row: [check] [dot] title
// [capsule] count. check nil: a group.
func tasksSidebarEntry(scope string, check *gtk.CheckButton, color string) *tasksSidebarRow {
	r := &tasksSidebarRow{row: gtk.NewListBoxRow(), check: check}
	r.row.SetName(scope)
	box := gtk.NewBox(gtk.OrientationHorizontal, 8)
	if check != nil {
		box.Append(check)
		box.Append(taskDot(color, 10))
	}
	r.title = gtk.NewLabel("")
	r.title.SetUseMarkup(false)
	r.title.SetXAlign(0)
	r.title.SetHExpand(true)
	r.title.SetEllipsize(pango.EllipsizeEnd)
	box.Append(r.title)
	r.capsul = gtk.NewLabel("")
	r.capsul.SetUseMarkup(false)
	r.capsul.AddCSSClass("tasks-chip")
	r.capsul.SetVisible(false)
	box.Append(r.capsul)
	r.count = gtk.NewLabel("")
	r.count.SetUseMarkup(false)
	r.count.AddCSSClass("tasks-count")
	r.count.AddCSSClass("dim-label")
	box.Append(r.count)
	r.row.SetChild(box)
	return r
}

// --- The consent banners -----------------------------------------------------

// applyConsents shows a banner for each account whose tasks need a
// permission, Allow Tasks… on it (only advice for an account of GNOME
// Online Accounts).
func (p *tasksPage) applyConsents(cs []tasksctl.Consent) {
	key := ""
	for _, c := range cs {
		key += string(c.AccountID) + "\x00" + c.Text + "\x00" + c.Button + "\x00" + c.Advice + "\x01"
	}
	if key == p.consentKey {
		return
	}
	p.consentKey = key
	for c := p.banners.FirstChild(); c != nil; c = p.banners.FirstChild() {
		p.banners.Remove(c)
	}
	for _, c := range cs {
		b := adw.NewBanner(c.Text)
		b.SetUseMarkup(false)
		if c.Advice != "" {
			b.SetTitle(calendar.Dot(c.Text, c.Advice, i18n.Tr))
		}
		if c.SignIn && c.Button != "" {
			id := c.AccountID
			b.SetButtonLabel(c.Button)
			b.ConnectButtonClicked(func() { p.ctl.SignIn(id) })
		}
		b.SetRevealed(true)
		p.banners.Append(b)
	}
}

// --- The rows ----------------------------------------------------------------

// applyRows makes the rows when the sections changed, then marks the
// selection.
func (p *tasksPage) applyRows(sections []tasks.Section) {
	scope, searching := p.badgeScope()
	badges := scope.Key()
	if searching {
		badges += "\x00search"
	}
	if p.shownSections != nil && badges == p.shownBadges && reflect.DeepEqual(sections, p.shownSections) {
		p.markSelection()
		return
	}
	hadFocus := false
	if f := p.w.Focus(); f != nil {
		hadFocus = gtk.BaseWidget(f).IsAncestor(p.sectionsBox)
	}
	p.shownSections = sections
	p.shownBadges = badges
	if p.shownSections == nil {
		p.shownSections = []tasks.Section{}
	}
	for c := p.sectionsBox.FirstChild(); c != nil; c = p.sectionsBox.FirstChild() {
		p.sectionsBox.Remove(c)
	}
	p.rows = map[api.TaskID]*gtk.ListBoxRow{}
	for _, s := range sections {
		if s.Title != "" {
			h := gtk.NewLabel(s.Title)
			h.SetUseMarkup(false)
			h.SetXAlign(0)
			h.AddCSSClass("tasks-section-title")
			p.sectionsBox.Append(h)
		}
		list := gtk.NewListBox()
		list.SetSelectionMode(gtk.SelectionNone)
		list.SetActivateOnSingleClick(false)
		list.AddCSSClass("tasks-list")
		for _, r := range s.Rows {
			row := p.taskRow(r, tasks.ListBadge(r, scope, searching))
			p.rows[r.ID] = row
			list.Append(row)
		}
		list.ConnectRowActivated(func(row *gtk.ListBoxRow) {
			id := api.TaskID(row.Name())
			p.selectRow(id)
			p.openDetail(id)
		})
		p.sectionsBox.Append(list)
	}
	p.markSelection()
	if hadFocus {
		p.focusList()
	}
}

// badgeScope is the scope the rows' list badges follow and whether the
// view lists the search's results.
func (p *tasksPage) badgeScope() (tasks.Scope, bool) {
	if p.search != "" {
		return tasks.ListScope("search"), true
	}
	return p.ctl.Scope(), false
}

// taskListBadgeChars is the widest a list's badge gets, so that a long
// list name cannot push the due text out of the row.
const taskListBadgeChars = 20

// taskListBadge is the pill naming a task's list (server data, never
// markup, elided at the end), nil without a badge.
func taskListBadge(badge string) *gtk.Label {
	if badge == "" {
		return nil
	}
	l := gtk.NewLabel(badge)
	l.SetUseMarkup(false)
	l.SetEllipsize(pango.EllipsizeEnd)
	l.SetMaxWidthChars(taskListBadgeChars)
	l.SetVAlign(gtk.AlignCenter)
	l.SetTooltipText(badge)
	l.AddCSSClass("tasks-chip")
	l.AddCSSClass("tasks-list-badge")
	return l
}

// markSelection marks the selected row.
func (p *tasksPage) markSelection() {
	sel := p.selected()
	for id, r := range p.rows {
		setClass(&r.Widget, "tasks-selected", id == sel)
	}
}

// taskRow is a task's row: the check box, the importance mark, the title,
// the chips, the subtasks, the list's badge where the view mixes lists,
// the list's dot and the due text.
func (p *tasksPage) taskRow(r tasks.Row, badge string) *gtk.ListBoxRow {
	row := gtk.NewListBoxRow()
	row.SetName(string(r.ID))
	row.AddCSSClass("tasks-row")
	box := gtk.NewBox(gtk.OrientationHorizontal, 10)

	check := gtk.NewCheckButton()
	check.SetActive(r.Checked)
	check.SetInconsistent(r.Cancelled)
	check.SetSensitive(r.CanToggle)
	check.SetFocusable(false)
	check.SetVAlign(gtk.AlignCenter)
	if r.ToggleNote != "" {
		check.SetTooltipText(r.ToggleNote)
	}
	task := r.Task
	check.ConnectToggled(func() {
		if check.Active() != r.Checked {
			// The row is made again from the source's answer; until
			// then the box shows the task as it is.
			check.SetActive(r.Checked)
			p.toggle(task)
		}
	})
	box.Append(check)

	if r.Important {
		mark := gtk.NewLabel("!")
		mark.AddCSSClass("tasks-high")
		mark.SetTooltipText(tasks.ImportanceTitle(api.TaskImportanceHigh, i18n.Tr))
		box.Append(mark)
	}
	title := gtk.NewLabel(r.Title)
	title.SetUseMarkup(false)
	title.SetXAlign(0)
	title.SetHExpand(true)
	title.SetEllipsize(pango.EllipsizeEnd)
	if r.Checked || r.Cancelled {
		title.AddCSSClass("tasks-title-done")
	}
	box.Append(title)
	for _, ch := range r.Chips {
		l := gtk.NewLabel(ch.Text)
		l.SetUseMarkup(false)
		l.SetVAlign(gtk.AlignCenter)
		l.AddCSSClass("tasks-chip")
		box.Append(l)
	}
	if r.Subtasks != "" {
		l := gtk.NewLabel(r.Subtasks)
		l.SetUseMarkup(false)
		l.AddCSSClass("dim-label")
		l.AddCSSClass("caption")
		box.Append(l)
	}
	if l := taskListBadge(badge); l != nil {
		box.Append(l)
	}
	if r.Color != "" {
		dot := taskDot(r.Color, 8)
		dot.SetTooltipText(r.ListName)
		box.Append(dot)
	}
	if r.Due != "" {
		due := gtk.NewLabel(r.Due)
		due.SetUseMarkup(false)
		due.AddCSSClass("tasks-due")
		if r.Overdue {
			due.AddCSSClass("tasks-overdue")
		} else {
			due.AddCSSClass("dim-label")
		}
		box.Append(due)
	}
	row.SetChild(box)

	id := r.ID
	click := gtk.NewGestureClick()
	click.SetButton(0)
	click.ConnectPressed(func(n int, x, y float64) {
		switch click.CurrentButton() {
		case gdk.BUTTON_PRIMARY:
			if n == 1 {
				p.selectRow(id)
			}
		case gdk.BUTTON_SECONDARY:
			p.selectRow(id)
			p.popupMenu(id, row, x, y)
		}
	})
	row.AddController(click)
	long := gtk.NewGestureLongPress()
	long.SetTouchOnly(true)
	long.ConnectPressed(func(x, y float64) {
		p.selectRow(id)
		p.popupMenu(id, row, x, y)
	})
	row.AddController(long)
	return row
}

// toggle is a row's check box (or Space, the menu's Done): the
// controller's rows through it, the search's through the source.
func (p *tasksPage) toggle(t api.Task) {
	if p.search == "" {
		p.ctl.Toggle(t.ID)
		return
	}
	p.w.toggleTaskOf(t)
}

// openDetail opens a row's detail (a double click, Return).
func (p *tasksPage) openDetail(id api.TaskID) {
	if id != "" {
		p.w.openTaskDetailAt(id, p.rows[id])
	}
}

// rowWidget is id's row (nil when the view does not list it).
func (p *tasksPage) rowWidget(id api.TaskID) *gtk.ListBoxRow { return p.rows[id] }

// taskDot is a list's colour as a round dot of size px: the colour when it
// is "#rrggbb" (style.CalendarColor), else the palette's first.
func taskDot(color string, size int) *gtk.DrawingArea {
	c := style.CalendarColor(color, 0)
	rgb := [3]float64{}
	for i := range rgb {
		v, _ := strconv.ParseUint(c[1+2*i:3+2*i], 16, 8)
		rgb[i] = float64(v) / 255
	}
	a := gtk.NewDrawingArea()
	a.SetContentWidth(size)
	a.SetContentHeight(size)
	a.SetVAlign(gtk.AlignCenter)
	a.SetDrawFunc(func(_ *gtk.DrawingArea, cr *cairo.Context, w, h int) {
		r := float64(min(w, h)) / 2
		cr.SetSourceRGBA(rgb[0], rgb[1], rgb[2], 1)
		cr.Arc(float64(w)/2, float64(h)/2, r, 0, 6.283185307179586)
		cr.Fill()
	})
	return a
}

// setClass adds or removes a CSS class.
func setClass(w *gtk.Widget, class string, on bool) {
	if on {
		w.AddCSSClass(class)
	} else {
		w.RemoveCSSClass(class)
	}
}

// --- The context menu --------------------------------------------------------

// tasksMenuActions are the menu's actions in the "tasks" group.
var tasksMenuActions = map[tasks.MenuAction]string{
	tasks.MenuToggle: "done", tasks.MenuEdit: "edit", tasks.MenuShowInMail: "show-in-mail", tasks.MenuDelete: "delete",
}

// wireMenu makes the row menu's actions and its popover.
func (p *tasksPage) wireMenu() {
	p.actions = gio.NewSimpleActionGroup()
	p.menuItems = map[tasks.MenuAction]*gio.SimpleAction{}
	for a, name := range tasksMenuActions {
		a := a
		var act *gio.SimpleAction
		if a == tasks.MenuToggle {
			act = gio.NewSimpleActionStateful(name, nil, glib.NewVariantBoolean(false))
		} else {
			act = gio.NewSimpleAction(name, nil)
		}
		act.ConnectActivate(func(*glib.Variant) { p.menuAction(a) })
		p.actions.AddAction(act)
		p.menuItems[a] = act
	}
	p.root.InsertActionGroup("tasks", p.actions)
	p.menu = gtk.NewPopoverMenuFromModel(nil)
	p.menu.SetHasArrow(false)
	p.menu.SetHAlign(gtk.AlignStart)
	p.menu.SetParent(p.content)
}

// popupMenu opens id's menu at (x, y) of on (nil: under the row).
func (p *tasksPage) popupMenu(id api.TaskID, on gtk.Widgetter, x, y float64) {
	r, ok := p.task(id)
	if !ok {
		return
	}
	p.menuTask = id
	model := gio.NewMenu()
	section := gio.NewMenu()
	for _, it := range tasks.RowMenu(r, i18n.Tr) {
		if it.Section && section.NItems() > 0 {
			model.AppendSection("", section)
			section = gio.NewMenu()
		}
		section.Append(it.Label, "tasks."+tasksMenuActions[it.Action])
		act := p.menuItems[it.Action]
		act.SetEnabled(it.Enabled)
		if it.Action == tasks.MenuToggle {
			act.SetState(glib.NewVariantBoolean(it.Checked))
		}
	}
	model.AppendSection("", section)
	p.menu.SetMenuModel(model)
	rect := gdk.NewRectangle(0, 0, 1, 1)
	if on != nil {
		if b, ok := gtk.BaseWidget(on).ComputeBounds(p.content); ok {
			if x < 0 {
				x, y = 24, float64(b.Height())
			}
			rect = gdk.NewRectangle(int(float64(b.X())+x), int(float64(b.Y())+y), 1, 1)
		}
	}
	p.menu.SetPointingTo(&rect)
	p.menu.Popup()
}

// menuAction runs a menu item on the menu's task.
func (p *tasksPage) menuAction(a tasks.MenuAction) {
	id := p.menuTask
	r, ok := p.task(id)
	if !ok {
		return
	}
	switch a {
	case tasks.MenuToggle:
		p.toggle(r.Task)
	case tasks.MenuEdit:
		p.edit(r, tasks.FieldTitle)
	case tasks.MenuShowInMail:
		if r.Task.Link != nil {
			p.w.showTaskMessage(r.Task.Link.AccountID, r.Task.Link.MessageID)
		}
	case tasks.MenuDelete:
		p.remove(r)
	}
}

// edit opens a row in the editor at field: the controller's rows through
// it, the search's directly.
func (p *tasksPage) edit(r tasks.Row, field tasks.FieldLabel) {
	if p.search == "" {
		p.ctl.Edit(r.ID, field)
		return
	}
	if tasks.CanEdit(r.Task) {
		p.w.openTaskEditor(tasksctl.EditorRequest{TaskID: r.ID, Focus: field})
	}
}

// remove asks and deletes a row's task.
func (p *tasksPage) remove(r tasks.Row) {
	if p.search == "" {
		p.ctl.Delete(r.ID)
		return
	}
	p.w.deleteTaskAsked(r.Task)
}

// --- The search --------------------------------------------------------------

// setSearch is the search field's text.
func (p *tasksPage) setSearch(text string) {
	text = board.CleanLine(text, 256)
	if text == p.search {
		return
	}
	if text == "" {
		p.endSearch()
		return
	}
	p.search = text
	p.runSearch()
}

// runSearch asks task.search for the text.
func (p *tasksPage) runSearch() {
	p.searchGen++
	gen := p.searchGen
	p.hasFound = false
	p.w.closeTaskDetail()
	p.apply()
	p.w.tasksSource().Search(api.TaskSearchParams{Query: p.search, IncludeDone: true, Limit: tasksSearchLimit},
		func(r *api.TaskSearchResult, e *api.Error) {
			if gen != p.searchGen {
				return
			}
			p.found, p.hasFound = nil, true
			if e != nil {
				p.w.Toast(p.w.taskOptions().ErrorMessage(e))
			} else if r != nil {
				p.found = r.Tasks
			}
			p.apply()
		})
}

// endSearch ends the search and empties its field.
func (p *tasksPage) endSearch() {
	active := p.search != "" || p.hasFound
	p.searchGen++
	p.search, p.found, p.hasFound, p.searchSel = "", nil, false, ""
	p.settingSearch = true
	if p.searchEntry.Text() != "" {
		p.searchEntry.SetText("")
	}
	p.searchBar.SetSearchMode(false)
	p.settingSearch = false
	if active {
		p.apply()
	}
}

// startSearch is Ctrl+F.
func (p *tasksPage) startSearch() {
	p.searchBar.SetSearchMode(true)
	p.searchEntry.GrabFocus()
	p.searchEntry.SelectRegion(0, -1)
}

// --- The quick-add row -------------------------------------------------------

// quickAdd makes a task of the field's text in the scope's list.
func (p *tasksPage) quickAdd() {
	if p.quickBusy || p.search != "" {
		return
	}
	title := board.CleanLine(p.quickEntry.Text(), api.MaxTaskTitleBytes)
	if title == "" {
		return
	}
	p.quickBusy = true
	p.apply()
	p.ctl.QuickAdd(title, func(e *api.Error) {
		p.quickBusy = false
		if e == nil {
			p.quickEntry.SetText("")
		}
		p.apply()
		p.quickEntry.GrabFocus()
	})
	if p.quickBusy && p.ctl.NewForm().ListID == "" {
		// QuickAdd made nothing (no list to make it in).
		p.quickBusy = false
		p.apply()
	}
}

// --- The keys ----------------------------------------------------------------

// wireKeys connects the view's keys (tasks.KeyFor through the controller,
// the search's rows here): a capture-phase controller on the page, so a
// row's own Space and Return never run first; never while the keyboard is
// in a text field or a popover, Ctrl+F the search, Shift+F10 and the Menu
// key the selected row's menu.
func (p *tasksPage) wireKeys() {
	keys := gtk.NewEventControllerKey()
	keys.SetPropagationPhase(gtk.PhaseCapture)
	keys.ConnectKeyPressed(func(val, _ uint, state gdk.ModifierType) bool {
		w := p.w
		if !w.cal.tasks.shown || w.mode != board.ModeCalendar || !p.ownsKeys() {
			return false
		}
		mods := state & gtk.AcceleratorGetDefaultModMask()
		switch {
		case mods == gdk.ControlMask && gdk.KeyvalToLower(val) == gdk.KEY_f:
			p.startSearch()
			return true
		case val == gdk.KEY_Menu && mods == 0, val == gdk.KEY_F10 && mods == gdk.ShiftMask:
			if focusTakesTyping(w.Focus()) {
				return false
			}
			if id := p.selected(); id != "" {
				p.popupMenu(id, p.rows[id], -1, -1)
				return true
			}
			return false
		}
		press, ok := calendarPress(val, state)
		if !ok {
			return false
		}
		return p.handleKey(press, focusTakesTyping(w.Focus()))
	})
	p.root.AddController(keys)
}

// handleKey is a key of the view: the controller's while it lists, the
// same keys on the search's results.
func (p *tasksPage) handleKey(press calendar.Press, inText bool) bool {
	if p.search == "" {
		if !p.ctl.HandleKey(press, inText) {
			return false
		}
		p.focusList()
		return true
	}
	sel := p.searchSel
	a, ok := tasks.KeyFor(press, tasks.KeyContext{InTasks: true, InCalendar: true, InText: inText, Selected: sel != ""}, i18n.Tr)
	if !ok {
		return false
	}
	r, found := p.task(sel)
	switch a {
	case tasks.KeySelectPrevious, tasks.KeySelectNext:
		d := 1
		if a == tasks.KeySelectPrevious {
			d = -1
		}
		p.searchSel = tasks.MoveSelection(tasks.RowOrder(p.shownTasks()), sel, d)
		p.markSelection()
		p.focusList()
		return true
	case tasks.KeyNew:
		p.ctl.NewTask()
		return true
	case tasks.KeyTasksView, tasks.KeyEscape:
		return false
	}
	if !found {
		return false
	}
	switch a {
	case tasks.KeyToggle:
		p.toggle(r.Task)
	case tasks.KeyDetail:
		p.openDetail(sel)
	case tasks.KeyEdit:
		p.edit(r, tasks.FieldTitle)
	case tasks.KeyDue:
		p.edit(r, tasks.FieldDue)
	case tasks.KeyDelete:
		p.remove(r)
	case tasks.KeyShowInMail:
		if r.Task.Link != nil && r.Task.Link.MessageID != "" {
			p.w.showTaskMessage(r.Task.Link.AccountID, r.Task.Link.MessageID)
		}
	}
	return true
}

// ownsKeys reports a key pressed now as the page's: not in a popover, not
// on a button of the bar (its Return and Space are its own).
func (p *tasksPage) ownsKeys() bool {
	f := p.w.Focus()
	if f == nil {
		return true
	}
	fw := gtk.BaseWidget(f)
	if fw.Ancestor(gtk.GTypePopover) != nil || !fw.IsAncestor(p.root) {
		return false
	}
	if _, ok := fw.Cast().(*gtk.Button); ok {
		return false
	}
	return true
}
