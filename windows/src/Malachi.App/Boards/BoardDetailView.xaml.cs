// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Board/BoardDetailViewController.swift
// (render, rebuildKey, rebuild, headerLine, whyBox, titleBlock,
// deadlineLine with Add to Calendar… and In Calendar, summaryBox, tasksBlock
// with each to-do's Add to Tasks… or In Tasks (GTK board_tasks.go todoRow,
// dueActionsRow, taskMarkWidget), the bar's actions, the focus kept
// across a rebuild); GTK: window/board_detail.go (renderDetail,
// renderDetailHeader, renderDetailTop, renderDetailDue,
// renderDetailSummary, renderDetailCommitments) and boardDetailMenu
// (window/board_actions.go).
//
// Upper is filled anew from the detail whenever it differs from what is
// shown, except in what only the reply slot and the conversation show
// (RebuildKey): an autosave of the suggested reply or a new message in the
// conversation fill nothing. Upper's controls stay the same objects (WinUI
// fills them where AppKit replaces its views), so the keyboard stays where
// it was unless what had it hid; then the state pill takes it, as macOS's
// restore. ReplySlot and ConversationSlot hold parts (IBoardDetailPart)
// that follow the case in place; this view hands them every detail. It is
// what the conversation's cards (BoardConversationBlock) ask of their
// detail (IBoardConversationHost): its window, its scrolling column, Show
// in Mail, Try Again and a toast.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.App.Localization;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers;
using Malachi.Core.I18n;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;

namespace Malachi.App.Boards;

/// <summary>The detail of the board's selected case.</summary>
public sealed partial class BoardDetailView : UserControl, IBoardConversationHost
{
    private BoardActions? actions;
    private IBoardDetailPart? conversationPart;
    private IBoardDetailPart? replyPart;

    // The detail as last applied (the bar's buttons act on its case), and
    // Upper as filled: the detail without what only the slots show, whether
    // the "why" box was open, the case's commitments.
    private Board.Detail? shown;
    private Board.Detail? built;
    private bool builtWhy;
    private IReadOnlyList<Board.CommitmentRow> builtCommitments = [];
    private bool inPanel;
    private bool grouped;
    private bool canDeleteShown = true;
    private HashSet<string>? groupItems;

    // What the to-dos and the deadline's task marks were last drawn from.
    private string taskMarksKey = "";

    /// <summary>An empty detail; <see cref="Attach"/> connects it.</summary>
    public BoardDetailView()
    {
        InitializeComponent();
        MnemonicLabel.Apply(CloseButton, Board.Text.Close);
        MnemonicLabel.Apply(RemindButton, Board.Text.Remind);
        MnemonicLabel.Apply(ArchiveButton, Board.Text.Archive);
        MnemonicLabel.Apply(TrashButton, Board.Text.Delete);
        WhyLink.Content = Board.Text.WhyLink;
        UnstarLink.Content = Board.Text.Unstar;
        AddToCalendarText.Text = Board.Text.AddToCalendar;
        InCalendarText.Text = Board.Text.InCalendar;
        ShowEventLink.Content = Cal.ShowInCalendar;
        SummaryHeading.Text = Board.Text.SummaryHeading;
        TasksHeading.Text = Board.Text.TasksHeading;
        CommitmentsHeading.Text = Board.Text.FromAssistant;
        var more = L10n.T("More Actions");
        AutomationProperties.SetName(MoreButton, more);
        ToolTipService.SetToolTip(MoreButton, more);
        AutomationProperties.SetName(GroupMore, more);
        ToolTipService.SetToolTip(GroupMore, more);
        var close = Core.Presentation.Mnemonic.Parse(Board.Text.Close);
        AutomationProperties.SetName(GroupClose, close.Label);
        ToolTipService.SetToolTip(GroupClose, close.Label);
        GroupClose.AccessKey = close.AccessKey ?? "";
        SetGroupContent(GroupRemind, "document-open-recent-symbolic", Board.Text.Remind, iconOnly: false);
        SetGroupContent(GroupArchive, "folder-download-symbolic", Board.Text.Archive, iconOnly: true);
        SetGroupContent(GroupTrash, "user-trash-symbolic", Board.Text.Delete, iconOnly: true);
        AutomationProperties.SetName(StateButton, Board.Text.StateLabel);
        ToolTipService.SetToolTip(StateButton, Board.Text.StateLabel);
        Visibility = Visibility.Collapsed;
        Scroll.SizeChanged += (_, _) => ViewportChanged?.Invoke(this, EventArgs.Empty);
        // The row is clipped when too narrow, as before (no menu would hold
        // what gave way); BoardPage applies its layout (Q-W6).
        ActionStrip.Bar = Malachi.Core.Toolbars.Toolbar.Bar.BoardList;
        ActionStrip.FitsItems = false;
        // T12: as the Grid it was, whose hidden Close kept its 8 DIP.
        ActionStrip.GridSpacing = true;
    }

    /// <summary>The detail's row (a right click on an empty spot offers Customize Toolbar…).</summary>
    internal FrameworkElement ToolbarBar => CaseBar;

    /// <summary>Shows <paramref name="run"/>, the Case Detail section of Toolbar.PresentFor (BoardPage.Toolbar.cs).</summary>
    internal void ApplyToolbar(IReadOnlyList<Malachi.Core.Toolbars.Toolbar.Shown> run) => ActionStrip.Apply(run);

    /// <summary>The panel's Close button: the page clears the selection.</summary>
    public event EventHandler? CloseRequested;

    /// <summary>The height of the scrolling column's viewport changed (the inline reply editor's cap follows).</summary>
    public event EventHandler? ViewportChanged;

    /// <summary>The window the detail is in (its questions and its links' toasts); set by the window.</summary>
    public Window? HostWindow { get; set; }

    /// <summary>The detail's scrolling column (the conversation's cards scroll it, the reply editor's cap is its viewport).</summary>
    public ScrollViewer Scroller => Scroll;

    /// <summary>
    /// Where the detail is: the sliding panel (true: Close shows) or the
    /// List's pane beside the list.
    /// </summary>
    public bool InPanel
    {
        get => inPanel;
        set
        {
            inPanel = value;
            CloseButton.Visibility = value ? Visibility.Visible : Visibility.Collapsed;
            UpdateBar(shown);
        }
    }

    /// <summary>
    /// Whether the bar is the panel's of Columns and Today (CaseBar: the
    /// case's actions as one group, macOS BoardCaseActionGroup) rather than
    /// the List's customizable row; set by the page with the style.
    /// </summary>
    public bool Grouped
    {
        get => grouped;
        set
        {
            if (grouped == value)
            {
                return;
            }
            grouped = value;
            UpdateBar(shown);
        }
    }

    /// <summary>
    /// The catalog ids of the case's actions the grouped bar shows (the
    /// List's Case Detail section as the user arranged it: boardDone,
    /// boardRemind, boardArchive, boardTrash, boardReply); null shows them all
    /// (Columns and Today, the Windows default).
    /// </summary>
    internal void SetGroupItems(IEnumerable<string>? ids)
    {
        groupItems = ids is null ? null : new HashSet<string>(ids, StringComparer.Ordinal);
        UpdateBar(shown);
    }

    private bool GroupHas(string id) => groupItems is null || groupItems.Contains(id);

    /// <summary>
    /// The conversation under the suggested reply: the plain-text excerpts
    /// (the samples), or the HTML cards over the daemon's board
    /// (BoardConversationBlock, which the main window installs).
    /// </summary>
    public IBoardDetailPart? ConversationPart
    {
        get => conversationPart;
        set
        {
            conversationPart = value;
            ConversationSlot.Content = value?.View;
            value?.Apply(shown);
        }
    }

    /// <summary>
    /// The suggested reply: the samples' static block, or over the daemon's
    /// board the inline editor and Suggest Reply (BoardReplySlot of
    /// BoardReplyEditorHost, which the main window installs).
    /// </summary>
    public IBoardDetailPart? ReplyPart
    {
        get => replyPart;
        set
        {
            replyPart = value;
            ReplySlot.Content = value?.View;
            value?.Apply(shown);
        }
    }

    /// <summary>The case the detail shows, as last applied.</summary>
    public Board.Detail? Shown => shown;

    private BoardController? Controller => actions?.Controller;

    /// <summary>Connects the detail to the case actions and shows the selection.</summary>
    public void Attach(BoardActions boardActions)
    {
        ArgumentNullException.ThrowIfNull(boardActions);
        actions = boardActions;
        ConversationPart = new BoardConversationExcerpts(boardActions.Controller);
        ReplyPart = new BoardSampleReply(boardActions);
        Render();
    }

    /// <summary>
    /// Brings the detail up to date: another case or the "why" box
    /// (Selection), the case itself (Content).
    /// </summary>
    public void Apply(BoardController.Changes changes)
    {
        if ((changes & (BoardController.Changes.Selection | BoardController.Changes.Content)) != 0)
        {
            Render();
        }
    }

    /// <summary>
    /// Gives the keyboard to the state pill, the first control worth it, or
    /// on a done case (whose pill takes no keyboard) to Move Back to Board;
    /// false without a case.
    /// </summary>
    public bool FocusContent() =>
        shown is not null && ((StateButton.IsEnabled && StateButton.Focus(FocusState.Programmatic)) || (grouped ? GroupDone : DoneButton).Focus(FocusState.Programmatic));

    /// <summary>Whether the keyboard is in the detail (the page's Escape and its single keys ask).</summary>
    public bool HasKeyboard => FocusIn(this);

    /// <summary>The detail's Remind… button opens its presets (the board's R).</summary>
    public void OpenRemindMenu()
    {
        if (grouped)
        {
            // Under Remind… while it shows, else (it gave way) under the group.
            if (shown is not null && CaseBar.Visibility == Visibility.Visible)
            {
                GroupRemindMenu.ShowAt(GroupRemind.Visibility == Visibility.Visible ? GroupRemind : CaseGroup);
            }
            return;
        }
        if (shown is not null && ActionBar.Visibility == Visibility.Visible && RemindButton.IsEnabled)
        {
            // The user may have taken Remind… off the row (toolbar-board-list):
            // the presets open under the row then, the key still works.
            RemindMenu.ShowAt(RemindButton.Parent is null ? ActionBar : (FrameworkElement)RemindButton);
        }
    }

    /// <summary>
    /// Gives the keyboard to Reply (GTK's replyButton): where Suggest Reply's
    /// field leaves it when it is disabled under the keyboard.
    /// </summary>
    public bool FocusReplyButton() => shown is not null && (grouped ? GroupReply : ReplyButton).Focus(FocusState.Programmatic);

    /// <inheritdoc/>
    public bool CanShowInMail(Core.Api.BoardCaseId id) => actions?.CanShowInMail(id) == true;

    /// <inheritdoc/>
    public void ShowInMail()
    {
        if (shown is { } d)
        {
            actions?.ShowInMail(d.Id);
        }
    }

    /// <inheritdoc/>
    public void RetryMessages() => Controller?.RetryMessages();

    /// <inheritdoc/>
    public void Toast(string text) => actions?.OnToast?.Invoke(text);

    /// <summary>Renders the controller's detail.</summary>
    public void Render()
    {
        if (Controller is not { } controller)
        {
            return;
        }
        var d = controller.View.Detail;
        var why = controller.State.RevealsWhy;
        shown = d;
        Visibility = d is null ? Visibility.Collapsed : Visibility.Visible;
        IReadOnlyList<Board.CommitmentRow> commitments = d is null
            ? []
            : [.. controller.View.Commitments.Where(k => k.CaseId == d.Id)];
        var key = d is null ? null : RebuildKey(d);
        if (key != built || why != builtWhy || !commitments.SequenceEqual(builtCommitments))
        {
            var sameCase = d?.Id == built?.Id;
            built = key;
            builtWhy = why;
            builtCommitments = commitments;
            var hadFocus = FocusIn(Upper);
            if (d is not null)
            {
                Fill(d, why, commitments);
            }
            if (hadFocus && !FocusIn(Upper) && d is not null)
            {
                FocusContent();
            }
            if (!sameCase)
            {
                Scroll.ChangeView(null, 0, null, disableAnimation: true);
            }
        }
        UpdateTaskMarks(d);
        UpdateBar(d);
        replyPart?.Apply(d);
        conversationPart?.Apply(d);
    }

    // The detail as far as Upper shows it: the suggested reply's text is
    // the reply slot's and the conversation the conversation slot's.
    private static Board.Detail RebuildKey(Board.Detail d) => d with
    {
        Draft = "",
        ConversationTitle = "",
        Messages = [],
        MessagesLoading = false,
        MessagesNote = "",
        MessagesRetry = false,
    };

    private void UpdateBar(Board.Detail? d)
    {
        ActionBar.Visibility = d is null || grouped ? Visibility.Collapsed : Visibility.Visible;
        CaseBar.Visibility = d is null || !grouped ? Visibility.Collapsed : Visibility.Visible;
        if (d is null || actions is null)
        {
            return;
        }
        var done = d.IsDone ? Board.Text.NotDone : Board.Text.Done;
        var reply = actions.ReplyLabel(d.AccountId);
        if (grouped)
        {
            UpdateCaseBar(d, done, reply);
            return;
        }
        MnemonicLabel.Apply(DoneButton, done);
        ArchiveButton.IsEnabled = actions.CanArchive(d.Id);
        // An issue tracker's account cannot delete: no Delete at all.
        var canDelete = actions.CanDelete(d.Id);
        TrashButton.Visibility = canDelete ? Visibility.Visible : Visibility.Collapsed;
        MnemonicLabel.Apply(ReplyButton, reply);
        ReplyButton.IsEnabled = actions.CanReply(d.Id);
        AssignAccessKeys(canDelete
            ? [(DoneButton, done), (RemindButton, Board.Text.Remind), (ArchiveButton, Board.Text.Archive), (TrashButton, Board.Text.Delete), (ReplyButton, reply)]
            : [(DoneButton, done), (RemindButton, Board.Text.Remind), (ArchiveButton, Board.Text.Archive), (ReplyButton, reply)]);
    }

    // CaseBar for the shown case: Done's title and symbol (an arrow back as
    // Move Back to Board), whether Archive acts and Delete shows (an issue
    // tracker's account has none), Reply's title; then what fits.
    private void UpdateCaseBar(Board.Detail d, string done, string reply)
    {
        GroupClose.Visibility = inPanel ? Visibility.Visible : Visibility.Collapsed;
        GroupDivider.Visibility = GroupClose.Visibility;
        SetGroupContent(GroupDone, d.IsDone ? "edit-undo-symbolic" : "object-select-symbolic", done, iconOnly: false);
        GroupArchive.IsEnabled = actions!.CanArchive(d.Id);
        canDeleteShown = actions.CanDelete(d.Id);
        SetGroupContent(GroupReply, "mail-reply-sender-symbolic", reply, iconOnly: false);
        GroupReply.IsEnabled = actions.CanReply(d.Id);
        GroupReply.Visibility = GroupHas("boardReply") ? Visibility.Visible : Visibility.Collapsed;
        AssignAccessKeys(canDeleteShown
            ? [(GroupDone, done), (GroupRemind, Board.Text.Remind), (GroupArchive, Board.Text.Archive), (GroupTrash, Board.Text.Delete), (GroupReply, reply)]
            : [(GroupDone, done), (GroupRemind, Board.Text.Remind), (GroupArchive, Board.Text.Archive), (GroupReply, reply)]);
        FitCaseGroup();
    }

    // A button of the group (or Reply): its symbol before the title, or the
    // symbol alone with the title as its tooltip; the title is its spoken
    // name either way.
    private static void SetGroupContent(Button button, string icon, string label, bool iconOnly)
    {
        var m = Core.Presentation.Mnemonic.Parse(label);
        var glyph = new FontIcon { FontSize = 16, Glyph = Malachi.App.Resources.Icons.Glyph(icon) };
        AutomationProperties.SetAccessibilityView(glyph, Microsoft.UI.Xaml.Automation.Peers.AccessibilityView.Raw);
        if (iconOnly)
        {
            button.Content = glyph;
        }
        else
        {
            var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
            row.Children.Add(glyph);
            row.Children.Add(new TextBlock { Text = m.Label, VerticalAlignment = VerticalAlignment.Center });
            button.Content = row;
        }
        AutomationProperties.SetName(button, m.Label);
        ToolTipService.SetToolTip(button, iconOnly ? m.Label : null);
        button.AccessKey = m.AccessKey ?? "";
    }

    private void OnCaseBarSizeChanged(object sender, SizeChangedEventArgs e)
    {
        if (e.NewSize.Width != e.PreviousSize.Width)
        {
            FitCaseGroup();
        }
    }

    // Delete, Archive and then Remind…, the least needed actions of the
    // group, give way when the bar has no room for all of them (a narrow
    // panel, "Move Back to Board"). Measured from all four each time, so
    // hiding them cannot bring them back on the next pass.
    private void FitCaseGroup()
    {
        if (!grouped || CaseBar.Visibility != Visibility.Visible || CaseBar.ActualWidth <= 0)
        {
            return;
        }
        var infinite = new global::Windows.Foundation.Size(double.PositiveInfinity, double.PositiveInfinity);
        double WidthOf(FrameworkElement e)
        {
            if (!double.IsNaN(e.Width))
            {
                return e.Width;
            }
            if (e is Button { Content: UIElement content } b)
            {
                content.Measure(infinite);
                return content.DesiredSize.Width + b.Padding.Left + b.Padding.Right + b.BorderThickness.Left + b.BorderThickness.Right;
            }
            e.Measure(infinite);
            return e.DesiredSize.Width;
        }
        var spacing = CaseBar.ColumnSpacing;
        var fixedWidth = CaseBar.Padding.Left + CaseBar.Padding.Right + WidthOf(GroupMore) + WidthOf(GroupReply) + (3 * spacing) + 2;
        if (inPanel)
        {
            fixedWidth += WidthOf(GroupClose) + WidthOf(GroupDivider) + (2 * spacing);
        }
        var all = new List<(Button Button, Rectangle? Line)>();
        foreach (var (id, button, line) in new (string, Button, Rectangle?)[] { ("boardDone", GroupDone, null), ("boardRemind", GroupRemind, GroupRemindLine), ("boardArchive", GroupArchive, GroupArchiveLine), ("boardTrash", GroupTrash, GroupTrashLine) })
        {
            if (GroupHas(id) && (button != GroupTrash || canDeleteShown))
            {
                all.Add((button, line));
            }
        }
        CaseGroup.Visibility = all.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        var count = all.Count;
        double Need(int n) => all.Take(n).Sum(a => WidthOf(a.Button)) + (n - 1);
        while (count > 1 && fixedWidth + Need(count) > CaseBar.ActualWidth)
        {
            count--;
        }
        foreach (var (button, line) in new (Button, Rectangle?)[] { (GroupDone, null), (GroupRemind, GroupRemindLine), (GroupArchive, GroupArchiveLine), (GroupTrash, GroupTrashLine) })
        {
            var i = all.FindIndex(a => ReferenceEquals(a.Button, button));
            var on = i >= 0 && i < count;
            button.Visibility = on ? Visibility.Visible : Visibility.Collapsed;
            if (line is not null)
            {
                line.Visibility = button.Visibility;
            }
        }
        // The hover fill follows the group's rounded ends.
        var r = Math.Max(0, CaseGroup.CornerRadius.TopLeft - 1);
        for (var i = 0; i < count; i++)
        {
            all[i].Button.CornerRadius = new CornerRadius(i == 0 ? r : 0, i == count - 1 ? r : 0, i == count - 1 ? r : 0, i == 0 ? r : 0);
        }
    }

    // The bar's buttons as GTK labels (MnemonicLabel). Their msgids carry no
    // "_" (a translation's own one wins), so each takes the first letter of
    // its label that no button before it has, Close's (from its msgid)
    // first. Windows-only: GTK's and macOS's buttons have no mnemonics; the
    // labels are translated, and so are the keys.
    private static void AssignAccessKeys(IReadOnlyList<(Button Button, string Label)> buttons)
    {
        var used = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (Core.Presentation.Mnemonic.Parse(Board.Text.Close).AccessKey is { } close)
        {
            used.Add(close);
        }
        foreach (var (_, label) in buttons)
        {
            if (Core.Presentation.Mnemonic.Parse(label).AccessKey is { } own)
            {
                used.Add(own);
            }
        }
        foreach (var (button, label) in buttons)
        {
            var m = Core.Presentation.Mnemonic.Parse(label);
            if (m.AccessKey is not null)
            {
                continue;
            }
            var key = "";
            foreach (var c in m.Label)
            {
                var k = char.ToUpperInvariant(c).ToString();
                if (char.IsLetterOrDigit(c) && !char.IsSurrogate(c) && !used.Contains(k))
                {
                    key = k;
                    break;
                }
            }
            button.AccessKey = key;
            if (key.Length > 0)
            {
                used.Add(key);
            }
        }
    }

    private void Fill(Board.Detail d, bool why, IReadOnlyList<Board.CommitmentRow> commitments)
    {
        AutomationProperties.SetName(this, d.SpokenTitle);

        // The header line. A done case has no Move To (as its context
        // menu): a new state would not take it out of Done.
        StatePill.State = d.State;
        StatePill.Text = d.StateTitle;
        StateButton.IsEnabled = !d.IsDone;
        BadgeList.ItemsSource = d.Badges.Count == 0 ? null : d.Badges.ToList();
        BadgeList.Visibility = Vis(d.Badges.Count > 0);
        Show(RemindText, d.RemindText);
        AccountText.Text = d.Account;
        ToolTipService.SetToolTip(AccountTag, d.Account.Length > 0 ? d.Account : null);
        AccountTag.Visibility = Vis(d.Account.Length > 0);
        if (d.Issue is { } issue)
        {
            IssueTag.StatusStyle = issue.Style;
            IssueTag.Text = issue.Key.Length == 0 ? issue.Status : issue.Status.Length == 0 ? issue.Key : issue.Key + " " + issue.Status;
        }
        else
        {
            IssueTag.Text = "";
        }
        UnstarLink.Visibility = Vis(d.CanUnstar);

        // Why is this here?
        WhyBox.Visibility = Vis(why);
        WhyMark.Text = d.WhyIsAssistant ? Board.Text.AssistantMark : "";
        WhyMark.Visibility = Vis(d.WhyIsAssistant);
        WhyText.Text = d.Why;
        AutomationProperties.SetName(WhyText, d.WhyIsAssistant ? Board.Text.SpokenAssistant(d.Why) : "");
        Show(SourceText, d.SourceText);
        WhyNotesPanel.Children.Clear();
        foreach (var note in d.WhyNotes)
        {
            WhyNotesPanel.Children.Add(new TextBlock { Text = note, Style = (Style)Resources["DetailCaptionStyle"] });
        }
        WhyNotesPanel.Visibility = Vis(d.WhyNotes.Count > 0);

        // The title: who and when above it, the subject under an assistant's.
        Show(MetaText, d.Person.Length > 0 && d.Time.Length > 0 ? d.Byline : d.Person + d.Time);
        TitleMark.Text = d.TitleIsAssistant ? Board.Text.AssistantMark : "";
        TitleMark.Visibility = Vis(d.TitleIsAssistant);
        TitleText.Text = d.Title;
        AutomationProperties.SetName(TitleText, d.SpokenTitle);
        Show(SubjectText, d.Subject);

        // The deadline with its quote on a line of its own.
        DeadlineBlock.Visibility = Vis(d.Due.Length > 0);
        DueText.Text = d.Due;
        Show(DueQuoteText, d.DueQuote.Length > 0 ? Board.Text.Quoted(d.DueQuote) : "");
        // Beside the date: Add to Calendar…, or In Calendar and the way to
        // the event once the user made one of the deadline.
        var linked = d.DueEvent is not null;
        AddToCalendarLink.Visibility = Vis(!linked && d.DueOffered && actions?.CanAddToCalendar(d.Id) == true);
        InCalendarMark.Visibility = Vis(linked);
        ShowEventLink.Visibility = Vis(linked && actions?.CanShowDeadlineEvent(d.Id) == true);

        // Where the summary would be, quietly: the notes no longer count.
        Show(StaleText, d.StaleNote);
        SummaryBox.Visibility = Vis(d.Summary.Length > 0);
        SummaryText.Text = d.Summary;
        TasksBlock.Visibility = Vis(d.Tasks.Count > 0);
        taskMarksKey = "";

        CommitmentsBlock.Visibility = Vis(commitments.Count > 0);
        CommitmentsList.Children.Clear();
        foreach (var k in commitments)
        {
            CommitmentsList.Children.Add(new BoardCommitmentView
            {
                Commitment = k,
                OnTick = (id, done) => Controller?.SetCommitmentDone(id, done),
            });
        }
    }

    private static void Show(TextBlock block, string text)
    {
        block.Text = text;
        block.Visibility = Vis(text.Length > 0);
    }

    private static Visibility Vis(bool on) => on ? Visibility.Visible : Visibility.Collapsed;

    // Whether the keyboard is in container.
    private bool FocusIn(DependencyObject container)
    {
        if (XamlRoot is null)
        {
            return false;
        }
        for (var d = FocusManager.GetFocusedElement(XamlRoot) as DependencyObject; d is not null; d = VisualTreeHelper.GetParent(d))
        {
            if (ReferenceEquals(d, container))
            {
                return true;
            }
        }
        return false;
    }

    private void OnCloseClick(object sender, RoutedEventArgs e) => CloseRequested?.Invoke(this, EventArgs.Empty);

    private void OnDoneClick(object sender, RoutedEventArgs e)
    {
        if (shown is { } d)
        {
            actions?.ToggleDone(d.Id);
        }
    }

    private void OnArchiveClick(object sender, RoutedEventArgs e)
    {
        if (shown is { } d)
        {
            actions?.Archive(d.Id);
        }
    }

    private void OnTrashClick(object sender, RoutedEventArgs e)
    {
        if (shown is { } d)
        {
            actions?.Trash(d.Id);
        }
    }

    private void OnReplyClick(object sender, RoutedEventArgs e)
    {
        if (shown is { } d)
        {
            actions?.Reply(d.Id);
        }
    }

    private void OnWhyClick(object sender, RoutedEventArgs e) => Controller?.ToggleWhy();

    private void OnUnstarClick(object sender, RoutedEventArgs e)
    {
        if (shown is { } d)
        {
            actions?.Unstar(d.Id);
        }
    }

    // Add to Calendar… at the deadline: New Event filled from it.
    private void OnAddToCalendarClick(object sender, RoutedEventArgs e)
    {
        if (shown is { } d)
        {
            actions?.AddToCalendar(d.Id);
        }
    }

    // The to-dos with Add to Tasks… or their task's mark, and To Tasks… or
    // the mark at the deadline; drawn again only when what they show
    // changed (a link made after Save changes the case, not the detail).
    private void UpdateTaskMarks(Board.Detail? d)
    {
        if (d is null || actions is not { } a)
        {
            return;
        }
        var marks = a.TaskMarks(d.Id, d.Tasks.Count);
        var due = d.Due.Length > 0 ? a.DueTaskMark(d.Id) : default;
        var dueOffered = due.Offered && a.CanAddDueTask(d.Id);
        var key = string.Join("\u001e", d.Tasks.Select((t, i) => t + "\u001f" + marks[i].Item + "\u001f" + marks[i].Mark))
            + "\u001d" + due + dueOffered + (a.OnAddTaskFromItem is null);
        if (key == taskMarksKey)
        {
            return;
        }
        taskMarksKey = key;
        DueTaskLink.Content = TaskLinkContent(Malachi.Core.Tasks.Tsk.DeadlineToTasks);
        DueTaskLink.Visibility = Vis(dueOffered && due.Task is null);
        DueTaskMark.Content = MarkContent(due);
        DueTaskMark.Visibility = Vis(due.Task is not null);
        ToolTipService.SetToolTip(DueTaskMark, Malachi.Core.Tasks.Tsk.ViewTitle);
        FillTodos(d, marks);
    }

    // tasksBlock: each to-do as a ring and its text, then Add to Tasks… or the mark.
    private void FillTodos(Board.Detail d, IReadOnlyList<(int Item, Malachi.Core.Tasks.Tsk.CaseMark Mark)> marks)
    {
        TasksList.Children.Clear();
        for (var i = 0; i < d.Tasks.Count; i++)
        {
            var row = new Grid { Margin = new Thickness(0, 0, 0, 6), ColumnSpacing = 8 };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            row.Children.Add(new Ellipse { Style = (Style)Application.Current.Resources["TaskTodoRingStyle"] });
            var text = new TextBlock
            {
                Text = d.Tasks[i],
                IsTextSelectionEnabled = true,
                Style = (Style)Application.Current.Resources["BodyTextBlockStyle"],
                TextWrapping = TextWrapping.Wrap,
            };
            Grid.SetColumn(text, 1);
            row.Children.Add(text);
            var (item, mark) = marks[i];
            HyperlinkButton? control = null;
            if (mark.Task is not null)
            {
                control = new HyperlinkButton { Content = MarkContent(mark), Padding = new Thickness(2, 0, 2, 0) };
                ToolTipService.SetToolTip(control, Malachi.Core.Tasks.Tsk.ViewTitle);
                AutomationProperties.SetAutomationId(control, "BoardTodoInTasks:" + i.ToString(System.Globalization.CultureInfo.InvariantCulture));
                control.Click += (_, _) => actions?.ShowTask(mark);
            }
            else if (mark.Offered && actions?.OnAddTaskFromItem is not null)
            {
                control = new HyperlinkButton { Content = TaskLinkContent(Malachi.Core.Tasks.Tsk.AddToTasks), Padding = new Thickness(2, 0, 2, 0) };
                AutomationProperties.SetAutomationId(control, "BoardTodoAddToTasks:" + i.ToString(System.Globalization.CultureInfo.InvariantCulture));
                var id = d.Id;
                control.Click += (_, _) => actions?.AddTaskFromItem(id, item);
            }
            if (control is not null)
            {
                control.VerticalAlignment = VerticalAlignment.Top;
                Grid.SetColumn(control, 2);
                row.Children.Add(control);
            }
            TasksList.Children.Add(row);
        }
    }

    // Add to Tasks… / To Tasks…: the check box glyph and the label.
    private static StackPanel TaskLinkContent(string label)
    {
        var panel = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
        panel.Children.Add(new FontIcon
        {
            Glyph = Malachi.App.Resources.Icons.Glyph("checkbox-checked-symbolic"),
            FontSize = 12,
        });
        panel.Children.Add(new TextBlock { Text = label });
        AutomationProperties.SetName(panel, label);
        return panel;
    }

    // In Tasks (or In Tasks, done) with a check mark, in the success colour.
    private static TextBlock MarkContent(Malachi.Core.Tasks.Tsk.CaseMark mark) => new()
    {
        Text = "✓ " + Malachi.Core.Tasks.Tsk.MarkText(mark),
        Style = (Style)Application.Current.Resources["TaskMarkTextStyle"],
    };

    // To Tasks… at the deadline.
    private void OnDueTaskClick(object sender, RoutedEventArgs e)
    {
        if (shown is { } d)
        {
            actions?.AddTaskFromDue(d.Id);
        }
    }

    // The deadline's In Tasks: the task in the Tasks view.
    private void OnDueTaskMarkClick(object sender, RoutedEventArgs e)
    {
        if (shown is { } d && actions is { } a)
        {
            a.ShowTask(a.DueTaskMark(d.Id));
        }
    }

    // Show in Calendar beside In Calendar.
    private void OnShowDeadlineEventClick(object sender, RoutedEventArgs e)
    {
        if (shown is { } d)
        {
            actions?.ShowDeadlineEvent(d.Id);
        }
    }

    // Remind…'s presets for now (the date moves on), built as the menu opens.
    private void OnRemindOpening(object? sender, object e)
    {
        if (shown is { } d && actions is not null)
        {
            actions.FillRemindMenu(((MenuFlyout)sender!).Items, d.Id);
        }
    }

    private void OnStateMenuOpening(object? sender, object e)
    {
        if (shown is { } d && actions is not null)
        {
            actions.FillStateMenu(StateMenu.Items, d.Id);
        }
    }

    // GTK's boardDetailMenu: Show in Mail; Unstar too, as the link beside
    // Why is this here?.
    private void OnMoreOpening(object? sender, object e)
    {
        var menu = (MenuFlyout)sender!;
        menu.Items.Clear();
        if (shown is not { } d || actions is null)
        {
            return;
        }
        var id = d.Id;
        menu.Items.Add(BoardMenuItem.Make(
            Board.Text.ShowInMail, () => actions.ShowInMail(id), actions.CanShowInMail(id), "BoardShowInMail"));
        if (actions.CanUnstar(id))
        {
            menu.Items.Add(BoardMenuItem.Make(Board.Text.Unstar, () => actions.Unstar(id), automationId: "BoardMenuUnstar"));
        }
    }
}
