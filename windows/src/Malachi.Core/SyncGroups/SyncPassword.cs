// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/syncctl/strength.go (Strength, PasswordStrength,
// PasswordBits, commonParts, StrengthText).
//
// How hard a new sync password is to guess, for the meter under the
// field. Anyone who has the storage's group.json can try passwords
// offline, each try costing one Argon2id run; the meter steers the user to
// a long password or a phrase of several words. Nothing here keeps or logs
// the password.

using System;
using System.Collections.Generic;
using System.Text;
using Malachi.Core.Api;
using Malachi.Core.I18n;

namespace Malachi.Core.SyncGroups;

/// <summary>syncctl.Strength: the meter's level.</summary>
public enum SyncPasswordStrength
{
    /// <summary>Nothing typed.</summary>
    None,

    /// <summary>Too short, or easy to guess.</summary>
    Weak,

    /// <summary>Allowed, but a longer one is better.</summary>
    Fair,

    /// <summary>Fine.</summary>
    Good,

    /// <summary>Very good.</summary>
    Strong,
}

/// <summary>syncctl's password rules.</summary>
public static class SyncPassword
{
    // Bits under which a password is weak, fair, good; at least the last
    // is strong. A password under the minimum length is always weak.
    private const double FairBits = 50;
    private const double GoodBits = 65;
    private const double StrongBits = 85;

    // Pieces guessers try first (Go commonParts).
    private static readonly string[] CommonParts =
        ["password", "heslo", "qwerty", "qwertz", "asdf", "letmein", "malachi", "admin", "welcome", "1234", "0000", "1111"];

    /// <summary>utf8.RuneCountInString: the characters of a password as the daemon counts them.</summary>
    public static int Runes(string s)
    {
        ArgumentNullException.ThrowIfNull(s);
        var n = 0;
        foreach (var _ in s.EnumerateRunes())
        {
            n++;
        }
        return n;
    }

    /// <summary>
    /// syncctl.PasswordStrength: rates a new password. An estimate, not a
    /// measure (<see cref="Bits"/>).
    /// </summary>
    public static SyncPasswordStrength Strength(string password)
    {
        ArgumentNullException.ThrowIfNull(password);
        if (password.Length == 0)
        {
            return SyncPasswordStrength.None;
        }
        var bits = Bits(password);
        if (Runes(password) < API.Limits.MinSyncGroupPasswordRunes || bits < FairBits)
        {
            return SyncPasswordStrength.Weak;
        }
        if (bits < GoodBits)
        {
            return SyncPasswordStrength.Fair;
        }
        return bits < StrongBits ? SyncPasswordStrength.Good : SyncPasswordStrength.Strong;
    }

    /// <summary>
    /// syncctl.PasswordBits: the bits of a password drawn at random from the
    /// classes of characters it uses, lowered for repeats, runs of
    /// neighbouring characters and words guessers try first.
    /// </summary>
    public static double Bits(string password)
    {
        ArgumentNullException.ThrowIfNull(password);
        bool lower = false, upper = false, digit = false, space = false, symbol = false, other = false;
        var runes = new List<Rune>();
        foreach (var r in password.EnumerateRunes())
        {
            runes.Add(r);
            var v = r.Value;
            if (v >= 'a' && v <= 'z')
            {
                lower = true;
            }
            else if (v >= 'A' && v <= 'Z')
            {
                upper = true;
            }
            else if (v >= '0' && v <= '9')
            {
                digit = true;
            }
            else if (v == ' ')
            {
                space = true;
            }
            else if (v < 0x80)
            {
                symbol = true;
            }
            else if (Rune.IsLetter(r))
            {
                // a letter with a diacritic is one of a few dozen more, not
                // of thousands
                lower = true;
                other = true;
            }
            else
            {
                symbol = true;
            }
        }
        var pool = 0.0;
        pool += lower ? 26 : 0;
        pool += upper ? 26 : 0;
        pool += digit ? 10 : 0;
        pool += space ? 1 : 0;
        pool += symbol ? 33 : 0;
        pool += other ? 30 : 0;
        if (pool < 2)
        {
            pool = 2;
        }
        var log = Math.Log2(pool);
        // Each character counts fully only when it is neither the one
        // before (aaaa), nor the next or previous one of a run (abcd, 4321),
        // nor a character used three times already.
        var seen = new Dictionary<int, int>();
        var weight = 0.0;
        for (var i = 0; i < runes.Count; i++)
        {
            var lr = Rune.ToLowerInvariant(runes[i]).Value;
            seen[lr] = seen.GetValueOrDefault(lr) + 1;
            var w = 1.0;
            var prev = i > 0 ? Rune.ToLowerInvariant(runes[i - 1]).Value : -2;
            if (i > 0 && prev == lr)
            {
                w = 0.1;
            }
            else if (i > 0 && (prev + 1 == lr || prev - 1 == lr))
            {
                w = 0.25;
            }
            else if (seen[lr] > 3)
            {
                w = 0.5;
            }
            weight += w;
        }
        var bits = weight * log;
        // Words a password is often made of are guessed whole.
        var low = password.ToLowerInvariant();
        foreach (var part in CommonParts)
        {
            bits -= Count(low, part) * part.Length * log * 0.75;
        }
        return Math.Max(bits, 0);
    }

    /// <summary>syncctl.StrengthText: the meter's line ("" for none); weak adds how to do better.</summary>
    public static string StrengthText(SyncPasswordStrength strength) => strength switch
    {
        // TRANSLATORS: the strength meter under a new sync password.
        SyncPasswordStrength.Weak => L10n.T("Weak: use a longer password or a phrase of several words."),
        // TRANSLATORS: the strength meter under a new sync password.
        SyncPasswordStrength.Fair => L10n.T("Fair: a longer password would be safer."),
        // TRANSLATORS: the strength meter under a new sync password.
        SyncPasswordStrength.Good => L10n.C("password strength", "Good"),
        // TRANSLATORS: the strength meter under a new sync password.
        SyncPasswordStrength.Strong => L10n.C("password strength", "Strong"),
        _ => "",
    };

    // strings.Count: the non-overlapping places of part in s.
    private static int Count(string s, string part)
    {
        var n = 0;
        for (var i = s.IndexOf(part, StringComparison.Ordinal); i >= 0; i = s.IndexOf(part, i + part.Length, StringComparison.Ordinal))
        {
            n++;
        }
        return n;
    }
}
