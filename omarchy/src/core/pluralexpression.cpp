// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/pluralexpression.h"

namespace malachi {

// A recursive-descent parser. Every recursion passes through enter(), which
// bounds the depth; every node passes through add(), which bounds the size.
class PluralParser {
public:
    explicit PluralParser(QStringView text) : m_text(text) {}

    bool parse(PluralExpression *out) {
        const int root = conditional();
        skip();
        if (m_failed || root < 0 || m_at != m_text.size())
            return false;
        out->m_nodes = m_nodes;
        out->m_root = root;
        return true;
    }

private:
    using Op = PluralExpression::Op;
    using Node = PluralExpression::Node;

    void skip() {
        while (m_at < m_text.size() && m_text[m_at].isSpace())
            ++m_at;
    }

    bool eat(QLatin1StringView token) {
        skip();
        if (!m_text.mid(m_at).startsWith(token))
            return false;
        m_at += token.size();
        return true;
    }

    // One character, when it is not the start of a two-character operator.
    bool eatOne(char16_t c, QLatin1StringView notBefore) {
        skip();
        if (m_at >= m_text.size() || m_text[m_at] != c)
            return false;
        if (m_at + 1 < m_text.size() && notBefore.contains(m_text[m_at + 1]))
            return false;
        ++m_at;
        return true;
    }

    int fail() {
        m_failed = true;
        return -1;
    }

    int add(Op op, int a = -1, int b = -1, int c = -1, quint64 value = 0) {
        if (m_failed || m_nodes.size() >= PluralExpression::MaxNodes)
            return fail();
        Node node;
        node.op = op;
        node.a = a;
        node.b = b;
        node.c = c;
        node.value = value;
        m_nodes.append(node);
        return int(m_nodes.size()) - 1;
    }

    bool enter() {
        if (++m_depth > PluralExpression::MaxDepth)
            m_failed = true;
        return !m_failed;
    }

    int conditional() {
        if (!enter())
            return -1;
        int node = logicalOr();
        if (!m_failed && eat(QLatin1StringView("?"))) {
            const int yes = conditional();
            if (m_failed || !eat(QLatin1StringView(":")))
                return fail();
            const int no = conditional();
            node = add(Op::Cond, node, yes, no);
        }
        --m_depth;
        return m_failed ? -1 : node;
    }

    int logicalOr() {
        int node = logicalAnd();
        while (!m_failed && eat(QLatin1StringView("||")))
            node = add(Op::Or, node, logicalAnd());
        return node;
    }

    int logicalAnd() {
        int node = equality();
        while (!m_failed && eat(QLatin1StringView("&&")))
            node = add(Op::And, node, equality());
        return node;
    }

    int equality() {
        int node = relational();
        while (!m_failed) {
            if (eat(QLatin1StringView("==")))
                node = add(Op::Eq, node, relational());
            else if (eat(QLatin1StringView("!=")))
                node = add(Op::Ne, node, relational());
            else
                break;
        }
        return node;
    }

    int relational() {
        int node = additive();
        while (!m_failed) {
            if (eat(QLatin1StringView("<=")))
                node = add(Op::Le, node, additive());
            else if (eat(QLatin1StringView(">=")))
                node = add(Op::Ge, node, additive());
            else if (eat(QLatin1StringView("<")))
                node = add(Op::Lt, node, additive());
            else if (eat(QLatin1StringView(">")))
                node = add(Op::Gt, node, additive());
            else
                break;
        }
        return node;
    }

    int additive() {
        int node = multiplicative();
        while (!m_failed) {
            if (eat(QLatin1StringView("+")))
                node = add(Op::Add, node, multiplicative());
            else if (eat(QLatin1StringView("-")))
                node = add(Op::Sub, node, multiplicative());
            else
                break;
        }
        return node;
    }

    int multiplicative() {
        int node = unary();
        while (!m_failed) {
            if (eat(QLatin1StringView("*")))
                node = add(Op::Mul, node, unary());
            else if (eat(QLatin1StringView("/")))
                node = add(Op::Div, node, unary());
            else if (eat(QLatin1StringView("%")))
                node = add(Op::Mod, node, unary());
            else
                break;
        }
        return node;
    }

    int unary() {
        if (eatOne(u'!', QLatin1StringView("="))) {
            if (!enter())
                return -1;
            const int node = add(Op::Not, unary());
            --m_depth;
            return node;
        }
        return primary();
    }

    int primary() {
        skip();
        if (m_failed || m_at >= m_text.size())
            return fail();
        const QChar c = m_text[m_at];
        if (c == u'(') {
            ++m_at;
            const int node = conditional();
            if (m_failed || !eat(QLatin1StringView(")")))
                return fail();
            return node;
        }
        if (c == u'n') {
            ++m_at;
            // "n" alone is the variable; "nn" or "n1" is nothing.
            if (m_at < m_text.size() && (m_text[m_at].isLetterOrNumber() || m_text[m_at] == u'_'))
                return fail();
            return add(Op::N);
        }
        if (c >= u'0' && c <= u'9') {
            quint64 value = 0;
            int digits = 0;
            while (m_at < m_text.size() && m_text[m_at] >= u'0' && m_text[m_at] <= u'9') {
                if (++digits > 18)
                    return fail();
                value = value * 10 + (m_text[m_at++].unicode() - u'0');
            }
            if (m_at < m_text.size() && (m_text[m_at].isLetter() || m_text[m_at] == u'_'))
                return fail();
            return add(Op::Number, -1, -1, -1, value);
        }
        return fail();
    }

    QStringView m_text;
    qsizetype m_at = 0;
    int m_depth = 0;
    bool m_failed = false;
    QList<Node> m_nodes;
};

std::optional<PluralExpression> PluralExpression::parse(const QString &text) {
    if (text.isEmpty() || text.size() > MaxLength)
        return std::nullopt;
    PluralExpression expression;
    PluralParser parser{QStringView(text)};
    if (!parser.parse(&expression))
        return std::nullopt;
    return expression;
}

PluralExpression PluralExpression::germanic() {
    return *parse(QStringLiteral("n != 1"));
}

quint64 PluralExpression::evaluate(quint64 n) const {
    return m_root < 0 ? 0 : run(m_root, n);
}

// The tree is at most MaxNodes deep and a child always has a lower index
// than its parent, so this ends.
quint64 PluralExpression::run(int index, quint64 n) const {
    const Node &node = m_nodes.at(index);
    switch (node.op) {
    case Op::Number: return node.value;
    case Op::N: return n;
    case Op::Not: return run(node.a, n) == 0 ? 1 : 0;
    case Op::And: return run(node.a, n) != 0 && run(node.b, n) != 0 ? 1 : 0;
    case Op::Or: return run(node.a, n) != 0 || run(node.b, n) != 0 ? 1 : 0;
    case Op::Cond: return run(node.a, n) != 0 ? run(node.b, n) : run(node.c, n);
    default: break;
    }
    const quint64 a = run(node.a, n), b = run(node.b, n);
    switch (node.op) {
    case Op::Mul: return a * b;
    case Op::Div: return b == 0 ? 0 : a / b;
    case Op::Mod: return b == 0 ? 0 : a % b;
    case Op::Add: return a + b;
    case Op::Sub: return a - b;
    case Op::Lt: return a < b;
    case Op::Gt: return a > b;
    case Op::Le: return a <= b;
    case Op::Ge: return a >= b;
    case Op::Eq: return a == b;
    case Op::Ne: return a != b;
    default: return 0;
    }
}

} // namespace malachi
