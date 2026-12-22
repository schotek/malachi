// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package accountwizard

import (
	"log/slog"
	"strings"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"
	"github.com/diamondburned/gotk4/pkg/pango"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/data"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/storagectl"
	"github.com/schotek/malachi/ui/internal/widget"
)

// storagePageNames are the stack page names of storage_wizard.blp, by
// page.
var storagePageNames = [...]string{
	storagectl.PageServer: "server",
	storagectl.PageSignIn: "signin",
	storagectl.PageFolder: "folder",
}

// StorageWizard is the assistant that adds a web storage account (kind
// storage, docs/api.md §4.24, docs/plans/web-storage.md §2.2), or edits
// one (NewStorageEdit): the server, the sign-in and the folder of
// storagectl.Controller in an Adw.Dialog. Every rule, text and call is
// the controller's; this only renders its State and feeds the fields
// back. What the server sends (folder names, the product, its errors) is
// plain text.
type StorageWizard struct {
	*adw.Dialog

	// OnDone runs on the main loop after account.add or account.update
	// succeeded, before the dialog closes. May be nil.
	OnDone func(id api.AccountID, cfg api.AccountConfig)

	ctl *storagectl.Controller
	log *slog.Logger

	toasts   *adw.ToastOverlay
	back     *gtk.Button
	title    *adw.WindowTitle
	banner   *adw.Banner
	stack    *gtk.Stack
	progress *gtk.Box
	progLbl  *gtk.Label
	cancel   *gtk.Button
	next     *gtk.Button
	pinned   *gtk.Label

	serverRow     *adw.EntryRow
	serverProblem *gtk.Label
	serverHint    *gtk.Label

	browserBox    *gtk.Box
	browserHint   *gtk.Label
	browserButton *gtk.Button
	signedIn      *gtk.Label
	manualBox     *gtk.Box
	appHint       *gtk.Label
	userRow       *adw.EntryRow
	passwordRow   *adw.PasswordEntryRow
	passwordNote  *gtk.Label
	switchWay     *gtk.Button
	nameRow       *adw.EntryRow

	up           *gtk.Button
	crumbs       *gtk.Box
	folders      *gtk.ListBox
	truncated    *gtk.Label
	newFolder    *gtk.Button
	newRevealer  *gtk.Revealer
	newFolderRow *adw.EntryRow
	create       *gtk.Button
	newProblem   *gtk.Label
	folderNote   *gtk.Label
	signInAgain  *gtk.Button
	shownPage    storagectl.Page
	shownPath    string
	shownListing string
	// folderPath is the folder the page showed before this render.
	folderPath string
	started    bool
	closed     bool
	// filling is set while the view writes a field itself, so that its
	// changed handler does not feed the write back to the controller.
	filling bool
}

// NewStorage is the assistant that adds a web storage account. Present
// it with Present(parent). c is the daemon (*client.Client).
func NewStorage(c storagectl.Caller, log *slog.Logger) *StorageWizard {
	return newStorage(c, log, nil)
}

// NewStorageEdit opens on the folder page of account a (Preferences →
// Integrations → Edit, or the account's sign-in banner): another folder,
// the name, Sign In Again; saved with account.update.
func NewStorageEdit(c storagectl.Caller, log *slog.Logger, a api.Account) *StorageWizard {
	return newStorage(c, log, &a)
}

func newStorage(c storagectl.Caller, log *slog.Logger, editing *api.Account) *StorageWizard {
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	log = log.With("component", "storagewizard")
	b := data.Builder("storage_wizard.ui")
	get := func(id string) any { return b.GetObject(id).Cast() }
	w := &StorageWizard{
		Dialog:   get("storage_wizard").(*adw.Dialog),
		log:      log,
		toasts:   get("storage_toasts").(*adw.ToastOverlay),
		back:     get("storage_back").(*gtk.Button),
		title:    get("storage_title").(*adw.WindowTitle),
		banner:   get("storage_banner").(*adw.Banner),
		stack:    get("storage_stack").(*gtk.Stack),
		progress: get("storage_progress").(*gtk.Box),
		progLbl:  get("storage_progress_label").(*gtk.Label),
		cancel:   get("storage_cancel").(*gtk.Button),
		next:     get("storage_next").(*gtk.Button),
		pinned:   get("storage_pinned").(*gtk.Label),

		serverRow:     get("storage_server_row").(*adw.EntryRow),
		serverProblem: get("storage_server_problem").(*gtk.Label),
		serverHint:    get("storage_server_hint").(*gtk.Label),

		browserBox:    get("storage_browser_box").(*gtk.Box),
		browserHint:   get("storage_browser_hint").(*gtk.Label),
		browserButton: get("storage_browser_button").(*gtk.Button),
		signedIn:      get("storage_signed_in").(*gtk.Label),
		manualBox:     get("storage_manual_box").(*gtk.Box),
		appHint:       get("storage_app_password_hint").(*gtk.Label),
		userRow:       get("storage_user_row").(*adw.EntryRow),
		passwordRow:   get("storage_password_row").(*adw.PasswordEntryRow),
		passwordNote:  get("storage_password_note").(*gtk.Label),
		switchWay:     get("storage_switch_way").(*gtk.Button),
		nameRow:       get("storage_name_row").(*adw.EntryRow),

		up:           get("storage_up").(*gtk.Button),
		crumbs:       get("storage_crumbs").(*gtk.Box),
		folders:      get("storage_folders").(*gtk.ListBox),
		truncated:    get("storage_truncated").(*gtk.Label),
		newFolder:    get("storage_new_folder").(*gtk.Button),
		newRevealer:  get("storage_new_folder_revealer").(*gtk.Revealer),
		newFolderRow: get("storage_new_folder_row").(*adw.EntryRow),
		create:       get("storage_create").(*gtk.Button),
		newProblem:   get("storage_new_folder_problem").(*gtk.Label),
		folderNote:   get("storage_folder_note").(*gtk.Label),
		signInAgain:  get("storage_sign_in_again").(*gtk.Button),
		shownPage:    -1,
	}
	w.ctl = storagectl.NewController(c, editing, storagectl.Env{
		Tr:        i18n.Tr,
		ErrorText: widget.RPCErrorText,
		Post:      func(f func()) { glib.IdleAdd(f) },
		Log:       log,
	})
	w.setTexts()
	w.wire()
	w.render()
	return w
}

// setTexts fills in the fixed texts (storagectl.Texts).
func (w *StorageWizard) setTexts() {
	t := w.ctl.State().Texts
	w.SetTitle(w.ctl.State().Title)
	w.serverRow.SetTitle(t.ServerLabel)
	w.serverRow.SetTooltipText(storagectl.ServerPlaceholder)
	w.serverHint.SetText(t.ServerHint)
	w.browserHint.SetText(t.SignInHint)
	w.browserButton.SetLabel(t.SignInWithBrowser)
	w.appHint.SetText(t.AppPasswordHint)
	w.userRow.SetTitle(t.UsernameLabel)
	w.nameRow.SetTitle(t.NameLabel)
	w.up.SetTooltipText(t.Up)
	w.newFolder.SetLabel(t.NewFolder)
	w.newFolderRow.SetTitle(t.NewFolderName)
	w.create.SetLabel(t.Create)
	w.signInAgain.SetLabel(t.SignInAgain)
	w.cancel.SetLabel(t.Cancel)
	w.pinned.SetText(t.CertificatePinned)
}

func (w *StorageWizard) wire() {
	c := w.ctl
	c.OnChange = w.render
	c.OnOpenURL = w.openURL
	c.OnConfirmTrust = func(req storagectl.TrustRequest, answer func(bool)) {
		ConfirmServerTrust(w.Dialog, req.Problem, req.Servers, req.Changed, req.Previous, answer)
	}
	c.OnDone = func(id api.AccountID, cfg api.AccountConfig) {
		if w.OnDone != nil {
			w.OnDone(id, cfg)
		}
		w.ForceClose()
	}

	fed := func(f func()) func() {
		return func() {
			if !w.filling {
				f()
			}
		}
	}
	w.serverRow.ConnectChanged(fed(func() { c.SetServer(w.serverRow.Text()) }))
	w.serverRow.ConnectEntryActivated(func() {
		c.SetServer(w.serverRow.Text())
		c.Next()
	})
	syncCredentials := fed(func() { c.SetCredentials(w.userRow.Text(), w.passwordRow.Text()) })
	w.userRow.ConnectChanged(syncCredentials)
	w.passwordRow.ConnectChanged(syncCredentials)
	w.userRow.ConnectEntryActivated(func() { w.passwordRow.GrabFocus() })
	w.passwordRow.ConnectEntryActivated(func() {
		syncCredentials()
		c.Next()
	})
	w.nameRow.ConnectChanged(fed(func() { c.SetName(w.nameRow.Text()) }))
	w.nameRow.ConnectEntryActivated(func() {
		if st := c.State(); st.CanContinue {
			c.Next()
		}
	})
	w.newFolderRow.ConnectChanged(fed(func() { c.SetNewFolderName(w.newFolderRow.Text()) }))
	w.newFolderRow.ConnectEntryActivated(c.CreateFolder)

	w.back.ConnectClicked(c.Back)
	w.next.ConnectClicked(func() {
		if c.State().Page == storagectl.PageServer {
			c.SetServer(w.serverRow.Text())
		}
		c.Next()
	})
	w.cancel.ConnectClicked(c.CancelSignIn)
	w.browserButton.ConnectClicked(c.SignInWithBrowser)
	w.switchWay.ConnectClicked(func() { c.SetManual(!c.State().Manual) })
	w.banner.ConnectButtonClicked(c.Trust)
	w.up.ConnectClicked(c.Up)
	w.folders.ConnectRowActivated(func(row *gtk.ListBoxRow) {
		switch name := row.Name(); {
		case name == "suggest":
			c.CreateSuggested()
		case strings.HasPrefix(name, "folder:"):
			c.Open(strings.TrimPrefix(name, "folder:"))
		}
	})
	w.newFolder.ConnectClicked(func() {
		open := !w.newRevealer.RevealChild()
		w.newRevealer.SetRevealChild(open)
		if open {
			w.newFolderRow.GrabFocus()
		} else {
			w.newFolderRow.SetText("")
		}
	})
	w.create.ConnectClicked(c.CreateFolder)
	w.signInAgain.ConnectClicked(c.SignInAgain)

	w.ConnectClosed(func() {
		w.closed = true
		c.Close()
	})
}

// Present shows the dialog over parent; the first time, the controller
// starts (editing: it lists the account's folder).
func (w *StorageWizard) Present(parent gtk.Widgetter) {
	w.Dialog.Present(parent)
	if w.started {
		return
	}
	w.started = true
	w.ctl.Start()
}

// openURL opens the address of the browser sign-in.
func (w *StorageWizard) openURL(url string) {
	widget.LaunchURI(nil, url, func(err error) {
		if err != nil && !w.closed {
			w.log.Warn("open the sign-in page", "err", err)
			w.toasts.AddToast(widget.PlainToast(widget.LaunchErrorText(err)))
		}
	})
}

// render shows the controller's state.
func (w *StorageWizard) render() {
	if w.closed {
		return
	}
	s := w.ctl.State()
	t := s.Texts
	w.filling = true
	defer func() { w.filling = false }()

	w.SetTitle(s.Title)
	w.title.SetTitle(s.PageTitle)
	subtitle := ""
	if s.Page != storagectl.PageServer {
		subtitle = joinNonEmpty(" · ", s.Host, s.Product)
	}
	w.title.SetSubtitle(subtitle)
	w.back.SetVisible(s.CanGoBack)

	pageChanged := s.Page != w.shownPage
	w.shownPage = s.Page
	w.stack.SetVisibleChildName(storagePageNames[s.Page])

	if s.Error != "" {
		w.banner.SetTitle(s.Error)
	}
	w.banner.SetRevealed(s.Error != "")
	w.banner.SetButtonLabel("")
	if s.OffersTrust {
		w.banner.SetButtonLabel(t.TrustCertificate)
	}
	w.pinned.SetVisible(s.Pinned)

	w.progress.SetVisible(s.Progress != "")
	if s.Progress != "" {
		w.progLbl.SetText(s.Progress)
	}
	w.cancel.SetVisible(s.Waiting)

	w.renderServer(s)
	w.renderSignIn(s)
	w.renderFolder(s)
	w.flag(s.ErrorField)

	switch s.Page {
	case storagectl.PageServer:
		w.next.SetLabel(t.Next)
		w.next.SetSensitive(s.CanDetect)
	case storagectl.PageSignIn:
		w.next.SetLabel(t.Continue)
		w.next.SetSensitive(s.CanContinue)
	case storagectl.PageFolder:
		w.next.SetLabel(s.UseLabel)
		w.next.SetSensitive(s.CanUseFolder)
	}
	if pageChanged {
		w.focusPage(s)
	}
}

func (w *StorageWizard) renderServer(s storagectl.State) {
	if w.serverRow.Text() != s.Server {
		w.serverRow.SetText(s.Server)
	}
	w.serverRow.SetSensitive(!s.Busy && !s.Editing)
	w.serverProblem.SetText(s.ServerProblem)
	w.serverProblem.SetVisible(s.ServerProblem != "")
	w.serverHint.SetVisible(s.ServerProblem == "")
}

func (w *StorageWizard) renderSignIn(s storagectl.State) {
	t := s.Texts
	w.browserBox.SetVisible(s.BrowserSignIn)
	w.browserButton.SetVisible(!s.Waiting)
	w.browserButton.SetSensitive(!s.Busy)
	w.signedIn.SetText(s.SignedInAs)
	w.signedIn.SetVisible(s.SignedInAs != "" && !s.Waiting)

	w.manualBox.SetVisible(s.Manual)
	w.appHint.SetVisible(s.LoginFlow)
	if w.userRow.Text() != s.Username {
		w.userRow.SetText(s.Username)
	}
	w.passwordRow.SetTitle(s.PasswordLabel)
	w.passwordNote.SetText(s.PasswordPlaceholder)
	w.passwordNote.SetVisible(s.PasswordPlaceholder != "")
	for _, r := range []gtk.Widgetter{w.userRow, w.passwordRow} {
		gtk.BaseWidget(r).SetSensitive(!s.Busy)
	}

	w.switchWay.SetVisible(s.LoginFlow && !s.Waiting)
	w.switchWay.SetSensitive(!s.Busy)
	if s.Manual {
		w.switchWay.SetLabel(t.UseBrowser)
	} else {
		w.switchWay.SetLabel(t.UseAppPassword)
	}

	if w.nameRow.Text() != s.Name {
		w.nameRow.SetText(s.Name)
	}
	w.nameRow.SetSensitive(!s.Busy || s.Waiting)
}

func (w *StorageWizard) renderFolder(s storagectl.State) {
	t := s.Texts
	w.up.SetSensitive(s.CanUp)

	// The path: each part opens its folder, the last is where we are.
	key := s.Path + "\x00" + boolKey(s.Busy)
	if key != w.shownPath {
		w.shownPath = key
		for child := w.crumbs.FirstChild(); child != nil; child = w.crumbs.FirstChild() {
			w.crumbs.Remove(child)
		}
		for i, cr := range s.Crumbs {
			if i > 0 {
				sep := gtk.NewLabel("/")
				sep.AddCSSClass("dim-label")
				w.crumbs.Append(sep)
			}
			b := gtk.NewButton()
			l := gtk.NewLabel(cr.Name)
			l.SetUseMarkup(false)
			l.SetEllipsize(pango.EllipsizeEnd)
			l.SetMaxWidthChars(24)
			b.SetChild(l)
			b.AddCSSClass("flat")
			path := cr.Path
			b.SetSensitive(!s.Busy && path != s.Path)
			b.ConnectClicked(func() { w.ctl.Open(path) })
			w.crumbs.Append(b)
		}
	}

	// The folders: rebuilt when the listing changed.
	var sb strings.Builder
	sb.WriteString(s.Path)
	sb.WriteString("\x00" + s.Suggest + "\x00" + s.Empty + "\x00" + boolKey(s.Listed))
	for _, f := range s.Folders {
		sb.WriteString("\x00" + f.Path + "\x01" + f.Name)
	}
	if listing := sb.String(); listing != w.shownListing {
		w.shownListing = listing
		w.folders.RemoveAll()
		if s.Suggest != "" {
			w.folders.Append(folderRow("suggest", s.Suggest, "folder-new-symbolic", false))
		}
		for _, f := range s.Folders {
			w.folders.Append(folderRow("folder:"+f.Path, f.Name, "folder-symbolic", true))
		}
		switch {
		case !s.Listed:
			w.folders.Append(placeholderRow(t.Loading))
		case s.Empty != "" && s.Suggest == "":
			w.folders.Append(placeholderRow(s.Empty))
		}
	}
	w.folders.SetSensitive(!s.Busy)
	w.truncated.SetText(s.Truncated)
	w.truncated.SetVisible(s.Truncated != "")

	// New Folder…: closes once the folder shown changed (a created
	// folder is opened).
	if s.Path != w.folderPath {
		w.newRevealer.SetRevealChild(false)
	}
	w.newFolder.SetSensitive(s.Listed && !s.Busy)
	if w.newFolderRow.Text() != s.NewFolderName {
		w.newFolderRow.SetText(s.NewFolderName)
	}
	w.newFolderRow.SetSensitive(!s.Busy)
	w.create.SetSensitive(s.CanCreateFolder)
	w.newProblem.SetText(s.NewFolderProblem)
	w.newProblem.SetVisible(s.NewFolderProblem != "")
	w.folderPath = s.Path

	w.folderNote.SetText(s.FolderNote)
	w.folderNote.SetVisible(s.FolderNote != "")
	w.signInAgain.SetVisible(s.CanSignInAgain)
}

// flag marks the field the controller flags and clears the others.
func (w *StorageWizard) flag(field storagectl.Field) {
	for _, fw := range []struct {
		field storagectl.Field
		row   gtk.Widgetter
	}{
		{storagectl.FieldServer, w.serverRow},
		{storagectl.FieldUsername, w.userRow},
		{storagectl.FieldPassword, w.passwordRow},
		{storagectl.FieldNewFolder, w.newFolderRow},
	} {
		base := gtk.BaseWidget(fw.row)
		if fw.field == field {
			base.AddCSSClass("error")
		} else {
			base.RemoveCSSClass("error")
		}
	}
	if field == storagectl.FieldNewFolder {
		w.newRevealer.SetRevealChild(true)
	}
}

// focusPage gives the keyboard to the first thing of a page as it shows.
func (w *StorageWizard) focusPage(s storagectl.State) {
	switch s.Page {
	case storagectl.PageServer:
		w.serverRow.GrabFocus()
	case storagectl.PageSignIn:
		switch {
		case s.Manual && s.Username == "":
			w.userRow.GrabFocus()
		case s.Manual:
			w.passwordRow.GrabFocus()
		default:
			w.browserButton.GrabFocus()
		}
	case storagectl.PageFolder:
		w.next.GrabFocus()
	}
}

// folderRow is a row of the folder list: a folder (its name, the server's
// text, opens it) or the row that creates the suggested folder.
func folderRow(name, title, icon string, opens bool) *adw.ActionRow {
	row := adw.NewActionRow()
	row.SetName(name)
	row.SetUseMarkup(false)
	row.SetTitle(title)
	row.SetActivatable(true)
	row.AddPrefix(gtk.NewImageFromIconName(icon))
	if opens {
		row.AddSuffix(gtk.NewImageFromIconName("go-next-symbolic"))
	}
	return row
}

// placeholderRow is the dim line of a list without folders.
func placeholderRow(text string) *gtk.ListBoxRow {
	l := gtk.NewLabel(text)
	l.SetUseMarkup(false)
	l.AddCSSClass("dim-label")
	l.SetMarginTop(12)
	l.SetMarginBottom(12)
	row := gtk.NewListBoxRow()
	row.SetChild(l)
	row.SetActivatable(false)
	row.SetSelectable(false)
	return row
}

func joinNonEmpty(sep string, parts ...string) string {
	var out []string
	for _, p := range parts {
		if p != "" {
			out = append(out, p)
		}
	}
	return strings.Join(out, sep)
}

func boolKey(b bool) string {
	if b {
		return "1"
	}
	return "0"
}
