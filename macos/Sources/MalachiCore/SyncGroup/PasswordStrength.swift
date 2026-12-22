// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// syncctl's password meter (ui/internal/syncctl/strength.go): how hard a
// new sync password is to guess. Anyone who has the storage's group.json
// can try passwords offline, each try costing one Argon2id run; the meter
// steers the user to a long password or a phrase of several words.

import Foundation

extension SyncGroup {
    /// syncctl.Strength.
    public enum Strength: Int, Sendable, Comparable, CaseIterable {
        /// Nothing typed.
        case none
        /// Too short, or easy to guess.
        case weak
        /// Allowed, but a longer one is better.
        case fair
        case good
        case strong

        public static func < (a: Strength, b: Strength) -> Bool { a.rawValue < b.rawValue }
    }

    static let strengthFairBits = 50.0
    static let strengthGoodBits = 65.0
    static let strengthStrongBits = 85.0

    /// syncctl.PasswordStrength: an estimate, not a measure.
    public static func passwordStrength(_ pw: String) -> Strength {
        if pw.isEmpty { return .none }
        let bits = passwordBits(pw)
        if pw.unicodeScalars.count < API.Limits.minSyncGroupPasswordRunes || bits < strengthFairBits {
            return .weak
        }
        if bits < strengthGoodBits { return .fair }
        if bits < strengthStrongBits { return .good }
        return .strong
    }

    /// unicode.ToLower of one code point (the simple mapping; a scalar
    /// whose mapping is longer stays as it is).
    private static func lower(_ u: Unicode.Scalar) -> UInt32 {
        let m = u.properties.lowercaseMapping.unicodeScalars
        if m.count == 1, let first = m.first { return first.value }
        return u.value
    }

    private static func isLetter(_ u: Unicode.Scalar) -> Bool {
        switch u.properties.generalCategory {
        case .uppercaseLetter, .lowercaseLetter, .titlecaseLetter, .modifierLetter, .otherLetter: return true
        default: return false
        }
    }

    /// syncctl.PasswordBits: the bits of a password drawn at random from
    /// the classes of characters it uses, lowered for repeats, runs of
    /// neighbouring characters and the pieces guessers try first.
    public static func passwordBits(_ pw: String) -> Double {
        var lowerC = false, upper = false, digit = false, space = false, symbol = false, other = false
        let runes = Array(pw.unicodeScalars)
        for r in runes {
            let v = r.value
            switch v {
            case 0x61...0x7a: lowerC = true
            case 0x41...0x5a: upper = true
            case 0x30...0x39: digit = true
            case 0x20: space = true
            case ..<0x80: symbol = true
            default:
                if isLetter(r) {
                    // a letter with a diacritic is one of a few dozen more, not of thousands
                    lowerC = true
                    other = true
                } else {
                    symbol = true
                }
            }
        }
        var pool = 0.0
        for (on, size) in [(lowerC, 26.0), (upper, 26.0), (digit, 10.0), (space, 1.0), (symbol, 33.0), (other, 30.0)] where on {
            pool += size
        }
        if pool < 2 { pool = 2 }
        var seen: [UInt32: Int] = [:]
        var weight = 0.0
        for (i, r) in runes.enumerated() {
            let lr = Int64(lower(r))
            seen[UInt32(lr), default: 0] += 1
            var w = 1.0
            if i > 0 {
                let prev = Int64(lower(runes[i - 1]))
                if prev == lr {
                    w = 0.1
                } else if prev + 1 == lr || prev - 1 == lr {
                    w = 0.25
                } else if seen[UInt32(lr), default: 0] > 3 {
                    w = 0.5
                }
            } else if seen[UInt32(lr), default: 0] > 3 {
                w = 0.5
            }
            weight += w
        }
        let perChar = log2(pool)
        var bits = weight * perChar
        // Words a password is often made of are guessed whole.
        var low = String.UnicodeScalarView()
        for r in runes {
            low.append(Unicode.Scalar(lower(r)) ?? r)
        }
        let lowered = String(low)
        for w in commonParts {
            let count = lowered.components(separatedBy: w).count - 1
            bits -= Double(count * w.utf8.count) * perChar * 0.75
        }
        return max(bits, 0)
    }

    /// The pieces guessers try first.
    static let commonParts = ["password", "heslo", "qwerty", "qwertz", "asdf", "letmein", "malachi", "admin", "welcome", "1234", "0000", "1111"]

    /// syncctl.StrengthText: the meter's line ("" for none).
    public static func strengthText(_ s: Strength) -> String {
        switch s {
        case .none: return ""
        // TRANSLATORS: the strength meter under a new sync password.
        case .weak: return L10n.T("Weak: use a longer password or a phrase of several words.")
        case .fair: return L10n.T("Fair: a longer password would be safer.")
        case .good: return L10n.C("password strength", "Good")
        case .strong: return L10n.C("password strength", "Strong")
        }
    }
}
