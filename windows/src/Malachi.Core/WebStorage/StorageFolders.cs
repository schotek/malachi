// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/storagectl/folder.go (Folder, Crumb, CleanName,
// Crumbs, Parent, Join, DisplayPath, CheckFolderName, CheckServer,
// loopback, hostOf); macOS: macos/Sources/MalachiCore/WebStorage/.
//
// The paths of the web storage assistant: relative to the file root of the
// server, segments joined by "/", the root is "" (docs/api.md §4.24). Every
// name from the server is cleaned again before it is shown, since the text
// is the server's (CLAUDE.md rule 3).
//
// Windows: Go's "(value, ok, problem)" results are tuples; the byte limits
// count UTF-8 bytes as Go's len does; a lone surrogate stands for Go's
// invalid UTF-8.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Net;
using System.Text;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Compose;

namespace Malachi.Core.WebStorage;

/// <summary>
/// storagectl.Folder: a folder of the list: its name as shown (cleaned) and
/// its path relative to the file root, as the daemon gave it, which goes
/// back in the calls.
/// </summary>
public sealed record StorageFolderItem(string Name, string Path);

/// <summary>
/// storagectl.Crumb: a part of the path shown above the list: the root and
/// each folder down to the one shown, each with the path that opens it.
/// </summary>
public sealed record StorageCrumb(string Name, string Path);

/// <summary>ui/internal/storagectl (folder.go): the paths and the checks of the typed fields.</summary>
public static class StorageFolders
{
    /// <summary>
    /// storagectl.CleanName: a name from the server as shown: one line
    /// without control, format or bidi characters, at most
    /// api.MaxStorageNameBytes; "…" when nothing is left.
    /// </summary>
    public static string CleanName(string? s)
    {
        var c = Board.CleanLine(s, API.Limits.MaxStorageNameBytes);
        return c.Length > 0 ? c : "…";
    }

    /// <summary>storagectl.Crumbs: the parts of <paramref name="path"/>, the root (named <paramref name="root"/>) first.</summary>
    public static IReadOnlyList<StorageCrumb> Crumbs(string path, string root)
    {
        ArgumentNullException.ThrowIfNull(path);
        var output = new List<StorageCrumb> { new(root, "") };
        if (path.Length == 0)
        {
            return output;
        }
        var segments = path.Split('/');
        for (var i = 0; i < segments.Length; i++)
        {
            output.Add(new StorageCrumb(CleanName(segments[i]), string.Join('/', segments, 0, i + 1)));
        }
        return output;
    }

    /// <summary>storagectl.Parent: the path above <paramref name="path"/> ("" in the root and for the root).</summary>
    public static string Parent(string path)
    {
        ArgumentNullException.ThrowIfNull(path);
        var i = path.LastIndexOf('/');
        return i >= 0 ? path[..i] : "";
    }

    /// <summary>storagectl.Join: the path of <paramref name="name"/> in <paramref name="parent"/>.</summary>
    public static string Join(string parent, string name) => string.IsNullOrEmpty(parent) ? name : parent + "/" + name;

    /// <summary>storagectl.DisplayPath: a folder path shown on its own ("/" for the root, otherwise the names cleaned).</summary>
    public static string DisplayPath(string path)
    {
        if (string.IsNullOrEmpty(path))
        {
            return "/";
        }
        var segments = path.Split('/');
        for (var i = 0; i < segments.Length; i++)
        {
            segments[i] = CleanName(segments[i]);
        }
        return string.Join('/', segments);
    }

    /// <summary>
    /// storagectl.CheckFolderName: a new folder's name typed in
    /// <paramref name="parent"/>, by the daemon's rules of a path segment:
    /// trimmed; empty is not ok without a problem; ".", "..", control and
    /// format characters and invalid text are refused, as are "/" and "\",
    /// a name over api.MaxStorageSegmentBytes and a path over
    /// api.MaxStoragePathBytes. The path of the new folder when ok.
    /// </summary>
    public static (string Path, bool Ok, string Problem) CheckFolderName(string parent, string name)
    {
        ArgumentNullException.ThrowIfNull(parent);
        var (invalid, slash, tooLong) = StorageText.NameTexts();
        name = (name ?? "").Trim();
        if (name.Length == 0)
        {
            return ("", false, "");
        }
        if (name is "." or "..")
        {
            return ("", false, invalid);
        }
        if (name.AsSpan().IndexOfAny('/', '\\') >= 0)
        {
            return ("", false, slash);
        }
        for (var i = 0; i < name.Length;)
        {
            if (Rune.DecodeFromUtf16(name.AsSpan(i), out var r, out var used) != System.Buffers.OperationStatus.Done)
            {
                return ("", false, invalid);
            }
            var category = Rune.GetUnicodeCategory(r);
            if (category is UnicodeCategory.Control or UnicodeCategory.Format)
            {
                return ("", false, invalid);
            }
            i += used;
        }
        if (Encoding.UTF8.GetByteCount(name) > API.Limits.MaxStorageSegmentBytes)
        {
            return ("", false, tooLong);
        }
        var path = Join(parent, name);
        if (Encoding.UTF8.GetByteCount(path) > API.Limits.MaxStoragePathBytes)
        {
            return ("", false, tooLong);
        }
        return (path, true, "");
    }

    /// <summary>
    /// storagectl.CheckServer: ok once something is typed; an http address
    /// outside this computer is refused with StorageStrings.ServerHttps (a
    /// password never goes unencrypted over the network).
    /// </summary>
    public static (bool Ok, string Problem) CheckServer(string? raw)
    {
        var s = (raw ?? "").Trim();
        if (s.Length == 0)
        {
            return (false, "");
        }
        if (s.StartsWith("http://", StringComparison.OrdinalIgnoreCase)
            && (UrlSyntax.Hostname(s) is not { } host || !Loopback(host)))
        {
            return (false, StorageText.Texts().ServerHttps);
        }
        return (true, "");
    }

    // storagectl.loopback: a host of this computer.
    private static bool Loopback(string host) =>
        host.Equals("localhost", StringComparison.OrdinalIgnoreCase)
        || (host.IndexOf('%') < 0 && GoIpForm(host) && IPAddress.TryParse(host, out var ip) && IPAddress.IsLoopback(ip));

    // net.ParseIP reads an IPv6 literal or four dotted decimals only, not
    // the short forms IPAddress.TryParse also takes ("127.1", "2130706433").
    private static bool GoIpForm(string host) => host.Contains(':', StringComparison.Ordinal) || host.AsSpan().Count('.') == 3;

    /// <summary>storagectl.hostOf: the host of a server address, typed or normalised; "" when it is none.</summary>
    public static string HostOf(string? s)
    {
        var t = (s ?? "").Trim();
        if (!t.Contains("://", StringComparison.Ordinal))
        {
            t = "https://" + t;
        }
        return UrlSyntax.Hostname(t) is { } host ? host.ToLowerInvariant() : "";
    }
}
