// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Compose/ComposeAttachments.swift
// (attachFiles, insertImage); GTK: ui/internal/compose/pane.go
// (attachFiles, insertImage, the chips' remove) and AttachmentActions.swift
// (DraftAttachmentPreview: a click on a tile previews the file), and the
// Omarchy client's pastedImage (omarchy/src/app/composemanager.cpp): a
// picture pasted into the editor, which the bridge posts as pasteImage
// instead of letting Chromium insert it as a data: image the daemon's
// sanitiser would take out of the draft. The
// compose pane's side of its attachments: the pickers (ComposeFileDialog,
// owned by the host's window; none while the pane has no host), the
// tiles, and the draft controller's part (an attachment added or
// removed is an edit; a failed import puts the status line back). What is
// imported, refused, registered for cid: and removed is Core's
// ComposeAttachmentsController.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using Malachi.Core.I18n;
using Malachi.Core.Presentation;
using Microsoft.Extensions.Logging;
using Microsoft.UI.Xaml;
using Windows.ApplicationModel.DataTransfer;
using Windows.Graphics.Imaging;
using Windows.Storage;
using Windows.Storage.Streams;

namespace Malachi.App.Compose;

/// <summary>The attachments of a compose pane.</summary>
public sealed partial class ComposePane
{
    // compose.go insertImage's filter: "Images", *.png, *.jpg, *.jpeg, *.gif,
    // *.webp (the pattern list is the shell's syntax, not text).
    private const string ImagePatterns = "*.png;*.jpg;*.jpeg;*.gif;*.webp";

    private void WireAttachments()
    {
        attachments.Changed += (_, _) => Chips.Show(attachments.Chips);
        attachments.Edited += (_, _) => draft.MarkDirty();
        attachments.StatusChanged += (_, text) => SetStatus(text);
        attachments.ToastRequested += (_, text) => Toast(text);
        attachments.ImportFailed += (_, _) => draft.RefreshStatus();
        Chips.RemoveRequested += (_, id) => attachments.Remove(id);
        Chips.PreviewRequested += (_, e) => PreviewAttachment(e.Id);
    }

    // A click on a tile (DraftAttachmentPreview): the file read back from the
    // daemon, shown in the reader's previewer; a failure is a toast here.
    private void PreviewAttachment(string id)
    {
        if (state.Integration?.Reader?.Services is not { } services || Gone)
        {
            return;
        }
        attachments.Preview(id, services.FileTypes, request =>
        {
            if (!Gone)
            {
                services.Preview.Show(request);
            }
        });
    }

    /// <summary>compose.attach: the file picker, and what is chosen is attached; not in comment mode.</summary>
    public void AttachFiles() => _ = AttachFilesAsync();

    /// <summary>compose.insert-image: one picture inline at the caret.</summary>
    public void InsertImage() => _ = InsertImageAsync();

    // editor.OnDropFiles through XAML: WinUI's WebView2 hands an OLE drop of
    // files to its host rather than to the page (measured), so the editor's
    // slot takes it, as GTK's DropTarget on the editor takes file lists.
    // What the page takes itself arrives as ComposeWebView.FilesDropped.
    private void OnEditorDragOver(object sender, DragEventArgs e)
    {
        if (!IsComment && e.DataView.Contains(StandardDataFormats.StorageItems))
        {
            e.AcceptedOperation = DataPackageOperation.Copy;
            e.Handled = true;
            EditorDropOutline.Visibility = Visibility.Visible;
        }
    }

    private void OnEditorDragLeave(object sender, DragEventArgs e) =>
        EditorDropOutline.Visibility = Visibility.Collapsed;

    private void OnEditorDrop(object sender, DragEventArgs e)
    {
        EditorDropOutline.Visibility = Visibility.Collapsed;
        if (IsComment || !e.DataView.Contains(StandardDataFormats.StorageItems))
        {
            return;
        }
        e.Handled = true;
        _ = AttachDroppedAsync(e.DataView, e.GetDeferral());
    }

    private async Task AttachDroppedAsync(DataPackageView data, DragOperationDeferral deferral)
    {
        IReadOnlyList<IStorageItem> items;
        try
        {
            items = await data.GetStorageItemsAsync();
        }
        catch (Exception e) when (e is System.Runtime.InteropServices.COMException or UnauthorizedAccessException)
        {
            LogDropFailed(logger, e);
            return;
        }
        finally
        {
            deferral.Complete();
        }
        if (Gone)
        {
            return;
        }
        // An item the shell cannot name by a path (a phone, a virtual
        // folder) has none: "Only local files can be attached".
        attachments.AttachFiles(items.Select(i => string.IsNullOrEmpty(i.Path) ? null : i.Path));
    }

    // compose.attach: files to attach, as many as chosen; not in comment mode.
    private async Task AttachFilesAsync()
    {
        if (IsComment)
        {
            return;
        }
        var picked = await PickAsync(L10n.T("Attach Files"), multiple: true, filter: null);
        if (picked is null || Gone)
        {
            return; // cancelled
        }
        attachments.AttachFiles(picked);
    }

    // compose.insert-image: one picture, imported inline and inserted at the
    // caret as cid:<contentId>; in comment mode only where a comment keeps
    // pictures.
    private async Task InsertImageAsync()
    {
        if (!InsertsImages)
        {
            return;
        }
        var picked = await PickAsync(L10n.T("Insert Image"), multiple: false, filter: (L10n.T("Images"), ImagePatterns));
        if (picked is not { Count: > 0 } || Gone)
        {
            return;
        }
        InsertImageFile(picked[0]);
    }

    // Whether the pane takes inline pictures: a message does, a comment only
    // where the issue tracker keeps them.
    private bool InsertsImages =>
        !IsComment || Malachi.Core.IssueTrackers.Jira.CommentAllows(Malachi.Core.IssueTrackers.JiraFormat.Image);

    // The picture at path imported inline and inserted at the caret as
    // cid:<contentId> (Insert Image's and a pasted picture's way).
    private void InsertImageFile(string? path) =>
        attachments.InsertImage(path, url =>
        {
            editor.Exec("insertImage", url);
            FocusEditor();
        });

    // The bridge's pasteImage (EditorChannel.PasteImageRequested): the page
    // held a paste with a picture among its files, which goes in here as
    // Insert Image puts a picked file in. Nothing happens when the clipboard
    // holds no picture after all, or when another program holds it.
    private void PasteImage() => _ = PasteImageAsync();

    private async Task PasteImageAsync()
    {
        if (!InsertsImages || Gone)
        {
            return;
        }
        string? path;
        try
        {
            path = await ClipboardPictureAsync();
        }
#pragma warning disable CA1031 // The clipboard (another program may hold it), the image codecs and the file system: any failure is a paste that does nothing.
        catch (Exception e)
#pragma warning restore CA1031
        {
            LogPasteFailed(logger, e.GetType().Name, e.HResult);
            return;
        }
        if (path is null || Gone)
        {
            return;
        }
        InsertImageFile(path);
    }

    // The picture the clipboard holds, as a local file: a copied picture
    // file by its own path; a bitmap (a screenshot) encoded as PNG and
    // written into the private open directory under
    // ComposeAttachmentsController.PastedPictureName. Null when it holds
    // neither.
    private async Task<string?> ClipboardPictureAsync()
    {
        var content = Clipboard.GetContent();
        if (content.Contains(StandardDataFormats.StorageItems))
        {
            var items = await content.GetStorageItemsAsync();
            if (items.OfType<StorageFile>().Select(f => f.Path).FirstOrDefault(ComposeAttachmentsController.IsPastedPictureFile) is { } file)
            {
                return file;
            }
        }
        if (!content.Contains(StandardDataFormats.Bitmap))
        {
            return null;
        }
        var reference = await content.GetBitmapAsync();
        byte[] png;
        using (var source = await reference.OpenReadAsync())
        {
            var decoder = await BitmapDecoder.CreateAsync(source);
            using var bitmap = await decoder.GetSoftwareBitmapAsync(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Straight);
            using var stream = new InMemoryRandomAccessStream();
            var encoder = await BitmapEncoder.CreateAsync(BitmapEncoder.PngEncoderId, stream);
            encoder.SetSoftwareBitmap(bitmap);
            await encoder.FlushAsync();
            png = new byte[stream.Size];
            using var reader = new DataReader(stream.GetInputStreamAt(0));
            await reader.LoadAsync((uint)stream.Size);
            reader.ReadBytes(png);
        }
        if (png.Length == 0)
        {
            return null;
        }
        var name = ComposeAttachmentsController.PastedPictureName(DateTime.Now);
        var openDir = state.OpenDir;
        return await Task.Run(() => openDir.Write(name, png));
    }

    private async Task<IReadOnlyList<string?>?> PickAsync(string title, bool multiple, (string Name, string Patterns)? filter)
    {
        if (Handle == 0)
        {
            return null;
        }
        try
        {
            return await ComposeFileDialog.OpenAsync(Handle, title, multiple, filter);
        }
        catch (Exception e) when (e is System.Runtime.InteropServices.COMException or InvalidCastException or UnauthorizedAccessException)
        {
            LogPickerFailed(logger, e);
            return null;
        }
    }

    [LoggerMessage(Level = LogLevel.Warning, Message = "the files dropped on a compose pane could not be read")]
    private static partial void LogDropFailed(ILogger logger, Exception error);

    [LoggerMessage(Level = LogLevel.Warning, Message = "a picture pasted into a compose pane could not be read: {Kind} 0x{HResult:X8}")]
    private static partial void LogPasteFailed(ILogger logger, string kind, int hResult);

    [LoggerMessage(Level = LogLevel.Warning, Message = "the file dialog of a compose pane failed")]
    private static partial void LogPickerFailed(ILogger logger, Exception error);
}
