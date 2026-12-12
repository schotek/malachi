// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The plural expression of a catalog's Plural-Forms header, as gettext
// evaluates it: C's ?:, ||, &&, ==, !=, <, >, <=, >=, +, -, *, /, %, !,
// parentheses, decimal numbers and the variable n, over unsigned integers.
// The macOS and Windows clients carry a table of rules per language instead
// (PluralRules); an evaluator needs no table, so a new language in po/ works
// without a change here.
//
// The expression comes from a file and is treated as hostile: its length,
// nesting and size are bounded, division by zero yields zero, and evaluation
// cannot loop.
#pragma once

#include <QList>
#include <QString>

#include <optional>

namespace malachi {

class PluralExpression {
public:
    static constexpr qsizetype MaxLength = 512;
    static constexpr int MaxDepth = 32;
    static constexpr int MaxNodes = 256;

    // Nothing for an expression that is empty, malformed or over the limits.
    static std::optional<PluralExpression> parse(const QString &text);
    // gettext's default without a header: every count but one is plural.
    static PluralExpression germanic();

    quint64 evaluate(quint64 n) const;

private:
    enum class Op { Number, N, Not, Mul, Div, Mod, Add, Sub, Lt, Gt, Le, Ge, Eq, Ne, And, Or, Cond };
    struct Node {
        Op op = Op::Number;
        quint64 value = 0;
        int a = -1, b = -1, c = -1;
    };
    friend class PluralParser;

    quint64 run(int node, quint64 n) const;

    QList<Node> m_nodes;
    int m_root = -1;
};

} // namespace malachi
