// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package compose

import (
	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/jira"
)

// The action card under the editor of the window layout
// (compose_extras.blp action_card; macOS ComposePane makeActionCard): the
// attachment tiles, the assistant's row (barWidgets, which the window
// wires, write.go) and the row
// [Formatting] [Attach] [Insert Image] … From <account> [Send].
// Send is the suggested action (the window's Ctrl+Enter); a comment has
// neither the attachments nor From, and never the assistant's row.

// cardWidgets are the card's own controls.
type cardWidgets struct {
	root         *gtk.Box
	formatToggle *gtk.ToggleButton
	attach       *gtk.Button
	image        *gtk.Button
	fromLabel    *gtk.Label
	fromSlot     *gtk.Box
	send         *gtk.Button
}

// barWidgets are the assistant's row of the card (compose_extras.blp
// assistant_row); the window wires them (write.go, rewrite.go).
type barWidgets struct {
	root *gtk.Box
	// The preview of what the assistant writes: the page "wait" until the
	// first text, "text" with it.
	previewStack *gtk.Stack
	waitLabel    *gtk.Label
	preview      *gtk.TextView
	// The buttons that come with the finished text.
	buttons *gtk.Box
	replace *gtk.Button
	retry   *gtk.Button
	discard *gtk.Button
	// The row: the Assistant button (its icon gives way to a spinner while
	// the assistant works), the instruction, the provider's brand and the
	// arrow that sends (Stop meanwhile).
	assistant        *gtk.Button
	assistantIcon    *gtk.Image
	assistantSpinner *adw.Spinner
	instruction      *gtk.Entry
	brand            *gtk.Label
	goButton         *gtk.Button
	// The line under the row: what went wrong, or the instruction missing.
	note *gtk.Label
}

// buildCard places the action card as the pane's last child and moves the
// attachment tiles and From into it.
func (p *Pane) buildCard(b *gtk.Builder) {
	c := &cardWidgets{
		root:         b.GetObject("action_card").Cast().(*gtk.Box),
		formatToggle: b.GetObject("format_toggle").Cast().(*gtk.ToggleButton),
		attach:       b.GetObject("attach_button").Cast().(*gtk.Button),
		image:        b.GetObject("card_image_button").Cast().(*gtk.Button),
		fromLabel:    b.GetObject("card_from_label").Cast().(*gtk.Label),
		fromSlot:     b.GetObject("from_slot").Cast().(*gtk.Box),
		send:         b.GetObject("send_button").Cast().(*gtk.Button),
	}
	p.card = c
	p.bar = &barWidgets{
		root:             b.GetObject("assistant_row").Cast().(*gtk.Box),
		previewStack:     b.GetObject("assistant_preview_stack").Cast().(*gtk.Stack),
		waitLabel:        b.GetObject("assistant_wait_label").Cast().(*gtk.Label),
		preview:          b.GetObject("assistant_preview").Cast().(*gtk.TextView),
		buttons:          b.GetObject("assistant_result_buttons").Cast().(*gtk.Box),
		replace:          b.GetObject("assistant_replace").Cast().(*gtk.Button),
		retry:            b.GetObject("assistant_retry").Cast().(*gtk.Button),
		discard:          b.GetObject("assistant_discard").Cast().(*gtk.Button),
		assistant:        b.GetObject("assistant_button").Cast().(*gtk.Button),
		assistantIcon:    b.GetObject("assistant_button_icon").Cast().(*gtk.Image),
		assistantSpinner: b.GetObject("assistant_button_spinner").Cast().(*adw.Spinner),
		instruction:      b.GetObject("assistant_instruction").Cast().(*gtk.Entry),
		brand:            b.GetObject("assistant_brand").Cast().(*gtk.Label),
		goButton:         b.GetObject("assistant_go").Cast().(*gtk.Button),
		note:             b.GetObject("assistant_note").Cast().(*gtk.Label),
	}

	// TRANSLATORS: Tooltip of the button of the compose window that shows or hides the formatting bar.
	c.formatToggle.SetTooltipText(i18n.T("Formatting"))
	c.attach.SetTooltipText(i18n.T("Attach Files"))
	c.image.SetTooltipText(i18n.T("Insert Image"))
	c.fromLabel.SetLabel(i18n.T("From"))
	c.send.SetTooltipText(i18n.T("Send (Ctrl+Enter)"))
	b.GetObject("send_content").Cast().(*adw.ButtonContent).SetLabel(i18n.T("_Send"))

	// The formatting pill shows while the toggle is on; the editor then
	// keeps room under its last line, so the pill covers no text. No
	// formatting to offer while only plain text is sent (richText).
	c.formatToggle.SetVisible(richText)
	c.formatToggle.ConnectToggled(func() {
		on := c.formatToggle.Active()
		p.toolbar.SetVisible(on)
		room := 0
		if on {
			room = formatPillRoom
		}
		p.editor.SetBottomPadding(room)
	})

	// The tiles are the card's first row, without the band they have in
	// the inline layout.
	p.root.Remove(p.attBox)
	p.attBox.RemoveCSSClass("attachments-band")
	p.attBox.SetMarginStart(8)
	p.attBox.SetMarginEnd(8)
	p.attBox.SetMarginTop(8)
	p.attBox.SetMarginBottom(0)
	c.root.Prepend(p.attBox)

	c.fromSlot.Append(p.from)

	if p.isComment() {
		// Nothing attaches and nothing is chosen in comment mode
		// (comment.go): the comment goes from the issue's account.
		c.attach.SetVisible(false)
		c.fromLabel.SetVisible(false)
		c.fromSlot.SetVisible(false)
		c.image.SetVisible(jira.CommentAllows(jira.FormatImage))
	} else if !richText {
		c.image.SetVisible(false)
	}
	p.root.Append(c.root)
}

// StatusWidget is the draft's status line, for the window to put into its
// header bar (the inline layout keeps it in its own footer).
func (p *Pane) StatusWidget() *gtk.Label { return p.status }
