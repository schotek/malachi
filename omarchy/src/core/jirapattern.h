// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jira/settings.go PatternError, through its Swift
// counterpart macos/Sources/MalachiCore/Jira/JiraPattern.swift: whether a
// pattern of the "Hidden Lines" list is a regular expression of the daemon,
// and if not, why.
//
// The daemon's expressions are RE2 (Go's regexp), and the Go client simply
// asks regexp.Compile. Nothing on this side speaks RE2 (QRegularExpression
// is PCRE2: it takes look-around and back-references, which RE2 refuses,
// and refuses some of what RE2 takes), so this follows the parser of Go's
// regexp/syntax (parse.go, flags syntax.Perl) as far as it decides whether
// a pattern is valid, and answers with the same reasons in the same words.
// Nothing is matched here; the pattern is only read.
//
// The daemon checks every pattern again when the account is saved, so this
// is immediate feedback, as the other checks of the page. Where this
// reading is more lenient than regexp/syntax, the daemon's answer is what
// the user gets on Save:
//
//   - A Unicode class is looked up by its name without regard to case,
//     spaces, hyphens and underscores, in the tables of Unicode 15 with the
//     long names of the categories ("\p{Letter}").
//   - regexp/syntax refuses an expression that is too large or nests too
//     deep by what it happened to allocate while parsing; here the
//     expression itself is measured. For a pattern as long as an entry may
//     be (512 bytes) both agree on whether it is valid; for a pattern with
//     repetitions out of bounds they may name different reasons of the two
//     ("expression too large", "invalid repeat count").
#pragma once

#include <QString>

namespace malachi {
namespace jirasettings {

// jira.PatternError: why `pattern` is not a regular expression of the
// daemon (RE2), the reason in the words of Go's regexp/syntax ("missing
// closing )"), technical English; empty for a valid pattern.
QString patternError(const QString &pattern);

} // namespace jirasettings
} // namespace malachi
