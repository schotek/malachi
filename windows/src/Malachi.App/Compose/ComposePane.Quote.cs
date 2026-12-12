// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Compose/ComposePane.swift
// (makeQuoteSection, applyQuoteHeight, toggleQuote, renderQuoteDisclosure,
// renderQuoteIncluded, changeQuoteIncluded, quotedText, the quoted editor's
// load and crash, QuoteResizeHandle's drag) and ComposeEditorView.swift
// (readOnly, trimQuoteDisplay); GTK: ui/data/ui/compose_extras.blp
// (quote_section) and ui/internal/composebody/layout.go, with the texts of
// ui/internal/assistant/compose_write.go (WriteTexts). The window layout
// shows a new reply's or forward's original, as draft.create prepared it,
// in a read-only view under the editor (BodyLayout): a hairline set in like
// the header's rows, a row whose disclosure says who wrote the original
// (the attribution line without its colon, QuotedPanel.Heading; "Quoted
// Message" without one) and only hides the view, and at the row's end the
// checkbox that decides whether the draft and the message include the
// original (EditorHtml, EditorText); a change of it marks the draft dirty
// and dims an original left out. Unfolded, the original is as tall as its
// document up to two fifths of the pane, or as tall as the user dragged the
// hairline, and takes its height from the editor only (QuotedPanel.Height):
// the window never grows from it and the action card is never pushed out.
// A double tap on the hairline gives the choice back; a drag unfolds a
// folded original. The choice is this window's and is not remembered.
//
// The view is the compose editor's WebView2 with a body that is not
// editable (ComposeWebView readOnly), under the same CSP, request gate and
// cid: registry; nothing it reports is an edit, files dropped on it are not
// attached, and a dead page loads the original again. For showing only, the
// empty blocks the original opens with and the line that repeats the row's
// heading are taken off it (ComposeWebView.TrimQuoteDisplay): the draft and
// the message carry the original whole (BodyLayout.QuotedHtml), and its
// plain text is what the view reported before the trimming (QuotedText).
//
// Windows differences: the disclosure's state is the button's help text
// ("Expanded" / "Collapsed"), as the date groups of the message list say
// it; the view is named "Quoted Message" for Narrator and is not marked as
// an editor for the window's keys (KeyboardRouting), so Escape there is the
// window's close request; FlushEditor flushes it before the editor (see
// there). The view's read-only document reports the height of its body
// (EditorBridge), not the page's scrollHeight, which is never less than the
// view: the original can be as short as what it holds.

using System;
using Malachi.App.Resources;
using Malachi.Core.Assistants;
using Malachi.Core.Compose;
using Malachi.Core.Controllers;
using Malachi.Core.I18n;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;

namespace Malachi.App.Compose;

/// <summary>The prepared original under the editor of a compose pane.</summary>
public sealed partial class ComposePane
{
    // How far the pointer moves on the hairline before it is a drag.
    private const double DragSlop = 2;

    // The view of the original is shown (the disclosure); collapsed at
    // first.
    private bool quoteExpanded;

    // The plain text of the original as its view first reported it, before
    // its display was trimmed (null until then).
    private string? quotedPlain;

    // The height of the original's document (null until it reported one),
    // the height the user dragged the original to (null: the window's own
    // choice) and the height applied.
    private double? quoteContentHeight;
    private double? quoteUserHeight;
    private double quoteHeight = QuotedPanel.Minimum;

    // A drag of the hairline: where the pointer went down in the pane, and
    // the height the original had then.
    private bool quoteDragging;
    private bool quoteDragMoved;
    private double quoteDragOrigin;
    private double quoteDragStart;

    /// <summary>
    /// The plain text of the prepared original ("" without one): the whole
    /// original, whatever its view shows.
    /// </summary>
    public string QuotedText => quotedPlain ?? quoted?.Text ?? "";

    // Whether the draft and the message include the original (the
    // checkbox, checked at first).
    private bool IncludesQuote => IncludeQuote.IsChecked == true;

    // makeQuoteSection: the section of the window layout, shown with an
    // original only (BodyLayout has none inline).
    private void WireQuote()
    {
        if (quoted is not { } view)
        {
            QuoteSection.Visibility = Visibility.Collapsed;
            return;
        }
        var texts = Assistant.WriteTexts(ComposeWriteController.Mode(parameters.Kind));
        // Who wrote the original and when (mail data: plain text).
        var heading = QuotedPanel.Heading(parameters.Attribution, texts.Quoted);
        QuoteDisclosureLabel.Text = heading;
        AutomationProperties.SetName(QuoteDisclosure, heading);
        ToolTipService.SetToolTip(QuoteDisclosure, heading);
        IncludeQuote.Content = texts.Include;
        AutomationProperties.SetName(IncludeQuote, texts.Include);
        QuotedSlot.Child = view;
        AutomationProperties.SetName(view.Web, texts.Quoted);
        AutomationProperties.SetAutomationId(view.Web, "ComposeQuoted");
        view.CoreWebViewInitialized += (_, _) =>
        {
            AutomationProperties.SetName(view.Web, texts.Quoted);
            AutomationProperties.SetAutomationId(view.Web, "ComposeQuoted");
        };
        // Escape while the view has the keyboard and the window's keys did
        // not take it: the window's close request, as the editor's.
        view.Channel.KeyPressed += (_, key) =>
        {
            if (key == "escape" && !PopupOpen)
            {
                EscapePressed?.Invoke(this, EventArgs.Empty);
            }
        };
        // The document is there: its plain text is kept as it is, then the
        // display loses what the row's heading already says. The height
        // starts over, since the document just got shorter.
        view.Channel.Ready += (_, _) => view.Flush(() =>
        {
            if (Gone)
            {
                return;
            }
            quotedPlain ??= view.Text;
            view.TrimQuoteDisplay(parameters.Attribution);
            quoteContentHeight = null;
            ApplyQuoteHeight();
        });
        view.Channel.SizeReported += (_, css) =>
        {
            quoteContentHeight = css;
            ApplyQuoteHeight();
        };
        // The page died, or its document could not be loaded: the original
        // again (once per document, ComposeWebView).
        view.Crashed += (_, _) =>
        {
            if (!Gone)
            {
                view.Load(BodyLayout.QuotedHtml);
            }
        };
        RenderQuoteDisclosure();
        RenderQuoteIncluded();
        QuoteSection.Visibility = Visibility.Visible;
    }

    // applyQuoteHeight: the original is as tall as its document, up to a
    // share of the pane; or as tall as the user dragged it; and the editor
    // keeps its room either way. What the two share is the pane less every
    // other row and the section's own hairline and row.
    private void ApplyQuoteHeight()
    {
        if (quoted is null || IsInline || tornDown)
        {
            return;
        }
        var pane = PaneRoot.ActualHeight;
        var others = QuoteHead.ActualHeight;
        var rows = PaneRoot.RowDefinitions;
        for (var i = 0; i < rows.Count; i++)
        {
            // Not the editor's row (4) and not the section's own (5).
            if (i is not (4 or 5))
            {
                others += rows[i].ActualHeight;
            }
        }
        var h = QuotedPanel.Height(quoteContentHeight, quoteUserHeight, pane, pane - others);
        if (Math.Abs(quoteHeight - h) < 0.5)
        {
            return;
        }
        quoteHeight = h;
        QuotedSlot.Height = h;
    }

    // toggleQuote: the view hidden or shown; nothing else changes.
    private void OnQuoteDisclosureClick(object sender, RoutedEventArgs e)
    {
        quoteExpanded = !quoteExpanded;
        RenderQuoteDisclosure();
    }

    private void RenderQuoteDisclosure()
    {
        QuotedSlot.Visibility = quoteExpanded ? Visibility.Visible : Visibility.Collapsed;
        QuoteDisclosureIcon.Glyph = Icons.Glyph(quoteExpanded ? "pan-down-symbolic" : "pan-end-symbolic");
        AutomationProperties.SetHelpText(QuoteDisclosure, quoteExpanded ? L10n.T("Expanded") : L10n.T("Collapsed"));
        ApplyQuoteHeight();
    }

    // renderQuoteIncluded: an original the message leaves out is dimmed.
    private void RenderQuoteIncluded()
    {
        QuotedSlot.Opacity = IncludesQuote ? 1 : QuotedPanel.ExcludedOpacity;
        QuoteDisclosure.Opacity = IncludesQuote ? 1 : QuotedPanel.ExcludedHeadingOpacity;
    }

    // changeQuoteIncluded: the draft's body changed.
    private void OnIncludeQuoteClick(object sender, RoutedEventArgs e)
    {
        RenderQuoteIncluded();
        if (!Gone)
        {
            draft.MarkDirty();
        }
    }

    // The hairline as a handle (QuoteResizeHandle onBegin): the drag starts
    // from the height the original has, and unfolds a folded one.
    private void OnQuoteHandlePressed(object sender, PointerRoutedEventArgs e)
    {
        if (quoted is null || Gone || sender is not UIElement handle || !handle.CapturePointer(e.Pointer))
        {
            return;
        }
        if (!quoteExpanded)
        {
            quoteExpanded = true;
            RenderQuoteDisclosure();
        }
        quoteDragging = true;
        quoteDragMoved = false;
        quoteDragOrigin = e.GetCurrentPoint(PaneRoot).Position.Y;
        quoteDragStart = quoteHeight;
        e.Handled = true;
    }

    // onDrag: up makes the original taller, at the editor's cost.
    private void OnQuoteHandleMoved(object sender, PointerRoutedEventArgs e)
    {
        if (!quoteDragging)
        {
            return;
        }
        var up = quoteDragOrigin - e.GetCurrentPoint(PaneRoot).Position.Y;
        // A press that does not move is no choice of a height (the first
        // press of a double tap, a click).
        if (!quoteDragMoved && Math.Abs(up) < DragSlop)
        {
            return;
        }
        quoteDragMoved = true;
        quoteUserHeight = quoteDragStart + up;
        ApplyQuoteHeight();
        e.Handled = true;
    }

    private void OnQuoteHandleReleased(object sender, PointerRoutedEventArgs e)
    {
        if (!quoteDragging)
        {
            return;
        }
        quoteDragging = false;
        (sender as UIElement)?.ReleasePointerCapture(e.Pointer);
    }

    // onReset: a double tap gives the choice back to the window: the
    // original is as tall as its document again (the read-only page reports
    // its body's height, whatever the height of its view).
    private void OnQuoteHandleDoubleTapped(object sender, DoubleTappedRoutedEventArgs e)
    {
        if (quoted is null || Gone)
        {
            return;
        }
        quoteDragging = false;
        quoteUserHeight = null;
        ApplyQuoteHeight();
        e.Handled = true;
    }
}
