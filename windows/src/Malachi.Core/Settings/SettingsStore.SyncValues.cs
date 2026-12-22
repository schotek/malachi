// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/settings/values.go (Keys, Value, SetValue,
// SyncValues): the store as the settings document of the sync group sees it
// (ISyncValues), a value as JSON by its type in the gschema.
//
// Only the gschema's keys: ctrl-r, which only Windows has, is no key of the
// document. A value of another type, outside the gschema's range or not of
// its enum is refused and the key keeps its value, as GSettings'
// RangeCheck does in GTK.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;

namespace Malachi.Core.Settings;

public sealed partial class SettingsStore
{
    /// <summary>settings.Keys: the gschema's keys the store holds, sorted (ctrl-r is Windows' own).</summary>
    public static IReadOnlyList<string> SyncKeys => SyncKeyList.All;

    /// <summary>settings.Store.SyncValues: the store as <see cref="SettingSyncer"/> sees it.</summary>
    public ISyncValues SyncValues() => new SyncValuesOf(this);

    /// <summary>settings.Store.Value: a key's value as JSON by its type in the gschema; false for a key the document does not know.</summary>
    public bool TryGetValue(string name, out JsonElement value)
    {
        value = default;
        if (!ByName.TryGetValue(name, out var key) || Info(key) is not { WindowsOnly: false } info)
        {
            return false;
        }
        using var buffer = new MemoryStream();
        using (var w = new Utf8JsonWriter(buffer))
        {
            switch (info.Type)
            {
                case "b":
                    w.WriteBooleanValue(GetBoolean(key));
                    break;
                case "i":
                    w.WriteNumberValue(GetInt32(key));
                    break;
                case "s":
                    w.WriteStringValue(GetString(key));
                    break;
                case "as":
                    w.WriteStartArray();
                    foreach (var s in GetStringList(key))
                    {
                        w.WriteStringValue(s);
                    }
                    w.WriteEndArray();
                    break;
                default:
                    return false;
            }
        }
        using var doc = JsonDocument.Parse(buffer.ToArray());
        value = doc.RootElement.Clone();
        return true;
    }

    /// <summary>
    /// settings.Store.SetValue: writes a key's value by its type in the
    /// gschema (a whole number for an integer key); a value of another type,
    /// outside the range or not of the enum is refused (false).
    /// </summary>
    public bool TrySetValue(string name, JsonElement value)
    {
        if (!ByName.TryGetValue(name, out var key) || Info(key) is not { WindowsOnly: false } info)
        {
            return false;
        }
        switch (info.Type)
        {
            case "b":
                if (value.ValueKind is not (JsonValueKind.True or JsonValueKind.False))
                {
                    return false;
                }
                SetBoolean(key, value.GetBoolean());
                return true;
            case "i":
                if (value.ValueKind != JsonValueKind.Number || !value.TryGetDouble(out var d)
                    || d != Math.Truncate(d) || d < int.MinValue || d > int.MaxValue)
                {
                    return false;
                }
                var n = (int)d;
                if ((info.Minimum is int min && n < min) || (info.Maximum is int max && n > max))
                {
                    return false;
                }
                SetInt32(key, n);
                return true;
            case "s":
                if (value.ValueKind != JsonValueKind.String)
                {
                    return false;
                }
                var str = value.GetString() ?? "";
                if (info.Choices.Count > 0 && !info.Choices.Contains(str, StringComparer.Ordinal))
                {
                    return false;
                }
                SetString(key, str);
                return true;
            case "as":
                if (value.ValueKind == JsonValueKind.Null)
                {
                    SetStringList(key, []);
                    return true;
                }
                if (value.ValueKind != JsonValueKind.Array || value.EnumerateArray().Any(e => e.ValueKind != JsonValueKind.String))
                {
                    return false;
                }
                SetStringList(key, [.. value.EnumerateArray().Select(e => e.GetString()!)]);
                return true;
            default:
                return false;
        }
    }

    // Made on first use: a static field of another part of the class is
    // initialised in no order the language promises.
    private static class SyncKeyList
    {
        public static readonly IReadOnlyList<string> All =
            [.. Schema.Where(k => !k.WindowsOnly).Select(k => k.Name).Order(StringComparer.Ordinal)];
    }

    // settings.syncValues.
    private sealed class SyncValuesOf(SettingsStore store) : ISyncValues
    {
        public bool TryGet(string key, out JsonElement value) => store.TryGetValue(key, out value);

        public bool TrySet(string key, JsonElement value) => store.TrySetValue(key, value);

        public IDisposable Watch(Action<string> changed)
        {
            ArgumentNullException.ThrowIfNull(changed);
            var tokens = new List<SettingsChangeToken>();
            foreach (var name in SyncKeys)
            {
                if (ByName.TryGetValue(name, out var key))
                {
                    tokens.Add(store.OnChange(key, () => changed(name)));
                }
            }
            return new Stop(tokens);
        }

        private sealed class Stop(List<SettingsChangeToken> tokens) : IDisposable
        {
            public void Dispose()
            {
                foreach (var t in tokens)
                {
                    t.Cancel();
                }
                tokens.Clear();
            }
        }
    }
}
