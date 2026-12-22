// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/settingsync/settingsync.go (Values, Syncer, Same,
// Debounce); Swift: none yet (the Go reference came first).
//
// Keeps the client's preferences in step with the daemon's settings
// document (docs/api.md §4.25, Settings; the design is
// docs/plans/instance-sync.md §4): the shared keys of the gschema that every
// computer of the user should have alike.
//
// The client has no table of its own: it sends what it holds of the keys
// syncGroup.settingsGet names in shared, and the daemon decides what is
// shared and how. At start the document comes first: its values are
// written to the client's store (the daemon holds the newest state, also of
// the time the client did not run), then every shared key the client holds
// is put (a value the daemon already has changes nothing). A change by the
// user is put Debounce after the last one, keys of a burst together;
// notify.syncSettingsChanged reads the document again and writes the keys
// it names. What a write of this class makes the store report is never put
// back (the value is the one the daemon holds), so two instances never echo
// a value between them.
//
// A daemon without the methods (methodNotFound) leaves the client as it is,
// without a word. Go's generation counter drops a reply that a later Start
// or Stop overtook; the debounce waits on the TimeProvider.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Malachi.Core.Api;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.Text;
using Malachi.Core.Transport;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace Malachi.Core.Settings;

/// <summary>
/// settingsync.Values: the client's store of preferences by the gschema's key
/// names, a value as JSON in the daemon's words (a bool, an integer, a
/// string — an enum's nick —, a list of strings).
/// </summary>
public interface ISyncValues
{
    /// <summary>A key's value; false for a key the client does not hold.</summary>
    bool TryGet(string key, out JsonElement value);

    /// <summary>Writes a key's value; false when the client does not take it (a key it does not hold, a value of the wrong type or range).</summary>
    bool TrySet(string key, JsonElement value);

    /// <summary>Calls <paramref name="changed"/> with a key whose value changed, by the user or by <see cref="TrySet"/>, on the UI thread; disposing ends it.</summary>
    IDisposable Watch(Action<string> changed);
}

/// <summary>settingsync.Syncer: keeps one store in step with the daemon.</summary>
/// <remarks>Create it, and call it, on the UI thread. Nothing runs before <see cref="Start"/>. No value is ever logged.</remarks>
public sealed partial class SettingSyncer : IDisposable
{
    /// <summary>How long a change waits for the next before it is put (Go Debounce).</summary>
    public static readonly TimeSpan Debounce = TimeSpan.FromMilliseconds(300);

    private readonly ControllerScope scope;
    private readonly RpcClient client;
    private readonly ISyncValues values;
    private readonly TimeProvider time;
    private readonly ILogger logger;

    private int gen;
    private IDisposable? watching;
    private bool stopped;
    private bool starting;
    private bool started;
    private List<string> refetch = [];
    private HashSet<string> early = new(StringComparer.Ordinal);
    private HashSet<string>? shared;
    private Dictionary<string, JsonElement> known = new(StringComparer.Ordinal);
    private readonly HashSet<string> pending = new(StringComparer.Ordinal);
    private CancellationTokenSource? timer;
    private bool putting;
    private bool again;
    private bool supported = true;

    /// <summary>The syncer of <paramref name="values"/> over <paramref name="client"/> (Go New).</summary>
    /// <param name="client">The daemon.</param>
    /// <param name="values">The client's store.</param>
    /// <param name="time">The debounce's clock; the system's when null.</param>
    /// <param name="logger">Gets the keys the client could not take, never a value.</param>
    /// <param name="pending">Counts the background work; one of its own when null.</param>
    public SettingSyncer(RpcClient client, ISyncValues values, TimeProvider? time = null, ILogger<SettingSyncer>? logger = null, PendingWork? pending = null)
    {
        ArgumentNullException.ThrowIfNull(client);
        ArgumentNullException.ThrowIfNull(values);
        this.client = client;
        this.values = values;
        this.time = time ?? TimeProvider.System;
        this.logger = (ILogger?)logger ?? NullLogger.Instance;
        scope = new ControllerScope(pending);
    }

    /// <summary>The document is read and changes are put.</summary>
    public bool Active => started && !stopped;

    /// <summary>Reads the document and puts the client's values; again after the connection to the daemon came back (another daemon may hold others).</summary>
    public void Start()
    {
        scope.VerifyAccess();
        if (stopped)
        {
            return;
        }
        watching ??= values.Watch(Local);
        gen++;
        CancelTimer();
        (starting, started, putting, again) = (true, false, false, false);
        supported = true;
        refetch = [];
        early = new(StringComparer.Ordinal);
        pending.Clear();
        var my = gen;
        Call(my, API.SyncGroupSettingsGet, new EmptyParams(), outcome =>
        {
            starting = false;
            if (!outcome.TryGetValue(out var res, out var error))
            {
                Failed(error);
                return;
            }
            Begin(my, res);
        });
    }

    /// <summary>Ends it: no answer is taken and no change is put any more.</summary>
    public void Stop()
    {
        if (stopped)
        {
            return;
        }
        stopped = true;
        gen++;
        CancelTimer();
        watching?.Dispose();
        watching = null;
        scope.Close();
    }

    /// <inheritdoc/>
    public void Dispose() => Stop();

    /// <summary>Takes notify.syncSettingsChanged: reads the keys another instance changed and writes them to the store.</summary>
    public void Changed(IReadOnlyList<string> keys)
    {
        ArgumentNullException.ThrowIfNull(keys);
        if (stopped || !supported || keys.Count == 0)
        {
            return;
        }
        if (starting)
        {
            refetch.AddRange(keys);
            return;
        }
        if (!started)
        {
            return;
        }
        Fetch(keys);
    }

    private void Fetch(IReadOnlyList<string> keys)
    {
        var my = gen;
        Call(my, API.SyncGroupSettingsGet, new EmptyParams(), outcome =>
        {
            if (!outcome.TryGetValue(out var res, out var error))
            {
                Failed(error);
                return;
            }
            TakeShared(res.Shared);
            foreach (var k in keys.Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal))
            {
                if (!res.Values.TryGetValue(k, out var v) || shared?.Contains(k) != true)
                {
                    continue;
                }
                known[k] = v;
                if (pending.Contains(k))
                {
                    // Changed here meanwhile: this computer's newer value goes
                    // out (the daemon makes a conflict of it if need be).
                    continue;
                }
                Apply(k, v);
            }
        });
    }

    // The document at start: its values into the store, then every shared
    // key the client holds to the daemon.
    private void Begin(int my, SyncGroupSettingsGetResult res)
    {
        TakeShared(res.Shared);
        known = new(StringComparer.Ordinal);
        var refused = new HashSet<string>(StringComparer.Ordinal);
        var keys = SharedKeys();
        foreach (var k in keys)
        {
            if (!res.Values.TryGetValue(k, out var v))
            {
                continue;
            }
            known[k] = v;
            if (early.Contains(k))
            {
                continue;
            }
            if (!Apply(k, v))
            {
                refused.Add(k);
            }
        }
        started = true;
        early = new(StringComparer.Ordinal);
        var put = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        foreach (var k in keys)
        {
            if (!refused.Contains(k) && values.TryGet(k, out var v))
            {
                put[k] = v;
            }
        }
        var later = refetch;
        refetch = [];
        Put(my, put, () =>
        {
            if (later.Count > 0)
            {
                Fetch(later);
            }
        });
    }

    private List<string> SharedKeys() => shared is null ? [] : [.. shared.Order(StringComparer.Ordinal)];

    // Writes the daemon's value of k unless the store holds it already;
    // false when the store holds k and could not take the value.
    private bool Apply(string k, JsonElement v)
    {
        if (!values.TryGet(k, out var cur) || Same(cur, v))
        {
            return true;
        }
        values.TrySet(k, v);
        if (values.TryGet(k, out var now) && !Same(now, v))
        {
            LogRefused(logger, k);
            return false;
        }
        return true;
    }

    private void TakeShared(IReadOnlyList<string>? keys)
    {
        if (keys is null && shared is not null)
        {
            return;
        }
        shared = new HashSet<string>(keys ?? [], StringComparer.Ordinal);
    }

    // The store's report of a changed key.
    private void Local(string key)
    {
        if (stopped || !supported)
        {
            return;
        }
        if (starting)
        {
            early.Add(key);
            return;
        }
        if (!started || shared?.Contains(key) != true || !values.TryGet(key, out var v))
        {
            return;
        }
        if (known.TryGetValue(key, out var held) && Same(v, held))
        {
            // A value the daemon holds: a write of this class, or the
            // user's change taken back.
            pending.Remove(key);
            return;
        }
        pending.Add(key);
        CancelTimer();
        var my = gen;
        var stop = CancellationTokenSource.CreateLinkedTokenSource(scope.Lifetime);
        timer = stop;
        var delay = Task.Delay(Debounce, time, stop.Token);
        scope.RunDetached(async _ =>
        {
            try
            {
                await delay;
            }
            catch (OperationCanceledException)
            {
                return;
            }
            if (my == gen && timer == stop)
            {
                timer = null;
                stop.Dispose();
                Flush();
            }
        });
    }

    // Puts what changed here.
    private void Flush()
    {
        if (stopped || !started || pending.Count == 0)
        {
            return;
        }
        if (putting)
        {
            again = true;
            return;
        }
        var put = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        foreach (var k in pending.Order(StringComparer.Ordinal))
        {
            if (!values.TryGet(k, out var v) || (known.TryGetValue(k, out var held) && Same(v, held)))
            {
                continue;
            }
            put[k] = v;
        }
        pending.Clear();
        Put(gen, put, null);
    }

    // Sends values (none: nothing) and notes what the daemon took.
    private void Put(int my, Dictionary<string, JsonElement> put, Action? then)
    {
        if (put.Count == 0)
        {
            then?.Invoke();
            return;
        }
        putting = true;
        Call(my, API.SyncGroupSettingsPut, new SyncGroupSettingsPutParams { Values = put }, outcome =>
        {
            putting = false;
            if (!outcome.TryGetValue(out var res, out var error))
            {
                Failed(error);
            }
            else
            {
                foreach (var (k, v) in put)
                {
                    if (!res.Ignored.Contains(k))
                    {
                        known[k] = v;
                    }
                }
                if (res.Ignored.Count > 0)
                {
                    if (logger.IsEnabled(LogLevel.Information))
                    {
                        var keys = string.Join(", ", res.Ignored.Select(k => k.Length > 64 ? k[..64] : k));
                        LogIgnored(logger, keys);
                    }
                }
            }
            then?.Invoke();
            if (again)
            {
                again = false;
                Flush();
            }
        });
    }

    // A daemon without the methods ends it quietly; any other failure waits
    // for the next Start (the connection back) or change.
    private void Failed(Exception? error)
    {
        if (RpcErrorText.DaemonError(error) is { } e && e.Code.Value == ErrorCode.MethodNotFound)
        {
            supported = false;
            started = false;
            CancelTimer();
            return;
        }
        LogFailed(logger, RpcErrorText.DaemonError(error)?.Code.Value ?? 0);
    }

    private void CancelTimer()
    {
        if (timer is { } t)
        {
            timer = null;
            t.Cancel();
            t.Dispose();
        }
    }

    // Go call: the method in the background, done on the UI thread unless
    // Start or Stop came since.
    private void Call<TParams, TResult>(int my, RpcMethod<TParams, TResult> method, TParams parameters, Action<Outcome<TResult>> done)
    {
        if (scope.IsClosed)
        {
            return;
        }
        scope.Perform(client, method, parameters, outcome =>
        {
            if (my != gen || stopped)
            {
                return;
            }
            done(outcome);
        });
    }

    /// <summary>
    /// settingsync.Same: whether two values are the same setting: equal JSON,
    /// lists of strings as sets (the daemon keeps them sorted, a client in its
    /// own order), null as an empty list.
    /// </summary>
    public static bool Same(JsonElement a, JsonElement b)
    {
        if (StringSet(a) is { } xs && StringSet(b) is { } ys)
        {
            return xs.SequenceEqual(ys, StringComparer.Ordinal);
        }
        return DeepEqual(a, b);
    }

    // A list of strings (or null) sorted without duplicates; null otherwise.
    private static List<string>? StringSet(JsonElement v)
    {
        if (v.ValueKind == JsonValueKind.Null)
        {
            return [];
        }
        if (v.ValueKind != JsonValueKind.Array)
        {
            return null;
        }
        var set = new SortedSet<string>(StringComparer.Ordinal);
        foreach (var e in v.EnumerateArray())
        {
            if (e.ValueKind != JsonValueKind.String)
            {
                return null;
            }
            set.Add(e.GetString()!);
        }
        return [.. set];
    }

    // reflect.DeepEqual of two values json.Unmarshal made: numbers as
    // float64, objects as maps.
    private static bool DeepEqual(JsonElement a, JsonElement b)
    {
        if (a.ValueKind != b.ValueKind)
        {
            return false;
        }
        switch (a.ValueKind)
        {
            case JsonValueKind.Number:
                return a.TryGetDouble(out var x) && b.TryGetDouble(out var y) && x.Equals(y);
            case JsonValueKind.String:
                return string.Equals(a.GetString(), b.GetString(), StringComparison.Ordinal);
            case JsonValueKind.Array:
                if (a.GetArrayLength() != b.GetArrayLength())
                {
                    return false;
                }
                using (var ea = a.EnumerateArray().GetEnumerator())
                using (var eb = b.EnumerateArray().GetEnumerator())
                {
                    while (ea.MoveNext() && eb.MoveNext())
                    {
                        if (!DeepEqual(ea.Current, eb.Current))
                        {
                            return false;
                        }
                    }
                }
                return true;
            case JsonValueKind.Object:
                var am = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
                foreach (var p in a.EnumerateObject())
                {
                    am[p.Name] = p.Value;
                }
                var bm = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
                foreach (var p in b.EnumerateObject())
                {
                    bm[p.Name] = p.Value;
                }
                return am.Count == bm.Count && am.All(kv => bm.TryGetValue(kv.Key, out var w) && DeepEqual(kv.Value, w));
            default:
                return true; // true, false, null
        }
    }

    [LoggerMessage(Level = LogLevel.Information, Message = "settingsync: the client did not take a shared value of {Key}")]
    private static partial void LogRefused(ILogger logger, string key);

    [LoggerMessage(Level = LogLevel.Information, Message = "settingsync: the daemon did not take keys {Keys}")]
    private static partial void LogIgnored(ILogger logger, string keys);

    [LoggerMessage(Level = LogLevel.Information, Message = "settingsync: a call failed, code {Code}")]
    private static partial void LogFailed(ILogger logger, int code);
}
