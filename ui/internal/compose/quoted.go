// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package compose

import (
	"math"
	"strings"
	"time"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/data"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/composebody"
	"github.com/schotek/malachi/ui/internal/editor"
	"github.com/schotek/malachi/ui/internal/i18n"
)

// The window layout's own parts (compose_extras.blp; macOS ComposePane
// buildContent): the header fields as plain ruled rows, the formatting bar
// as a pill over the end of the editor, a new reply's or forward's
// prepared original, read-only and apart from the editor
// (ui/internal/composebody; macOS makeQuoteSection), and the action card
// under it all (card.go), whose assistant's row the window wires
// (write.go). The board's inline layout has none of them: its reply is a
// saved draft, which opens whole in the editor, with the look
// compose_pane.blp gives it.

// quotedPart is the panel with the prepared original under the editor: a
// hairline (the separator of split, a handle), a row that says who wrote
// the original with the checkbox that decides whether the message
// includes it, and, unfolded, the original itself.
//
// The original takes its height from the editor only (they are the two
// children of split): as tall as its document up to quoteShare of the
// pane, or as tall as the user dragged the hairline to, while the editor
// keeps its least (editorLeast, the split never shrinks its start child
// under its minimum). The window never grows from it: the view has no
// minimum height of its own, and the split's end child does not resize
// with the window.
type quotedPart struct {
	pane    *Pane
	split   *gtk.Paned
	section *gtk.Box
	toggle  *gtk.Button
	content *adw.ButtonContent
	include *gtk.CheckButton
	slot    *gtk.Box
	view    *editor.Editor

	expanded bool
	// plain is the original's plain text as it was loaded, read before the
	// view was trimmed for the eye (havePlain): what the message's text
	// part carries.
	plain     string
	havePlain bool
	// contentHeight is the height of the view's document, 0 until known;
	// userHeight the height the user dragged the original to (0: ours);
	// target the height last given to it.
	contentHeight float64
	userHeight    int
	target        int
	// placed says apply ran over an allocated split once: only then a
	// change of the split's position can be the user's. applying marks our
	// own change of it, pending an apply on its way.
	placed, applying, pending bool
	// pressTime and pressY are the last press of the first button and its
	// height in the split (a double click on the hairline).
	pressTime time.Time
	pressY    float64
}

// The least height of the unfolded original and of the editor over it, and
// the share of the pane's height the original takes on its own.
const (
	quoteMinimum = 48
	editorLeast  = 100
	quoteShare   = 0.4
	// formatPillRoom is the room the editor's document keeps under its
	// last line while the formatting pill floats over it.
	formatPillRoom = 56
)

// bodyLayout lays the window's body out: only the window layout shows an
// original apart and starts with the user's own text (OwnHTML); a draft
// opened from Drafts keeps its body whole (KindEdit's mode is ComposeNew).
func bodyLayout(p Params, layout Layout) composebody.Layout {
	mode, own := p.Kind.Mode(), p.OwnHTML
	if layout != LayoutWindow {
		mode, own = api.ComposeNew, ""
	}
	return composebody.New(mode, p.Comment != nil, p.BodyHTML).WithOwn(own)
}

// writeMode is the kind as the assistant's bar names it.
func (k Kind) writeMode() assistant.WriteMode {
	switch k {
	case KindReply:
		return assistant.WriteReply
	case KindReplyAll:
		return assistant.WriteReplyAll
	case KindForward:
		return assistant.WriteForward
	case KindEdit:
		return assistant.WriteEdit
	}
	return assistant.WriteNew
}

// buildWindowParts gives the pane the window layout's look and builds
// compose_extras.ui: the page is one sheet of the view's background, the
// header fields plain rows with hairlines, the formatting bar a pill over
// the end of the editor, the quoted original (only with one) in a split
// with the editor, and the action card under everything. The window
// layout only, after the comment mode was applied.
func (p *Pane) buildWindowParts() {
	b := data.Builder("compose_extras.ui")

	p.root.AddCSSClass("view")
	p.root.AddCSSClass("compose-page")
	p.headerRows.RemoveCSSClass("card")
	p.headerRows.AddCSSClass("compose-headers-plain")
	p.headerRows.SetMarginTop(0)
	p.headerRows.SetMarginBottom(0)
	p.headerRows.Append(gtk.NewSeparator(gtk.OrientationHorizontal))

	// The formatting pill: hidden until the card's toggle is on. Its width
	// stays part of the pane's (as the bar's was), so that a narrow window
	// never cuts it.
	p.root.Remove(p.toolbar)
	p.toolbar.AddCSSClass("compose-format-pill")
	p.toolbar.SetHAlign(gtk.AlignCenter)
	p.toolbar.SetVAlign(gtk.AlignEnd)
	p.toolbar.SetMarginBottom(8)
	p.toolbar.SetVisible(false)
	// The card has the image button.
	p.imageButton.SetVisible(false)
	p.editorOverlay.AddOverlay(p.toolbar)
	p.editorOverlay.SetMeasureOverlay(p.toolbar, true)
	// The editor keeps a usable height however much goes under it.
	p.editorSlot.SetSizeRequest(-1, editorLeast)

	if p.body.HasQuote() {
		p.buildQuoted(b)
	}
	p.buildCard(b)
}

// buildQuoted puts the editor and the prepared original into the split of
// compose_extras.ui, in the editor's place.
func (p *Pane) buildQuoted(b *gtk.Builder) {
	texts := assistant.WriteTexts(i18n.Catalog{}, p.params.Kind.writeMode())
	q := &quotedPart{
		pane:    p,
		split:   b.GetObject("quote_split").Cast().(*gtk.Paned),
		section: b.GetObject("quote_section").Cast().(*gtk.Box),
		toggle:  b.GetObject("quote_disclosure").Cast().(*gtk.Button),
		content: b.GetObject("quote_disclosure_content").Cast().(*adw.ButtonContent),
		include: b.GetObject("include_quote").Cast().(*gtk.CheckButton),
		slot:    b.GetObject("quoted_slot").Cast().(*gtk.Box),
		view:    editor.New(p.log),
	}
	// Who wrote the original and when (the attribution line, mail data:
	// plain text), or "Quoted Message" where there is no such line.
	q.content.SetUseUnderline(false)
	q.content.SetLabel(quoteHeading(p.params.Attribution, texts.Quoted))
	q.include.SetLabel(texts.Include)
	q.view.ReadOnly = true
	q.view.SetVExpand(true)
	q.slot.Append(q.view)
	// What the message carries is read first; the view is then trimmed for
	// the eye only (the heading says who wrote the original).
	q.view.OnReady = func() {
		q.view.Flush(func() {
			if p.tornDown {
				return
			}
			if !q.havePlain {
				q.plain, q.havePlain = q.view.Text(), true
			}
			q.view.TrimQuoteDisplay(p.params.Attribution)
		})
	}
	q.view.OnHeight = func(css float64) {
		q.contentHeight = css
		q.schedule()
	}
	q.view.OnCrashed = func() {
		if !p.tornDown {
			q.view.Load(p.body.QuotedHTML)
		}
	}
	q.toggle.ConnectClicked(func() { q.setExpanded(!q.expanded) })
	q.include.ConnectToggled(func() {
		q.renderIncluded()
		if !p.dc.draft.closed {
			p.dc.markDirty()
		}
	})

	// The split stands where the editor stood, the editor in it.
	p.root.InsertChildAfter(q.split, p.editorOverlay)
	p.root.Remove(p.editorOverlay)
	q.split.SetStartChild(p.editorOverlay)

	// The hairline is a handle: a drag is the split's own; here it is
	// noticed (a collapsed original unfolds, the height is the user's), and
	// a double click gives the choice back to the window.
	q.split.NotifyProperty("position", q.positionChanged)
	q.split.NotifyProperty("max-position", q.schedule)
	q.split.NotifyProperty("min-position", q.schedule)
	// The split's own drag gesture claims every press on the hairline, and
	// a claimed press reaches no other gesture of the split, while a
	// gesture of an ancestor is cancelled by it and so never counts to
	// two. This one, on the pane, hears each press on its way down (the
	// capture phase runs the parent first) and counts by the clock.
	click := gtk.NewGestureClick()
	click.SetButton(1)
	click.SetPropagationPhase(gtk.PhaseCapture)
	click.ConnectPressed(func(_ int, x, y float64) {
		_, sy, ok := p.root.TranslateCoordinates(q.split, x, y)
		if !ok {
			return
		}
		at := time.Now()
		second := q.onHandle(sy) && doublePress(q.pressTime, q.pressY, at, sy)
		q.pressTime, q.pressY = at, sy
		if second {
			q.pressTime = time.Time{}
			q.userHeight = 0
			q.schedule()
		}
	})
	p.root.AddController(click)

	// Collapsed at first: the user's own text has the window.
	q.setExpanded(false)
	q.view.Load(p.body.QuotedHTML)
	p.quoted = q
}

// quoteHeading is the heading of the quoted panel, one line: the
// attribution line without its closing colon, or fallback where there is
// none. A forward's attribution is a block of header lines under a ruled
// title ("---------- Forwarded message ----------"); the heading is that
// title without its rule, and the block stays in the original below.
func quoteHeading(attribution, fallback string) string {
	who := strings.TrimSpace(attribution)
	if i := strings.IndexAny(who, "\r\n"); i >= 0 {
		who = who[:i]
	}
	who = strings.TrimSpace(strings.Trim(strings.TrimSpace(who), "-"))
	who = strings.TrimSpace(strings.TrimSuffix(who, ":"))
	if who == "" {
		return fallback
	}
	return who
}

// setExpanded shows or hides the original's view; the draft is unchanged.
func (q *quotedPart) setExpanded(on bool) {
	q.expanded = on
	q.slot.SetVisible(on)
	if on {
		q.content.SetIconName("pan-down-symbolic")
		q.toggle.SetTooltipText(i18n.T("Expanded"))
	} else {
		q.content.SetIconName("pan-end-symbolic")
		q.toggle.SetTooltipText(i18n.T("Collapsed"))
	}
	q.schedule()
}

// renderIncluded dims an original the message leaves out.
func (q *quotedPart) renderIncluded() {
	if q.include.Active() {
		q.slot.SetOpacity(1)
		q.toggle.SetOpacity(1)
		return
	}
	q.slot.SetOpacity(0.4)
	q.toggle.SetOpacity(0.55)
}

// positions are the split's limits: its position is the editor's height,
// most the split's height less what its end child needs (the heading
// row), least what the editor needs.
func (q *quotedPart) positions() (least, most int) {
	least, _ = q.split.ObjectProperty("min-position").(int)
	most, _ = q.split.ObjectProperty("max-position").(int)
	return least, most
}

// doublePress says whether a press at the time at and the height y
// follows the one at last and lastY closely enough to be the second press
// of a double click.
func doublePress(last time.Time, lastY float64, at time.Time, y float64) bool {
	if last.IsZero() || at.Before(last) {
		return false
	}
	return at.Sub(last) <= doublePressTime && math.Abs(y-lastY) <= 6
}

// doublePressTime is the longest time between the two presses of a double
// click (GTK's default gtk-double-click-time).
const doublePressTime = 400 * time.Millisecond

// onHandle says whether y (in the split) is on the hairline between the
// editor and the original, or within a few pixels of it.
func (q *quotedPart) onHandle(y float64) bool {
	return math.Abs(y-float64(q.split.Position())) <= 10
}

// schedule applies the original's height on the main loop's next turn:
// never from inside the split's own allocation, which reports its limits.
func (q *quotedPart) schedule() {
	if q.pending {
		return
	}
	q.pending = true
	glib.IdleAdd(func() {
		q.pending = false
		q.apply()
	})
}

// quoteHeight is the height an unfolded original gets: the user's choice
// (user, 0 for none) or its document's (content) up to share of the pane's
// height (pane), never under quoteMinimum where there is room and never
// more than room, which is what the editor can spare over its least.
func quoteHeight(user int, content float64, pane, room int) int {
	want := user
	if want <= 0 {
		limit := int(quoteShare * float64(pane))
		if limit < quoteMinimum {
			limit = quoteMinimum
		}
		want = int(math.Ceil(content))
		if want > limit {
			want = limit
		}
	}
	if want < quoteMinimum {
		want = quoteMinimum
	}
	if want > room {
		want = room
	}
	if want < 0 {
		want = 0
	}
	return want
}

// apply gives the original its height by moving the split: none while
// folded (the heading row alone stays under the editor).
func (q *quotedPart) apply() {
	if q.pane.tornDown {
		return
	}
	least, most := q.positions()
	if most <= 0 {
		return // not allocated yet
	}
	target := 0
	if q.expanded {
		target = quoteHeight(q.userHeight, q.contentHeight, q.pane.root.Height(), most-least)
	}
	q.target = target
	q.placed = true
	if pos := most - target; q.split.Position() != pos {
		q.applying = true
		q.split.SetPosition(pos)
		q.applying = false
	}
}

// positionChanged is the split's position: a change that is not ours and
// not the window's (the end child keeps its height when the window
// resizes) is the user dragging the hairline. A folded original unfolds;
// the height is the user's from then on.
func (q *quotedPart) positionChanged() {
	if q.applying || !q.placed || q.pane.tornDown {
		return
	}
	least, most := q.positions()
	if most <= 0 {
		return
	}
	pos := q.split.Position()
	height := most - pos
	if !q.expanded {
		if height > 8 {
			q.userHeight = height
			q.target = height
			q.setExpanded(true)
		}
		return
	}
	// The editor at its least is the split's limit (a window made
	// smaller), not a choice.
	if pos <= least {
		return
	}
	if d := height - q.target; d > 2 || d < -2 {
		q.userHeight = height
		q.target = height
	}
}

// includesQuote says whether the draft and the message include the
// original.
func (p *Pane) includesQuote() bool {
	return p.quoted != nil && p.quoted.include.Active()
}

// quotedText is the plain text of the original ("" without one): as it
// was loaded, not as the view shows it trimmed.
func (p *Pane) quotedText() string {
	if p.quoted == nil {
		return ""
	}
	if p.quoted.havePlain {
		return p.quoted.plain
	}
	return p.quoted.view.Text()
}

// flushQuoted flushes the original's view after the editor, then calls
// done.
func (p *Pane) flushQuoted(done func()) {
	if p.quoted == nil {
		done()
		return
	}
	p.quoted.view.Flush(done)
}

// closeQuoted ends the original's web process with the pane.
func (p *Pane) closeQuoted() {
	if p.quoted != nil {
		p.quoted.view.Close()
	}
}
