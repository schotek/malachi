// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of backend/pkg/api/syncgroup.go (all of it) and the sync group parts
// of errors.go (1119, 1209, 1210, 1312, 1313, 1314) and board.go
// (BoardTriage.ElsewhereUntil, ElsewhereName); Swift: none yet (the Go
// reference ui/internal/syncctl and the Omarchy client came first);
// contract: docs/api.md §2, §4.25; design: docs/plans/instance-sync.md.
//
// The instances of one user share a sync group in the folder of a web
// storage account: the board's decisions and, with the scope settings, the
// clients' shared preferences (syncGroup.settingsGet/settingsPut). A
// password never leaves the daemon except in the params of a call; the
// names of other computers and the subjects of conflicts are untrusted
// display text, shown as plain text only (TextBlock.Text).
//
// Windows: the empty structs (SyncGroupStatusParams, SyncGroupLockParams,
// SyncGroupNowParams, SyncGroupConflictsParams, SyncGroupSettingsGetParams,
// SyncGroupLeaveResult) are EmptyParams and EmptyResult. json.RawMessage
// is a JsonElement cloned so that it outlives the document it came from.
// Go's untyped SyncConflictSetting is SyncConflict.SettingKind. The limits
// are in API.Limits, the clients' budgets in SyncGroupTimeouts.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Malachi.Core.Api;

/// <summary>The clients' budgets of the sync group's calls (Go syncctl shortTimeout, longTimeout).</summary>
public static class SyncGroupTimeouts
{
    /// <summary>A call that only reads or forgets (status, probe, lock, conflicts, the settings).</summary>
    public static readonly TimeSpan ShortCall = TimeSpan.FromSeconds(20);

    /// <summary>A call that derives a key from the password or runs a round.</summary>
    public static readonly TimeSpan LongCall = TimeSpan.FromSeconds(90);
}

/// <summary>api.SyncGroupScopes: what the instance shares with its group.</summary>
public sealed record SyncGroupScopes
{
    /// <summary>The board's decisions and annotations.</summary>
    [JsonPropertyName("board")]
    public bool Board { get; init; }

    /// <summary>The clients' shared settings and the board's preferences.</summary>
    [JsonPropertyName("settings")]
    public bool Settings { get; init; }

    /// <summary>
    /// The local task list (its tasks, their links and the user's action on
    /// their reminders). Absent in create and join: on; absent in setScopes:
    /// unchanged (a client of before knows only the other two). The status
    /// of a daemon that shares tasks always has it.
    /// </summary>
    [JsonPropertyName("tasks")]
    public bool? Tasks { get; init; }

    /// <summary>The local task list is shared (absent: yes; Go TasksOn).</summary>
    [JsonIgnore]
    public bool TasksOn => Tasks is null or true;
}

/// <summary>api.SyncGroupPhase: where the instance stands in its group.</summary>
[JsonConverter(typeof(StringWireValueConverter<SyncGroupPhase>))]
public readonly record struct SyncGroupPhase(string Value) : IWireEnumeration<SyncGroupPhase>
{
    /// <summary>The instance is in no group.</summary>
    public const string None = "none";

    /// <summary>In a group, but the group key is not known: syncGroup.unlock with the password.</summary>
    public const string Locked = "locked";

    /// <summary>In a group and synchronising.</summary>
    public const string Running = "running";

    /// <summary>The last round failed (lastError says why); the daemon tries again on its own.</summary>
    public const string Error = "error";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator SyncGroupPhase(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.SyncGroupInitial: what joining does with what the instance already has.</summary>
[JsonConverter(typeof(StringWireValueConverter<SyncGroupInitial>))]
public readonly record struct SyncGroupInitial(string Value) : IWireEnumeration<SyncGroupInitial>
{
    /// <summary>api.SyncGroupTakeGroup: the group's decisions win.</summary>
    public const string Group = "group";

    /// <summary>api.SyncGroupMerge: both are kept; what differs is a conflict.</summary>
    public const string Merge = "merge";

    /// <summary>api.SyncGroupKeepLocal: this instance's decisions win.</summary>
    public const string Local = "local";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator SyncGroupInitial(string value) => new(value);

    /// <summary>Whether it is a known value (Go <c>Valid</c>).</summary>
    public bool IsValid => Value is Group or Merge or Local;

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.SyncGroupEnded: why the instance left its group without leave.</summary>
[JsonConverter(typeof(StringWireValueConverter<SyncGroupEnded>))]
public readonly record struct SyncGroupEnded(string Value) : IWireEnumeration<SyncGroupEnded>
{
    /// <summary>api.SyncGroupRemoved: another instance removed this one, or the group's folder is gone.</summary>
    public const string Removed = "removed";

    /// <summary>api.SyncGroupReplaced: another instance made a new group with a new password.</summary>
    public const string Replaced = "replaced";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator SyncGroupEnded(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.SyncGroupDevice: an instance of the group. Name and Platform are the instance's own words: display text.</summary>
public sealed record SyncGroupDevice
{
    /// <summary>The instance's id.</summary>
    [JsonPropertyName("id")]
    public required string Id { get; init; }

    /// <summary>Its name, untrusted.</summary>
    [JsonPropertyName("name")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string Name { get; init => field = value ?? ""; } = "";

    /// <summary>Its platform, untrusted; absent when not known.</summary>
    [JsonPropertyName("platform")]
    public string? Platform { get; init => field = string.IsNullOrEmpty(value) ? null : value; }

    /// <summary>It is this instance; false is written as absent.</summary>
    [JsonPropertyName("this")]
    public bool? This { get; init => field = value == true ? true : null; }

    /// <summary>Whether <see cref="This"/> is set.</summary>
    [JsonIgnore]
    public bool IsThis => This == true;

    /// <summary>When it last wrote its head; null when never.</summary>
    [JsonPropertyName("lastSeen")]
    public DateTimeOffset? LastSeen { get; init; }
}

/// <summary>
/// api.SyncGroupStatus: syncGroup.status, the answer of every method that
/// changes the state, and notify.syncGroupState's payload.
/// </summary>
public sealed record SyncGroupStatus
{
    /// <summary>Where the instance stands.</summary>
    [JsonPropertyName("phase")]
    public required SyncGroupPhase Phase { get; init; }

    /// <summary>The storage account of the group (or, with <see cref="Ended"/>, to join again).</summary>
    [JsonPropertyName("storageAccountId")]
    public AccountId? StorageAccountId { get; init => field = string.IsNullOrEmpty(value?.Value) ? null : value; }

    /// <summary>The group's id.</summary>
    [JsonPropertyName("groupId")]
    public string? GroupId { get; init => field = string.IsNullOrEmpty(value) ? null : value; }

    /// <summary>This instance's id.</summary>
    [JsonPropertyName("deviceId")]
    public string? DeviceId { get; init => field = string.IsNullOrEmpty(value) ? null : value; }

    /// <summary>This instance's name.</summary>
    [JsonPropertyName("deviceName")]
    public string? DeviceName { get; init => field = string.IsNullOrEmpty(value) ? null : value; }

    /// <summary>The instances of the group, this one first; absent or null reads as empty.</summary>
    [JsonPropertyName("devices")]
    [JsonConverter(typeof(NullAsEmptyListConverter<SyncGroupDevice>))]
    public IReadOnlyList<SyncGroupDevice> Devices { get; init => field = value ?? []; } = [];

    /// <summary>The group key is in the keyring until <see cref="KeyExpires"/>; false is written as absent.</summary>
    [JsonPropertyName("keyRemembered")]
    public bool? KeyRemembered { get; init => field = value == true ? true : null; }

    /// <summary>When the remembered key expires.</summary>
    [JsonPropertyName("keyExpires")]
    public DateTimeOffset? KeyExpires { get; init; }

    /// <summary>When the last good round ended.</summary>
    [JsonPropertyName("lastSync")]
    public DateTimeOffset? LastSync { get; init; }

    /// <summary>The last round's failure (an error code name and a technical message); not for display as it is.</summary>
    [JsonPropertyName("lastError")]
    public string? LastError { get; init => field = string.IsNullOrEmpty(value) ? null : value; }

    /// <summary>The open conflicts.</summary>
    [JsonPropertyName("conflicts")]
    public int? Conflicts { get; init => field = value is > 0 ? value : null; }

    /// <summary>Changes of other instances that wait for mail this instance does not have yet.</summary>
    [JsonPropertyName("waiting")]
    public int? Waiting { get; init => field = value is > 0 ? value : null; }

    /// <summary>Why the instance is no longer in its group (phase none); null otherwise.</summary>
    [JsonPropertyName("ended")]
    public SyncGroupEnded? Ended { get; init => field = string.IsNullOrEmpty(value?.Value) ? null : value; }

    /// <summary>What this instance shares (in a group only; null from a daemon before the scopes).</summary>
    [JsonPropertyName("scopes")]
    public SyncGroupScopes? Scopes { get; init; }
}

/// <summary>api.SyncGroupRemoveDeviceParams: removes another instance; with a new password the group is made anew.</summary>
public sealed record SyncGroupRemoveDeviceParams
{
    /// <summary>The instance to remove.</summary>
    [JsonPropertyName("deviceId")]
    public required string DeviceId { get; init; }

    /// <summary>The current password, which confirms <see cref="NewPassword"/>.</summary>
    [JsonPropertyName("password")]
    public string? Password { get; init => field = string.IsNullOrEmpty(value) ? null : value; }

    /// <summary>The new group's password; absent: only the instance's journal is deleted.</summary>
    [JsonPropertyName("newPassword")]
    public string? NewPassword { get; init => field = string.IsNullOrEmpty(value) ? null : value; }
}

/// <summary>api.SyncGroupProbeParams: what the folder of a storage account holds.</summary>
public sealed record SyncGroupProbeParams
{
    /// <summary>The storage account.</summary>
    [JsonPropertyName("storageAccountId")]
    public required AccountId StorageAccountId { get; init; }
}

/// <summary>api.SyncGroupProbeResult.</summary>
public sealed record SyncGroupProbeResult
{
    /// <summary>The folder holds a group (join it); false: create one.</summary>
    [JsonPropertyName("hasGroup")]
    public bool HasGroup { get; init; }

    /// <summary>This daemon reads the group's format.</summary>
    [JsonPropertyName("supported")]
    public bool Supported { get; init; }

    /// <summary>How many instances the group has.</summary>
    [JsonPropertyName("devices")]
    public int? Devices { get; init => field = value is > 0 ? value : null; }
}

/// <summary>api.SyncGroupCreateParams.</summary>
public sealed record SyncGroupCreateParams
{
    /// <summary>The storage account whose folder gets the group.</summary>
    [JsonPropertyName("storageAccountId")]
    public required AccountId StorageAccountId { get; init; }

    /// <summary>The group's password; never logged.</summary>
    [JsonPropertyName("password")]
    public required string Password { get; init; }

    /// <summary>This computer's name in the group.</summary>
    [JsonPropertyName("deviceName")]
    public required string DeviceName { get; init; }

    /// <summary>Keep the group key in the keyring for 30 days; false is written as absent.</summary>
    [JsonPropertyName("remember")]
    public bool? Remember { get; init => field = value == true ? true : null; }

    /// <summary>What to share; absent: everything.</summary>
    [JsonPropertyName("scopes")]
    public SyncGroupScopes? Scopes { get; init; }
}

/// <summary>api.SyncGroupJoinParams.</summary>
public sealed record SyncGroupJoinParams
{
    /// <summary>The storage account whose folder holds the group.</summary>
    [JsonPropertyName("storageAccountId")]
    public required AccountId StorageAccountId { get; init; }

    /// <summary>The group's password; never logged.</summary>
    [JsonPropertyName("password")]
    public required string Password { get; init; }

    /// <summary>This computer's name in the group.</summary>
    [JsonPropertyName("deviceName")]
    public required string DeviceName { get; init; }

    /// <summary>What happens to what this instance decided before.</summary>
    [JsonPropertyName("initial")]
    public required SyncGroupInitial Initial { get; init; }

    /// <summary>Keep the group key in the keyring for 30 days; false is written as absent.</summary>
    [JsonPropertyName("remember")]
    public bool? Remember { get; init => field = value == true ? true : null; }

    /// <summary>What to share; absent: everything.</summary>
    [JsonPropertyName("scopes")]
    public SyncGroupScopes? Scopes { get; init; }
}

/// <summary>api.SyncGroupUnlockParams.</summary>
public sealed record SyncGroupUnlockParams
{
    /// <summary>The group's password; never logged.</summary>
    [JsonPropertyName("password")]
    public required string Password { get; init; }

    /// <summary>Keep the group key in the keyring for 30 days; false is written as absent.</summary>
    [JsonPropertyName("remember")]
    public bool? Remember { get; init => field = value == true ? true : null; }
}

/// <summary>api.SyncGroupLeaveParams.</summary>
public sealed record SyncGroupLeaveParams
{
    /// <summary>Delete this instance's journal from the storage too; false is written as absent.</summary>
    [JsonPropertyName("deleteMyFiles")]
    public bool? DeleteMyFiles { get; init => field = value == true ? true : null; }
}

/// <summary>api.SyncGroupChangePasswordParams.</summary>
public sealed record SyncGroupChangePasswordParams
{
    /// <summary>The current password; never logged.</summary>
    [JsonPropertyName("oldPassword")]
    public required string OldPassword { get; init; }

    /// <summary>The new password; never logged.</summary>
    [JsonPropertyName("newPassword")]
    public required string NewPassword { get; init; }
}

/// <summary>
/// api.SyncConflict: a decision two instances made differently about the
/// same case, or a setting both changed, without seeing each other's.
/// </summary>
public sealed record SyncConflict
{
    /// <summary>api.SyncConflictSetting: the <see cref="Kind"/> of a conflict of a setting.</summary>
    public const string SettingKind = "setting";

    /// <summary>The conflict's id.</summary>
    [JsonPropertyName("id")]
    public required string Id { get; init; }

    /// <summary>"state", "done", "remind" (the field group of a case) or "setting".</summary>
    [JsonPropertyName("kind")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string Kind { get; init => field = value ?? ""; } = "";

    /// <summary>The case of a case's conflict.</summary>
    [JsonPropertyName("caseId")]
    public BoardCaseId? CaseId { get; init => field = string.IsNullOrEmpty(value?.Value) ? null : value; }

    /// <summary>The case's account.</summary>
    [JsonPropertyName("accountId")]
    public AccountId? AccountId { get; init => field = string.IsNullOrEmpty(value?.Value) ? null : value; }

    /// <summary>A setting's key (kind setting), or "board.prefs".</summary>
    [JsonPropertyName("key")]
    public string? Key { get; init => field = string.IsNullOrEmpty(value) ? null : value; }

    /// <summary>The case's subject, untrusted.</summary>
    [JsonPropertyName("subject")]
    public string? Subject { get; init => field = string.IsNullOrEmpty(value) ? null : value; }

    /// <summary>This instance's version.</summary>
    [JsonPropertyName("local")]
    public SyncConflictVersion Local { get; init => field = value ?? new(); } = new();

    /// <summary>The other instance's version.</summary>
    [JsonPropertyName("remote")]
    public SyncConflictVersion Remote { get; init => field = value ?? new(); } = new();

    /// <summary>The other instance's id.</summary>
    [JsonPropertyName("remoteDevice")]
    [JsonConverter(typeof(NullAsEmptyStringConverter))]
    public string RemoteDevice { get; init => field = value ?? ""; } = "";

    /// <summary>The other instance's name, untrusted.</summary>
    [JsonPropertyName("remoteName")]
    public string? RemoteName { get; init => field = string.IsNullOrEmpty(value) ? null : value; }
}

/// <summary>api.SyncConflictVersion: one side of a conflict; at most one field is set for its kind.</summary>
public sealed record SyncConflictVersion
{
    /// <summary>A setting's value as this instance's clients hold it; null when it names only what is not here.</summary>
    [JsonPropertyName("value")]
    public JsonElement? Value { get; init => field = RawJson.Own(value); }

    /// <summary>The user's state; null: the automatic state.</summary>
    [JsonPropertyName("state")]
    public BoardState? State { get; init => field = string.IsNullOrEmpty(value?.Value) ? null : value; }

    /// <summary>Done; false is written as absent.</summary>
    [JsonPropertyName("done")]
    public bool? Done { get; init => field = value == true ? true : null; }

    /// <summary>When the case comes back; null: no remind.</summary>
    [JsonPropertyName("remind")]
    public DateTimeOffset? Remind { get; init; }

    /// <summary>When it was decided.</summary>
    [JsonPropertyName("at")]
    public DateTimeOffset? At { get; init; }
}

/// <summary>api.SyncGroupConflictsResult.</summary>
public sealed record SyncGroupConflictsResult
{
    /// <summary>The open conflicts; absent or null reads as empty, always written.</summary>
    [JsonPropertyName("conflicts")]
    [JsonConverter(typeof(NullAsEmptyListConverter<SyncConflict>))]
    public IReadOnlyList<SyncConflict> Conflicts { get; init => field = value ?? []; } = [];
}

/// <summary>api.SyncConflictChoice: settles one conflict.</summary>
public sealed record SyncConflictChoice
{
    /// <summary>The conflict's id.</summary>
    [JsonPropertyName("id")]
    public required string Id { get; init; }

    /// <summary>"local" or "remote".</summary>
    [JsonPropertyName("take")]
    public required string Take { get; init; }
}

/// <summary>api.SyncGroupResolveParams: each of the choices, then every other conflict with a device's version.</summary>
public sealed record SyncGroupResolveParams
{
    /// <summary>The choices; null when none.</summary>
    [JsonPropertyName("choices")]
    public IReadOnlyList<SyncConflictChoice>? Choices { get; init => field = value is { Count: > 0 } ? value : null; }

    /// <summary>The device whose version settles every other conflict; null for none.</summary>
    [JsonPropertyName("preferDevice")]
    public string? PreferDevice { get; init => field = string.IsNullOrEmpty(value) ? null : value; }
}

/// <summary>api.SyncGroupStateNotification (notify.syncGroupState).</summary>
public sealed record SyncGroupStateNotification
{
    /// <summary>The status.</summary>
    [JsonPropertyName("status")]
    public required SyncGroupStatus Status { get; init; }
}

/// <summary>api.SyncGroupSetScopesParams: what the instance shares.</summary>
public sealed record SyncGroupSetScopesParams
{
    /// <summary>Share the board.</summary>
    [JsonPropertyName("board")]
    public bool Board { get; init; }

    /// <summary>Share the settings.</summary>
    [JsonPropertyName("settings")]
    public bool Settings { get; init; }

    /// <summary>Share the local task list; absent keeps what is set.</summary>
    [JsonPropertyName("tasks")]
    public bool? Tasks { get; init; }
}

/// <summary>
/// api.SyncGroupSettingsGetResult: the values of the shared keys the daemon
/// holds, in the client's own words, and the keys it shares.
/// </summary>
public sealed record SyncGroupSettingsGetResult
{
    /// <summary>The values by key; absent or null (Go's nil map) reads as empty, always written.</summary>
    [JsonPropertyName("values")]
    [JsonConverter(typeof(SyncSettingValuesConverter))]
    public IReadOnlyDictionary<string, JsonElement> Values { get; init => field = SyncGroupSettings.Own(value); } = SyncGroupSettings.Empty;

    /// <summary>The shared keys; null when the daemon named none (a missing list keeps what was known).</summary>
    [JsonPropertyName("shared")]
    public IReadOnlyList<string>? Shared { get; init; }
}

/// <summary>api.SyncGroupSettingsPutParams: the client's values of shared keys.</summary>
public sealed record SyncGroupSettingsPutParams
{
    /// <summary>The values by key.</summary>
    [JsonPropertyName("values")]
    [JsonConverter(typeof(SyncSettingValuesConverter))]
    public IReadOnlyDictionary<string, JsonElement> Values { get; init => field = SyncGroupSettings.Own(value); } = SyncGroupSettings.Empty;
}

/// <summary>api.SyncGroupSettingsPutResult: the keys not taken.</summary>
public sealed record SyncGroupSettingsPutResult
{
    /// <summary>The keys not taken; absent or null reads as empty, always written.</summary>
    [JsonPropertyName("ignored")]
    [JsonConverter(typeof(NullAsEmptyListConverter<string>))]
    public IReadOnlyList<string> Ignored { get; init => field = value ?? []; } = [];
}

/// <summary>api.SyncSettingsChangedNotification (notify.syncSettingsChanged): the keys another instance changed here.</summary>
public sealed record SyncSettingsChangedNotification
{
    /// <summary>The keys; absent or null reads as empty, always written.</summary>
    [JsonPropertyName("keys")]
    [JsonConverter(typeof(NullAsEmptyListConverter<string>))]
    public IReadOnlyList<string> Keys { get; init => field = value ?? []; } = [];
}

/// <summary>
/// The values of the settings document: a Go map the daemon may send as null
/// (nil), read as empty; always encodes as an object. Each value is cloned,
/// so it outlives the document it was read from.
/// </summary>
public sealed class SyncSettingValuesConverter : JsonConverter<IReadOnlyDictionary<string, JsonElement>>
{
    /// <inheritdoc/>
    public override bool HandleNull => true;

    /// <inheritdoc/>
    public override IReadOnlyDictionary<string, JsonElement> Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
    {
        if (reader.TokenType == JsonTokenType.Null)
        {
            return SyncGroupSettings.Empty;
        }
        if (reader.TokenType != JsonTokenType.StartObject)
        {
            throw new JsonException($"expected an object, not {reader.TokenType}");
        }
        var values = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        while (reader.Read() && reader.TokenType != JsonTokenType.EndObject)
        {
            if (reader.TokenType != JsonTokenType.PropertyName)
            {
                throw new JsonException($"expected a key, not {reader.TokenType}");
            }
            var key = reader.GetString() ?? "";
            if (!reader.Read())
            {
                throw new JsonException("a key without a value");
            }
            values[key] = JsonElement.ParseValue(ref reader).Clone();
        }
        return values;
    }

    /// <inheritdoc/>
    public override void Write(Utf8JsonWriter writer, IReadOnlyDictionary<string, JsonElement> value, JsonSerializerOptions options)
    {
        ArgumentNullException.ThrowIfNull(writer);
        writer.WriteStartObject();
        foreach (var (key, element) in value ?? SyncGroupSettings.Empty)
        {
            writer.WritePropertyName(key);
            element.WriteTo(writer);
        }
        writer.WriteEndObject();
    }
}

/// <summary>Owns the JSON values of the settings document.</summary>
internal static class SyncGroupSettings
{
    public static readonly IReadOnlyDictionary<string, JsonElement> Empty = new Dictionary<string, JsonElement>(StringComparer.Ordinal);

    // A copy whose elements outlive the document they came from.
    public static IReadOnlyDictionary<string, JsonElement> Own(IReadOnlyDictionary<string, JsonElement>? values) =>
        values is null or { Count: 0 }
            ? Empty
            : values.ToDictionary(kv => kv.Key, kv => kv.Value.Clone(), StringComparer.Ordinal);
}
