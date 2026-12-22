// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package data embeds compiled UI definitions.
//
// Source of truth are the Blueprint files in data/ui/*.blp. They are
// compiled to GtkBuilder XML (*.ui) by blueprint-compiler at build time
// (`make blueprint` or `go generate ./...`); the generated *.ui files are
// git-ignored and embedded here.
package data

import (
	"embed"
	"fmt"

	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/ui/internal/i18n"
)

//go:generate blueprint-compiler batch-compile ui ui ui/window.blp ui/message_window.blp ui/embedded_window.blp ui/message_row.blp ui/preferences.blp ui/editor.blp ui/html_view.blp ui/compose.blp ui/compose_pane.blp ui/compose_extras.blp ui/account_wizard.blp ui/jira_wizard.blp ui/jira_account.blp ui/html_card.blp ui/conversation_view.blp ui/quick_reply_bar.blp ui/assistant_panel.blp ui/board_page.blp ui/board_row.blp ui/board_suggest_reply.blp ui/mail_date_header.blp ui/calendar_page.blp ui/event_detail.blp ui/event_editor.blp ui/tasks_page.blp ui/task_editor.blp ui/invitation_card.blp ui/caldav_sheet.blp ui/crm_dialog.blp ui/eway_wizard.blp ui/storage_wizard.blp ui/sync_sheet.blp ui/ai_account.blp ui/claude_integration.blp ui/chatgpt_integration.blp ui/contacts_window.blp ui/rules_editor.blp ui/signature_details.blp ui/toolbar_items.blp

//go:embed ui/*.ui
var ui embed.FS

// UI returns the GtkBuilder XML for the named definition (e.g. "window.ui").
func UI(name string) (string, error) {
	b, err := ui.ReadFile("ui/" + name)
	if err != nil {
		return "", fmt.Errorf("ui definition %q not embedded (run `make blueprint`): %w", name, err)
	}
	return string(b), nil
}

// MustUI is UI for definitions that ship with the binary.
func MustUI(name string) string {
	s, err := UI(name)
	if err != nil {
		panic(err)
	}
	return s
}

// Builder parses the named definition with the application's translation
// domain, so _("…") strings in Blueprint come out translated. Every window
// and widget must be built through it, never with NewBuilderFromString.
func Builder(name string) *gtk.Builder {
	b := gtk.NewBuilder()
	b.SetTranslationDomain(i18n.Domain)
	if err := b.AddFromString(MustUI(name)); err != nil {
		panic(fmt.Errorf("ui definition %q: %w", name, err))
	}
	return b
}
