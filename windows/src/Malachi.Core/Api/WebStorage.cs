// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of backend/pkg/api/storage.go (all of it) and the web storage parts
// of types.go (AccountStorage, AccountConfig.Storage,
// Credentials.StorageSession, CapabilityStorage, AccountTestResult.Storage)
// and errors.go (1118, 1310, 1311); Swift: none yet (the Go reference
// ui/internal/storagectl and the Omarchy client came first); contract:
// docs/api.md §2, §4.24; design: docs/plans/web-storage.md.
//
// A web storage account (AccountKind.Storage) is one folder of a Nextcloud
// or another WebDAV server, which the daemon reads and writes only inside.
// Every folder name and product name from the server is untrusted display
// text, cleaned by the daemon and again by the client, and shown as plain
// text only (TextBlock.Text). A browser sign-in's address is opened only
// when it is http or https with a host.
//
// Windows: the file is WebStorage.cs because Storage.cs mirrors
// system.storage (SystemStorageResult). Go's StorageTarget, embedded in the
// params of storage.browse, storage.createFolder and storage.test, is the
// base record of those three, as Occurrence is CalendarEvent's (encoding/json
// writes an embedded struct's fields flattened, and a derived record writes
// its base's members alike). The empty results (StorageLoginCancelResult,
// StorageTestResult) are EmptyResult. The limits of storage.go are in
// API.Limits; the clients' budgets in StorageTimeouts.

using System;
using System.Collections.Generic;
using System.Text.Json.Serialization;

namespace Malachi.Core.Api;

/// <summary>api.StorageProvider: what kind of server a web storage account is.</summary>
[JsonConverter(typeof(StringWireValueConverter<StorageProvider>))]
public readonly record struct StorageProvider(string Value) : IWireEnumeration<StorageProvider>
{
    /// <summary>A Nextcloud: WebDAV under remote.php/dav, sign-in in the browser (Login Flow v2) or with an app password.</summary>
    public const string Nextcloud = "nextcloud";

    /// <summary>Any other WebDAV server: the address is the file root, a user name and password.</summary>
    public const string WebDav = "webdav";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator StorageProvider(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>
/// api.StorageConfig: the <c>storage</c> block of an account of kind
/// <c>storage</c> (its password is <see cref="Credentials.Password"/>, or a
/// browser sign-in's <see cref="Credentials.StorageSession"/>).
/// </summary>
public sealed record StorageConfig
{
    /// <summary>The kind of server, as <c>storage.detect</c> found it.</summary>
    [JsonPropertyName("provider")]
    public required StorageProvider Provider { get; init; }

    /// <summary>The server's address, normalised by <c>storage.detect</c> (https, no user info, query or fragment).</summary>
    [JsonPropertyName("serverUrl")]
    public required string ServerUrl { get; init; }

    /// <summary>The login name the password belongs to; always written.</summary>
    [JsonPropertyName("username")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string Username { get; init => field = value ?? ""; } = "";

    /// <summary>
    /// The daemon's id of the user (a Nextcloud's, read after the sign-in);
    /// clients leave it as they got it and drop it when the user name changes.
    /// </summary>
    [JsonPropertyName("userId")]
    public string? UserId { get; init => field = string.IsNullOrEmpty(value) ? null : value; }

    /// <summary>The folder, relative to the file root ("" the root itself); always written.</summary>
    [JsonPropertyName("folder")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string Folder { get; init => field = value ?? ""; } = "";

    /// <summary>
    /// The password is an app password the daemon got from a browser sign-in
    /// (it revokes it with the account). Set by the daemon; false is written
    /// as absent.
    /// </summary>
    [JsonPropertyName("appPassword")]
    public bool? AppPassword { get; init => field = value == true ? true : null; }

    /// <summary>Whether <see cref="AppPassword"/> is set.</summary>
    [JsonIgnore]
    public bool IsAppPassword => AppPassword == true;

    /// <summary>The pinned SHA-256 fingerprint of the server's certificate (64 hex); absent for none.</summary>
    [JsonPropertyName("certificateSha256")]
    public string? CertificateSha256 { get; init => field = string.IsNullOrEmpty(value) ? null : value; }
}

/// <summary>api.StorageDetectParams: what server is at an address.</summary>
public sealed record StorageDetectParams
{
    /// <summary>The address as typed (trimmed); https is assumed without a scheme.</summary>
    [JsonPropertyName("serverUrl")]
    public required string ServerUrl { get; init; }

    /// <summary>A certificate the user trusted; absent for none.</summary>
    [JsonPropertyName("certificateSha256")]
    public string? CertificateSha256 { get; init => field = string.IsNullOrEmpty(value) ? null : value; }
}

/// <summary>api.StorageDetectResult: the server found.</summary>
public sealed record StorageDetectResult
{
    /// <summary>A Nextcloud or another WebDAV server.</summary>
    [JsonPropertyName("provider")]
    public required StorageProvider Provider { get; init; }

    /// <summary>The address normalised, as <see cref="StorageConfig.ServerUrl"/>.</summary>
    [JsonPropertyName("serverUrl")]
    public required string ServerUrl { get; init; }

    /// <summary>The server signs in in the browser (<c>storage.loginStart</c>).</summary>
    [JsonPropertyName("loginFlow")]
    public bool LoginFlow { get; init; }

    /// <summary>The server's product name; untrusted display text.</summary>
    [JsonPropertyName("productName")]
    public string? ProductName { get; init; }

    /// <summary>The server's version; untrusted display text.</summary>
    [JsonPropertyName("version")]
    public string? Version { get; init; }
}

/// <summary>api.StorageLoginStartParams: start a browser sign-in on a server that has one.</summary>
public sealed record StorageLoginStartParams
{
    /// <summary>The server, as <see cref="StorageDetectResult.ServerUrl"/>.</summary>
    [JsonPropertyName("serverUrl")]
    public required string ServerUrl { get; init; }

    /// <summary>A certificate the user trusted; absent for none.</summary>
    [JsonPropertyName("certificateSha256")]
    public string? CertificateSha256 { get; init => field = string.IsNullOrEmpty(value) ? null : value; }
}

/// <summary>api.StorageLoginStartResult: the session and the address the client opens in the browser.</summary>
public sealed record StorageLoginStartResult
{
    /// <summary>The session, for <c>storage.loginWait</c> and <c>storage.loginCancel</c>.</summary>
    [JsonPropertyName("sessionId")]
    public required string SessionId { get; init; }

    /// <summary>The address the user allows Malachi Mail at; opened only when http or https with a host.</summary>
    [JsonPropertyName("loginUrl")]
    public required string LoginUrl { get; init; }
}

/// <summary>api.StorageLoginWaitParams: wait for a browser sign-in.</summary>
public sealed record StorageLoginWaitParams
{
    /// <summary>The session of <c>storage.loginStart</c>.</summary>
    [JsonPropertyName("sessionId")]
    public required string SessionId { get; init; }
}

/// <summary>
/// api.StorageLoginWaitResult: whether the sign-in is complete (the daemon
/// answers at the latest after 60 seconds; not done means ask again).
/// </summary>
public sealed record StorageLoginWaitResult
{
    /// <summary>The user allowed Malachi Mail; the session's app password stays in the daemon.</summary>
    [JsonPropertyName("done")]
    public bool Done { get; init; }

    /// <summary>The login name the server reported, once done; untrusted display text.</summary>
    [JsonPropertyName("username")]
    public string? Username { get; init; }
}

/// <summary>api.StorageLoginCancelParams: end a browser sign-in that was not used.</summary>
public sealed record StorageLoginCancelParams
{
    /// <summary>The session of <c>storage.loginStart</c>.</summary>
    [JsonPropertyName("sessionId")]
    public required string SessionId { get; init; }
}

/// <summary>
/// api.StorageTarget: the server of <c>storage.browse</c>,
/// <c>storage.createFolder</c> and <c>storage.test</c>: a stored account
/// (<see cref="AccountId"/> alone, with its credentials and pin), or a
/// configuration with the credentials given in the assistant; an account
/// with a configuration is the account's stored password over the edited
/// configuration.
/// </summary>
public record StorageTarget
{
    /// <summary>A stored storage account; absent for none.</summary>
    [JsonPropertyName("accountId")]
    public AccountId? AccountId { get; init; }

    /// <summary>The configuration to use; absent for the stored account's.</summary>
    [JsonPropertyName("config")]
    public StorageConfig? Config { get; init; }

    /// <summary>The credentials to use; absent for the stored account's.</summary>
    [JsonPropertyName("credentials")]
    public Credentials? Credentials { get; init; }
}

/// <summary>api.StorageBrowseParams: the folders directly in a folder.</summary>
public sealed record StorageBrowseParams : StorageTarget
{
    /// <summary>The folder, relative to the file root ("" the root); always written.</summary>
    [JsonPropertyName("path")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string Path { get; init => field = value ?? ""; } = "";
}

/// <summary>api.StorageFolder: a folder of a listing.</summary>
public sealed record StorageFolder
{
    /// <summary>Its name; untrusted display text.</summary>
    [JsonPropertyName("name")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string Name { get; init => field = value ?? ""; } = "";

    /// <summary>Its path relative to the file root, as <see cref="StorageConfig.Folder"/>; what goes back in the calls.</summary>
    [JsonPropertyName("path")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string Path { get; init => field = value ?? ""; } = "";
}

/// <summary>
/// api.StorageBrowseResult: the folders directly in <see cref="Path"/>, at
/// most <see cref="API.Limits.MaxStorageFolders"/>; <see cref="Truncated"/>
/// when there were more.
/// </summary>
public sealed record StorageBrowseResult
{
    /// <summary>The folder listed.</summary>
    [JsonPropertyName("path")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string Path { get; init => field = value ?? ""; } = "";

    /// <summary>The folders in it; absent or null reads as empty, always written.</summary>
    [JsonPropertyName("folders")]
    [JsonConverter(typeof(NullAsEmptyListConverter<StorageFolder>))]
    public IReadOnlyList<StorageFolder> Folders { get; init => field = value ?? []; } = [];

    /// <summary>There were more; false is written as absent.</summary>
    [JsonPropertyName("truncated")]
    public bool? Truncated { get; init => field = value == true ? true : null; }

    /// <summary>Whether <see cref="Truncated"/> is set.</summary>
    [JsonIgnore]
    public bool IsTruncated => Truncated == true;
}

/// <summary>api.StorageCreateFolderParams: make a folder (its parent exists).</summary>
public sealed record StorageCreateFolderParams : StorageTarget
{
    /// <summary>The new folder, relative to the file root; always written.</summary>
    [JsonPropertyName("path")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string Path { get; init => field = value ?? ""; } = "";
}

/// <summary>api.StorageCreateFolderResult: the folder made.</summary>
public sealed record StorageCreateFolderResult
{
    /// <summary>Its path relative to the file root.</summary>
    [JsonPropertyName("path")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string Path { get; init => field = value ?? ""; } = "";
}

/// <summary>
/// api.StorageTestParams: test the target's folder (a small file written,
/// read and deleted); a stored account alone tests its stored folder.
/// </summary>
public sealed record StorageTestParams : StorageTarget;

/// <summary>
/// The clients' budgets of the <c>storage.*</c> calls and of saving a
/// storage account (storagectl/controller.go, docs/api.md §4.24).
/// </summary>
public static class StorageTimeouts
{
    /// <summary><c>storage.detect</c> (storagectl <c>detectTimeout</c>).</summary>
    public static readonly TimeSpan Detect = TimeSpan.FromSeconds(20);

    /// <summary><c>storage.loginStart</c> (storagectl <c>loginTimeout</c>).</summary>
    public static readonly TimeSpan LoginStart = TimeSpan.FromSeconds(20);

    /// <summary>
    /// <c>storage.loginWait</c>, which answers at the latest after 60 seconds
    /// (storagectl <c>waitTimeout</c>).
    /// </summary>
    public static readonly TimeSpan LoginWait = TimeSpan.FromSeconds(75);

    /// <summary><c>storage.loginCancel</c> (storagectl <c>cancelTimeout</c>).</summary>
    public static readonly TimeSpan LoginCancel = TimeSpan.FromSeconds(10);

    /// <summary><c>storage.browse</c> (storagectl <c>browseTimeout</c>).</summary>
    public static readonly TimeSpan Browse = TimeSpan.FromSeconds(30);

    /// <summary><c>storage.createFolder</c> (storagectl <c>createTimeout</c>).</summary>
    public static readonly TimeSpan CreateFolder = TimeSpan.FromSeconds(30);

    /// <summary><c>storage.test</c>: a file written, read and deleted (storagectl <c>testTimeout</c>).</summary>
    public static readonly TimeSpan Test = TimeSpan.FromSeconds(45);

    /// <summary>
    /// <c>account.add</c> and <c>account.update</c> of a storage account,
    /// which test again and store the password (storagectl <c>saveTimeout</c>).
    /// </summary>
    public static readonly TimeSpan Save = TimeSpan.FromSeconds(60);
}
