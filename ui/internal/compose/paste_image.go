// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package compose

import (
	"context"
	"time"

	"github.com/diamondburned/gotk4/pkg/gdk/v4"
	"github.com/diamondburned/gotk4/pkg/gio/v2"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/editor"
	"github.com/schotek/malachi/ui/internal/jira"
)

// pasteImage is the editor's OnPasteImage: a picture on the clipboard (a
// screenshot) that the page did not paste, because WebKit would put it in
// under an address the daemon takes out of the draft. The clipboard's
// picture is read as a texture, written as PNG to a private file and
// imported as Insert Image does, so it is an inline cid: part of the
// message.
func (p *Pane) pasteImage() {
	if p.dc.draft.closed || p.m == nil || p.m.WritePrivateFile == nil {
		return
	}
	if p.isComment() && !jira.CommentAllows(jira.FormatImage) {
		return
	}
	display := gdk.DisplayGetDefault()
	if display == nil {
		return
	}
	clipboard := display.Clipboard()
	clipboard.ReadTextureAsync(context.Background(), func(res gio.AsyncResulter) {
		texture, err := clipboard.ReadTextureFinish(res)
		if err != nil || texture == nil || p.dc.draft.closed {
			if err != nil {
				p.m.log.Debug("pasted picture not read", "err", err)
			}
			return
		}
		bytes := gdk.BaseTexture(texture).SaveToPNGBytes()
		if bytes == nil {
			return
		}
		data := append([]byte(nil), bytes.Data()...)
		if len(data) == 0 {
			return
		}
		name := pastedPictureName(time.Now())
		path, err := p.m.WritePrivateFile(name, data)
		if err != nil {
			p.m.log.Warn("pasted picture not written", "err", err)
			return
		}
		p.importFile(path, name, true, func(att api.DraftAttachment) {
			// The editor is served the bytes read from the clipboard, not
			// the private file, which the directory's sweep removes.
			editor.RegisterCIDFetcher(att.ContentID, func(context.Context) ([]byte, string, error) {
				return data, att.ContentType, nil
			})
			p.editor.Exec("InsertImage", "cid:"+att.ContentID)
			p.editor.GrabFocus()
		})
	})
}

// pastedPictureName is the file name of a pasted picture: when it was
// pasted, in the manner of a screenshot's name.
func pastedPictureName(t time.Time) string {
	return "picture-" + t.Format("2006-01-02_15-04-05") + ".png"
}
