// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package syncctl

import (
	"math"
	"strings"
	"unicode"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/pkg/api"
)

// Strength is how hard a new sync password is to guess, for the meter
// under the field. Anyone who has the storage's group.json can try
// passwords offline, each try costing one Argon2id run; the meter
// steers the user to a long password or a phrase of several words.
type Strength int

const (
	StrengthNone   Strength = iota // nothing typed
	StrengthWeak                   // too short, or easy to guess
	StrengthFair                   // allowed, but a longer one is better
	StrengthGood                   // fine
	StrengthStrong                 // very good
)

// Bits under which a password is weak, fair, good; at least the last is
// strong. A password under the minimum length is always weak.
const (
	strengthFairBits   = 50
	strengthGoodBits   = 65
	strengthStrongBits = 85
)

// PasswordStrength rates a new password. It is an estimate, not a
// measure: the bits of a password drawn at random from the classes of
// characters it uses, lowered for repeats, runs of neighbouring
// characters and a single class.
func PasswordStrength(pw string) Strength {
	if pw == "" {
		return StrengthNone
	}
	bits := PasswordBits(pw)
	switch {
	case utf8.RuneCountInString(pw) < api.MinSyncGroupPasswordRunes || bits < strengthFairBits:
		return StrengthWeak
	case bits < strengthGoodBits:
		return StrengthFair
	case bits < strengthStrongBits:
		return StrengthGood
	}
	return StrengthStrong
}

// PasswordBits is PasswordStrength's estimate in bits.
func PasswordBits(pw string) float64 {
	var lower, upper, digit, space, symbol, other bool
	runes := []rune(pw)
	for _, r := range runes {
		switch {
		case r >= 'a' && r <= 'z':
			lower = true
		case r >= 'A' && r <= 'Z':
			upper = true
		case r >= '0' && r <= '9':
			digit = true
		case r == ' ':
			space = true
		case r < 0x80:
			symbol = true
		case unicode.IsLetter(r):
			// a letter with a diacritic is one of a few dozen more, not
			// of thousands
			lower = true
			other = true
		default:
			symbol = true
		}
	}
	pool := 0.0
	for _, c := range []struct {
		on   bool
		size float64
	}{{lower, 26}, {upper, 26}, {digit, 10}, {space, 1}, {symbol, 33}, {other, 30}} {
		if c.on {
			pool += c.size
		}
	}
	if pool < 2 {
		pool = 2
	}
	// Each character counts fully only when it is neither the one before
	// (aaaa), nor the next or previous one of a run (abcd, 4321), nor a
	// character used three times already.
	seen := map[rune]int{}
	weight := 0.0
	for i, r := range runes {
		lr := unicode.ToLower(r)
		seen[lr]++
		w := 1.0
		switch {
		case i > 0 && unicode.ToLower(runes[i-1]) == lr:
			w = 0.1
		case i > 0 && (unicode.ToLower(runes[i-1])+1 == lr || unicode.ToLower(runes[i-1])-1 == lr):
			w = 0.25
		case seen[lr] > 3:
			w = 0.5
		}
		weight += w
	}
	bits := weight * math.Log2(pool)
	// Words a password is often made of are guessed whole.
	low := strings.ToLower(pw)
	for _, w := range commonParts {
		bits -= float64(strings.Count(low, w)*len(w)) * math.Log2(pool) * 0.75
	}
	return max(bits, 0)
}

// commonParts are pieces guessers try first.
var commonParts = []string{"password", "heslo", "qwerty", "qwertz", "asdf", "letmein", "malachi", "admin", "welcome", "1234", "0000", "1111"}

// StrengthText is the meter's line ("" for none); weak adds how to do
// better.
func StrengthText(s Strength, tr Translator) string {
	switch s {
	case StrengthWeak:
		// TRANSLATORS: the strength meter under a new sync password.
		return tr.T("Weak: use a longer password or a phrase of several words.")
	case StrengthFair:
		// TRANSLATORS: the strength meter under a new sync password.
		return tr.T("Fair: a longer password would be safer.")
	case StrengthGood:
		// TRANSLATORS: the strength meter under a new sync password.
		return tr.C("password strength", "Good")
	case StrengthStrong:
		// TRANSLATORS: the strength meter under a new sync password.
		return tr.C("password strength", "Strong")
	}
	return ""
}
