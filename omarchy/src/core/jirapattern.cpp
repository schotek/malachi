// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jira/settings.go PatternError through
// macos/Sources/MalachiCore/Jira/JiraPattern.swift (parse.go of Go's
// regexp/syntax as far as it decides validity).

#include "core/jirapattern.h"

#include <QByteArray>
#include <QSet>

#include <algorithm>
#include <memory>
#include <vector>

namespace malachi {
namespace jirasettings {

namespace {

// syntax.ErrorCode: why a pattern was refused, in the words of
// regexp/syntax.
enum class Problem {
    None,
    InternalError,
    InvalidCharRange,
    InvalidEscape,
    InvalidNamedCapture,
    InvalidPerlOp,
    InvalidRepeatOp,
    InvalidRepeatSize,
    MissingBracket,
    MissingParen,
    MissingRepeatArgument,
    TrailingBackslash,
    UnexpectedParen,
    NestingDepth,
    Large,
};

QString problemText(Problem p) {
    switch (p) {
    case Problem::None:
        return QString();
    case Problem::InternalError:
        return QStringLiteral("regexp/syntax: internal error");
    case Problem::InvalidCharRange:
        return QStringLiteral("invalid character class range");
    case Problem::InvalidEscape:
        return QStringLiteral("invalid escape sequence");
    case Problem::InvalidNamedCapture:
        return QStringLiteral("invalid named capture");
    case Problem::InvalidPerlOp:
        return QStringLiteral("invalid or unsupported Perl syntax");
    case Problem::InvalidRepeatOp:
        return QStringLiteral("invalid nested repetition operator");
    case Problem::InvalidRepeatSize:
        return QStringLiteral("invalid repeat count");
    case Problem::MissingBracket:
        return QStringLiteral("missing closing ]");
    case Problem::MissingParen:
        return QStringLiteral("missing closing )");
    case Problem::MissingRepeatArgument:
        return QStringLiteral("missing argument to repetition operator");
    case Problem::TrailingBackslash:
        return QStringLiteral("trailing backslash at end of expression");
    case Problem::UnexpectedParen:
        return QStringLiteral("unexpected )");
    case Problem::NestingDepth:
        return QStringLiteral("expression nests too deeply");
    case Problem::Large:
        return QStringLiteral("expression too large");
    }
    return QStringLiteral("regexp/syntax: internal error");
}

// What the parser keeps of a parsed piece: enough to tell what a
// repetition repeats, how large the compiled expression would be and how
// deep it nests.
struct Node {
    enum class Op {
        Single, // one character: a literal, a class, "." (parse.go isCharClass)
        Other,  // an anchor, a word boundary, the empty match
        Capture,
        Star,
        Plus,
        Quest,
        Repeat,
        Concat,
        Alternate,
        LeftParen, // the pseudo-operators of the stack: "(" and "|"
        VerticalBar,
    };

    Op op = Op::Other;
    std::vector<std::shared_ptr<Node>> subs;
    int min = 0; // of Repeat: the bounds, max -1 for none
    int max = 0;
    bool capturing = false; // of LeftParen
    // parse.go calcSize, calcHeight.
    qint64 size = 1;
    int height = 1;

    bool isPseudo() const { return op == Op::LeftParen || op == Op::VerticalBar; }
};

using NodePtr = std::shared_ptr<Node>;

NodePtr makeNode(Node::Op op, std::vector<NodePtr> subs = {}, int min = 0, int max = 0, bool capturing = false) {
    auto n = std::make_shared<Node>();
    n->op = op;
    n->subs = std::move(subs);
    n->min = min;
    n->max = max;
    n->capturing = capturing;
    qint64 sum = 0;
    int height = 0;
    for (const NodePtr &s : n->subs) {
        sum += s->size;
        height = std::max(height, s->height);
    }
    qint64 size = 1;
    switch (op) {
    case Node::Op::Capture:
    case Node::Op::Star:
        size = 2 + sum;
        break;
    case Node::Op::Plus:
    case Node::Op::Quest:
        size = 1 + sum;
        break;
    case Node::Op::Concat:
        size = sum;
        break;
    case Node::Op::Alternate:
        size = sum + std::max<qint64>(qint64(n->subs.size()) - 1, 0);
        break;
    case Node::Op::Repeat:
        if (max == -1)
            size = min == 0 ? 2 + sum : 1 + qint64(min) * sum;
        else
            size = qint64(max) * sum + (max - min);
        break;
    default:
        size = 1;
        break;
    }
    n->size = std::max<qint64>(1, size);
    n->height = 1 + height;
    return n;
}

struct Rune {
    quint32 value = 0;
    int size = 0;
};

// parse.go parser, reading the pattern's UTF-8 as Go does. Every step
// that can fail returns false with `problem` set.
class Parser {
public:
    explicit Parser(const QString &pattern) : m_s(pattern.toUtf8()) {}

    // syntax.Parse, for its error alone.
    Problem check() {
        if (!parse() && m_problem == Problem::None)
            m_problem = Problem::InternalError;
        return m_problem;
    }

private:
    // parse.go maxSize, maxHeight and the most a repetition repeats.
    static constexpr qint64 MaxSize = (qint64(128) << 20) / 40;
    static constexpr int MaxHeight = 1000;
    static constexpr int MaxRepeat = 1000;

    int count() const { return int(m_s.size()); }
    unsigned char at(int k) const { return static_cast<unsigned char>(m_s.at(k)); }

    bool fail(Problem p) {
        m_problem = p;
        return false;
    }

    bool parse() {
        bool lastRepeat = false;
        while (m_i < count()) {
            bool repeated = false;
            switch (at(m_i)) {
            case '(':
                if (m_i + 1 < count() && at(m_i + 1) == '?') {
                    // Flag changes and non-capturing groups.
                    if (!parsePerlFlags())
                        return false;
                } else {
                    if (!push(makeNode(Node::Op::LeftParen, {}, 0, 0, true)))
                        return false;
                    m_i += 1;
                }
                break;
            case '|':
                if (!parseVerticalBar())
                    return false;
                m_i += 1;
                break;
            case ')':
                if (!parseRightParen())
                    return false;
                m_i += 1;
                break;
            case '^':
            case '$':
                if (!push(makeNode(Node::Op::Other)))
                    return false;
                m_i += 1;
                break;
            case '.':
                if (!push(makeNode(Node::Op::Single)))
                    return false;
                m_i += 1;
                break;
            case '[':
                if (!parseClass())
                    return false;
                break;
            case '*':
            case '+':
            case '?': {
                const Node::Op op = at(m_i) == '*' ? Node::Op::Star : at(m_i) == '+' ? Node::Op::Plus : Node::Op::Quest;
                m_i += 1;
                if (!repeatTop(op, 0, 0, lastRepeat))
                    return false;
                repeated = true;
                break;
            }
            case '{': {
                int min = 0, max = 0, next = 0;
                if (!parseRepeat(m_i, &min, &max, &next)) {
                    // A repeat that cannot be parsed: "{" is a literal.
                    if (!push(makeNode(Node::Op::Single)))
                        return false;
                    m_i += 1;
                    break;
                }
                if (min < 0 || min > MaxRepeat || max > MaxRepeat || (max >= 0 && min > max))
                    return fail(Problem::InvalidRepeatSize);
                m_i = next;
                if (!repeatTop(Node::Op::Repeat, min, max, lastRepeat))
                    return false;
                repeated = true;
                break;
            }
            case '\\':
                if (!parseBackslash())
                    return false;
                break;
            default:
                m_i += runeAt(m_i).size;
                if (!push(makeNode(Node::Op::Single)))
                    return false;
                break;
            }
            lastRepeat = repeated;
        }

        if (!concat())
            return false;
        if (swapVerticalBar())
            m_stack.pop_back();
        if (!alternate())
            return false;
        if (m_stack.size() != 1)
            return fail(Problem::MissingParen);
        return true;
    }

    // --- Runes ---------------------------------------------------------------

    // utf8.DecodeRuneInString at `k`; past the end the replacement character
    // of size 0, as Go decodes the empty string. The bytes are a QString's,
    // so they are valid UTF-8.
    Rune runeAt(int k) const {
        if (k >= count())
            return {0xFFFD, 0};
        const unsigned char b = at(k);
        int size = 0;
        quint32 value = 0;
        if (b < 0x80)
            return {b, 1};
        if (b >= 0xC0 && b < 0xE0) {
            size = 2;
            value = b & 0x1F;
        } else if (b >= 0xE0 && b < 0xF0) {
            size = 3;
            value = b & 0x0F;
        } else if (b >= 0xF0 && b < 0xF8) {
            size = 4;
            value = b & 0x07;
        } else {
            return {0xFFFD, 1};
        }
        if (k + size > count())
            return {0xFFFD, 1};
        for (int j = 1; j < size; ++j)
            value = value << 6 | (at(k + j) & 0x3F);
        return {value, size};
    }

    // strings.Index of `needle` in the pattern from `from` on; -1 for none.
    int indexOf(const char *needle, int from) const {
        if (from > count())
            return -1;
        return int(m_s.indexOf(needle, from));
    }

    static bool isAlnum(quint32 c) {
        return (c >= 0x30 && c <= 0x39) || (c >= 0x41 && c <= 0x5A) || (c >= 0x61 && c <= 0x7A);
    }
    static bool isOctal(unsigned char b) { return b >= '0' && b <= '7'; }
    static bool isDigit(unsigned char b) { return b >= '0' && b <= '9'; }

    // parse.go unhex: -1 for a character that is no hexadecimal digit.
    static int unhex(quint32 c) {
        if (c >= 0x30 && c <= 0x39)
            return int(c) - 0x30;
        if (c >= 0x61 && c <= 0x66)
            return int(c) - 0x61 + 10;
        if (c >= 0x41 && c <= 0x46)
            return int(c) - 0x41 + 10;
        return -1;
    }

    // --- The stack -----------------------------------------------------------

    // parse.go push with checkLimits.
    bool push(const NodePtr &node) {
        if (!checkLimits(*node))
            return false;
        m_stack.push_back(node);
        return true;
    }

    bool checkLimits(const Node &node) {
        if (node.size > MaxSize)
            return fail(Problem::Large);
        if (node.height > MaxHeight)
            return fail(Problem::NestingDepth);
        return true;
    }

    // parse.go repeat: the top of the stack, repeated. The "?" of a
    // non-greedy operator goes with it.
    bool repeatTop(Node::Op op, int min, int max, bool lastRepeat) {
        if (m_i < count() && at(m_i) == '?')
            m_i += 1;
        if (lastRepeat) {
            // Perl does not stack repetition operators: a** is an error, and
            // a++ means something RE2 does not have.
            return fail(Problem::InvalidRepeatOp);
        }
        if (m_stack.empty() || m_stack.back()->isPseudo())
            return fail(Problem::MissingRepeatArgument);
        NodePtr node = makeNode(op, {m_stack.back()}, min, max);
        m_stack.back() = node;
        if (!checkLimits(*node))
            return false;
        if (op == Node::Op::Repeat && (min >= 2 || max >= 2) && !repeatIsValid(*node, MaxRepeat))
            return fail(Problem::InvalidRepeatSize);
        return true;
    }

    // parse.go repeatIsValid: the repetition with those inside it makes at
    // most `n` copies of the innermost piece.
    static bool repeatIsValid(const Node &node, int n) {
        if (node.op == Node::Op::Repeat) {
            int m = node.max;
            if (m == 0)
                return true;
            if (m < 0)
                m = node.min;
            if (m > n)
                return false;
            if (m > 0)
                n /= m;
        }
        for (const NodePtr &sub : node.subs) {
            if (!repeatIsValid(*sub, n))
                return false;
        }
        return true;
    }

    // The pieces above the topmost "(" or "|", taken off the stack.
    std::vector<NodePtr> popPieces() {
        size_t k = m_stack.size();
        while (k > 0 && !m_stack[k - 1]->isPseudo())
            --k;
        std::vector<NodePtr> subs(m_stack.begin() + qsizetype(k), m_stack.end());
        m_stack.erase(m_stack.begin() + qsizetype(k), m_stack.end());
        return subs;
    }

    // parse.go concat.
    bool concat() {
        std::vector<NodePtr> subs = popPieces();
        return push(subs.empty() ? makeNode(Node::Op::Other) : collapse(subs, Node::Op::Concat));
    }

    // parse.go alternate.
    bool alternate() {
        std::vector<NodePtr> subs = popPieces();
        return push(subs.empty() ? makeNode(Node::Op::Other) : collapse(subs, Node::Op::Alternate));
    }

    // parse.go collapse: never a concatenation of a concatenation, or an
    // alternation of an alternation.
    static NodePtr collapse(const std::vector<NodePtr> &subs, Node::Op op) {
        if (subs.size() == 1)
            return subs.front();
        std::vector<NodePtr> flat;
        for (const NodePtr &sub : subs) {
            if (sub->op == op)
                flat.insert(flat.end(), sub->subs.begin(), sub->subs.end());
            else
                flat.push_back(sub);
        }
        return makeNode(op, std::move(flat));
    }

    // parse.go parseVerticalBar.
    bool parseVerticalBar() {
        if (!concat())
            return false;
        if (!swapVerticalBar())
            return push(makeNode(Node::Op::VerticalBar));
        return true;
    }

    // parse.go swapVerticalBar: the piece on top goes below the "|" under
    // it; two single characters around a "|" become one class.
    bool swapVerticalBar() {
        const size_t n = m_stack.size();
        if (n >= 3 && m_stack[n - 2]->op == Node::Op::VerticalBar && m_stack[n - 1]->op == Node::Op::Single
            && m_stack[n - 3]->op == Node::Op::Single) {
            m_stack.pop_back();
            return true;
        }
        if (n >= 2 && m_stack[n - 2]->op == Node::Op::VerticalBar) {
            std::swap(m_stack[n - 2], m_stack[n - 1]);
            return true;
        }
        return false;
    }

    // parse.go parseRightParen.
    bool parseRightParen() {
        if (!concat())
            return false;
        if (swapVerticalBar())
            m_stack.pop_back();
        if (!alternate())
            return false;
        const size_t n = m_stack.size();
        if (n < 2)
            return fail(Problem::UnexpectedParen);
        const NodePtr inner = m_stack[n - 1];
        const NodePtr paren = m_stack[n - 2];
        m_stack.pop_back();
        m_stack.pop_back();
        if (paren->op != Node::Op::LeftParen)
            return fail(Problem::UnexpectedParen);
        return push(paren->capturing ? makeNode(Node::Op::Capture, {inner}) : inner);
    }

    // --- Repetitions ---------------------------------------------------------

    // parse.go parseInt: a decimal number without leading zeros; -1 for one
    // that is too big. False when there is none at `k`.
    bool parseInt(int k, int *value, int *next) const {
        if (k >= count() || !isDigit(at(k)))
            return false;
        if (k + 1 < count() && at(k) == '0' && isDigit(at(k + 1)))
            return false;
        int n = 0;
        while (k < count() && isDigit(at(k))) {
            if (n >= 0)
                n = n >= 100000000 ? -1 : n * 10 + int(at(k) - '0');
            ++k;
        }
        *value = n;
        *next = k;
        return true;
    }

    // parse.go parseRepeat: {min}, {min,} (max -1) or {min,max} at `k`;
    // false when the text is not of that form. A number too big makes min
    // -1.
    bool parseRepeat(int k, int *minOut, int *maxOut, int *nextOut) const {
        int first = 0, after = 0;
        if (k >= count() || at(k) != '{' || !parseInt(k + 1, &first, &after))
            return false;
        int min = first;
        int max = min;
        k = after;
        if (k >= count())
            return false;
        if (at(k) == ',') {
            k += 1;
            if (k >= count())
                return false;
            if (at(k) == '}') {
                max = -1;
            } else {
                int second = 0, end = 0;
                if (!parseInt(k, &second, &end))
                    return false;
                max = second;
                k = end;
                if (max < 0)
                    min = -1;
            }
        }
        if (k >= count() || at(k) != '}')
            return false;
        *minOut = min;
        *maxOut = max;
        *nextOut = k + 1;
        return true;
    }

    // --- Groups --------------------------------------------------------------

    // parse.go parsePerlFlags: a named group, a non-capturing group or
    // flags, at "(?".
    bool parsePerlFlags() {
        const int t = m_i;
        const int length = count() - t;
        const bool startsWithP = length > 4 && at(t + 2) == 'P' && at(t + 3) == '<';
        const bool startsWithName = length > 3 && at(t + 2) == '<';
        if (startsWithP || startsWithName) {
            const int nameStart = t + (startsWithName ? 3 : 4);
            const int end = indexOf(">", t);
            if (end < 0)
                return fail(Problem::InvalidNamedCapture);
            if (end <= nameStart)
                return fail(Problem::InvalidNamedCapture);
            for (int k = nameStart; k < end; ++k) {
                if (!(at(k) == '_' || isAlnum(at(k))))
                    return fail(Problem::InvalidNamedCapture);
            }
            if (!push(makeNode(Node::Op::LeftParen, {}, 0, 0, true)))
                return false;
            m_i = end + 1;
            return true;
        }

        int k = t + 2;
        bool negated = false;
        bool sawFlag = false;
        while (k < count()) {
            const Rune c = runeAt(k);
            k += c.size;
            switch (c.value) {
            case 0x69: // i
            case 0x6D: // m
            case 0x73: // s
            case 0x55: // U
                sawFlag = true;
                continue;
            case 0x2D: // -
                if (negated)
                    break;
                negated = true;
                sawFlag = false;
                continue;
            case 0x3A: // :
            case 0x29: // )
                if (negated && !sawFlag)
                    break;
                if (c.value == 0x3A && !push(makeNode(Node::Op::LeftParen)))
                    return false;
                m_i = k;
                return true;
            default:
                break;
            }
            break;
        }
        return fail(Problem::InvalidPerlOp);
    }

    // --- Escapes -------------------------------------------------------------

    // The "\" of the main loop: an anchor, a quoted text, a class or an
    // escaped character.
    bool parseBackslash() {
        if (m_i + 1 < count()) {
            switch (at(m_i + 1)) {
            case 'A':
            case 'b':
            case 'B':
            case 'z':
                if (!push(makeNode(Node::Op::Other)))
                    return false;
                m_i += 2;
                return true;
            case 'C':
                // Any byte: not supported.
                return fail(Problem::InvalidEscape);
            case 'Q': {
                // \Q ... \E: always literals.
                const int start = m_i + 2;
                const int end = indexOf("\\E", start);
                const int stop = end < 0 ? count() : end;
                int k = start;
                while (k < stop) {
                    k += std::max(runeAt(k).size, 1);
                    if (!push(makeNode(Node::Op::Single)))
                        return false;
                }
                m_i = end < 0 ? count() : end + 2;
                return true;
            }
            default:
                break;
            }
        }
        int next = 0;
        bool found = false;
        if (!parseUnicodeClass(m_i, &next, &found))
            return false;
        if (found) {
            m_i = next;
            return push(makeNode(Node::Op::Single));
        }
        if (parsePerlClass(m_i, &next)) {
            m_i = next;
            return push(makeNode(Node::Op::Single));
        }
        Rune r;
        if (!parseEscape(m_i, &r, &next))
            return false;
        m_i = next;
        return push(makeNode(Node::Op::Single));
    }

    // parse.go parseEscape: the character an escape at `k` stands for.
    bool parseEscape(int k, Rune *out, int *next) {
        int t = k + 1;
        if (t >= count())
            return fail(Problem::TrailingBackslash);
        const Rune c = runeAt(t);
        t += c.size;
        switch (c.value) {
        case 0x31:
        case 0x32:
        case 0x33:
        case 0x34:
        case 0x35:
        case 0x36:
        case 0x37: // 1 to 7
            // A single digit is a back-reference: not supported.
            if (!(t < count() && isOctal(at(t))))
                break;
            octal(c.value, t, out, next);
            return true;
        case 0x30:
            octal(c.value, t, out, next);
            return true;
        case 0x78: { // x
            if (t >= count())
                break;
            Rune d = runeAt(t);
            t += d.size;
            if (d.value == 0x7B) { // {
                // Hexadecimal digits in braces, at least one.
                int digits = 0;
                qint64 r = 0;
                while (true) {
                    if (t >= count())
                        return fail(Problem::InvalidEscape);
                    d = runeAt(t);
                    t += d.size;
                    if (d.value == 0x7D) // }
                        break;
                    const int v = unhex(d.value);
                    if (v < 0)
                        return fail(Problem::InvalidEscape);
                    r = r * 16 + v;
                    if (r > 0x10FFFF)
                        return fail(Problem::InvalidEscape);
                    digits += 1;
                }
                if (digits == 0)
                    return fail(Problem::InvalidEscape);
                *out = {quint32(r), 0};
                *next = t;
                return true;
            }
            // Two hexadecimal digits.
            const int x = unhex(d.value);
            const Rune e = runeAt(t);
            t += e.size;
            const int y = unhex(e.value);
            if (x < 0 || y < 0)
                break;
            *out = {quint32(x * 16 + y), 0};
            *next = t;
            return true;
        }
        case 0x61: // \a
        case 0x66: // \f
        case 0x6E: // \n
        case 0x72: // \r
        case 0x74: // \t
        case 0x76: { // \v
            static const QHash<quint32, quint32> controls{{0x61, 0x07}, {0x66, 0x0C}, {0x6E, 0x0A},
                                                          {0x72, 0x0D}, {0x74, 0x09}, {0x76, 0x0B}};
            *out = {controls.value(c.value), 0};
            *next = t;
            return true;
        }
        default:
            if (c.value < 0x80 && !isAlnum(c.value)) {
                // An escaped character that is no letter or digit is itself.
                *out = {c.value, 0};
                *next = t;
                return true;
            }
            break;
        }
        return fail(Problem::InvalidEscape);
    }

    // Up to three octal digits, the first one read already.
    void octal(quint32 first, int k, Rune *out, int *next) const {
        quint32 r = first - 0x30;
        int digits = 1;
        while (digits < 3 && k < count() && isOctal(at(k))) {
            r = r * 8 + quint32(at(k) - '0');
            ++k;
            ++digits;
        }
        *out = {r, 0};
        *next = k;
    }

    // --- Classes -------------------------------------------------------------

    // parse.go parsePerlClassEscape: \d, \s, \w and their negations at `k`;
    // false when there is none.
    bool parsePerlClass(int k, int *next) const {
        if (!(k + 1 < count() && at(k) == '\\'))
            return false;
        switch (at(k + 1)) {
        case 'd':
        case 'D':
        case 's':
        case 'S':
        case 'w':
        case 'W':
            *next = k + 2;
            return true;
        default:
            return false;
        }
    }

    // parse.go parseUnicodeClass: \pL, \p{Greek} and their negations at
    // `k`. False on an error; `found` false when there is no such class.
    bool parseUnicodeClass(int k, int *next, bool *found) {
        *found = false;
        if (!(k + 1 < count() && at(k) == '\\' && (at(k + 1) == 'p' || at(k + 1) == 'P')))
            return true;
        int t = k + 2;
        const Rune c = runeAt(t);
        t += c.size;
        QByteArray name;
        if (c.value != 0x7B) { // {
            // A name of one letter.
            name = m_s.mid(k + 2, t - (k + 2));
        } else {
            const int end = indexOf("}", k);
            if (end < 0)
                return fail(Problem::InvalidCharRange);
            name = m_s.mid(k + 3, end - (k + 3));
            t = end + 1;
        }
        // \p{^Han} is \P{Han}.
        if (name.startsWith('^'))
            name.remove(0, 1);
        if (!unicodeClasses().contains(canonicalName(name)))
            return fail(Problem::InvalidCharRange);
        *found = true;
        *next = t;
        return true;
    }

    // parse.go canonicalName: the name a Unicode class is looked up by: an
    // upper-case letter first, then lower case, without underscores,
    // hyphens and spaces.
    static QByteArray canonicalName(const QByteArray &name) {
        QByteArray out;
        bool first = true;
        for (char ch : name) {
            unsigned char c = static_cast<unsigned char>(ch);
            if (c == '_' || c == '-' || c == ' ')
                continue;
            if (first) {
                if (c >= 'a' && c <= 'z')
                    c -= 0x20;
                first = false;
            } else if (c >= 'A' && c <= 'Z') {
                c += 0x20;
            }
            out.append(char(c));
        }
        return out;
    }

    // parse.go parseClass: a class in brackets at the "[".
    bool parseClass() {
        int t = m_i + 1;
        if (t < count() && at(t) == '^')
            t += 1;
        // "]" is an ordinary character as the first one of the class.
        bool first = true;
        while (t >= count() || at(t) != ']' || first) {
            first = false;
            // A POSIX class, [:alnum:].
            if (count() - t > 2 && at(t) == '[' && at(t + 1) == ':') {
                const int end = indexOf(":]", t + 2);
                if (end >= 0) {
                    if (!posixClasses().contains(m_s.mid(t, end + 2 - t)))
                        return fail(Problem::InvalidCharRange);
                    t = end + 2;
                    continue;
                }
            }
            int next = 0;
            bool found = false;
            if (!parseUnicodeClass(t, &next, &found))
                return false;
            if (found) {
                t = next;
                continue;
            }
            if (parsePerlClass(t, &next)) {
                t = next;
                continue;
            }
            // A character or a range.
            Rune lo;
            if (!parseClassChar(t, &lo, &next))
                return false;
            t = next;
            // [a-] is "a" or "-".
            if (count() - t >= 2 && at(t) == '-' && at(t + 1) != ']') {
                Rune hi;
                if (!parseClassChar(t + 1, &hi, &next))
                    return false;
                t = next;
                if (hi.value < lo.value)
                    return fail(Problem::InvalidCharRange);
            }
        }
        m_i = t + 1;
        return push(makeNode(Node::Op::Single));
    }

    // parse.go parseClassChar: a character of a class at `k`.
    bool parseClassChar(int k, Rune *out, int *next) {
        if (k >= count())
            return fail(Problem::MissingBracket);
        if (at(k) == '\\')
            return parseEscape(k, out, next);
        const Rune c = runeAt(k);
        *out = c;
        *next = k + c.size;
        return true;
    }

    // --- Tables --------------------------------------------------------------

    // perl_groups.go posixGroup.
    static const QSet<QByteArray> &posixClasses() {
        static const QSet<QByteArray> set = [] {
            QSet<QByteArray> s;
            for (const char *name : {"alnum", "alpha", "ascii", "blank", "cntrl", "digit", "graph", "lower", "print",
                                     "punct", "space", "upper", "word", "xdigit"}) {
                s.insert(QByteArray("[:") + name + ":]");
                s.insert(QByteArray("[:^") + name + ":]");
            }
            return s;
        }();
        return set;
    }

    // The names of parse.go unicodeTable in their canonical form: Any,
    // Assigned and ASCII, and of Go's package unicode (Unicode 15.0) the
    // categories, their long names and the scripts.
    static const QSet<QByteArray> &unicodeClasses() {
        static const QSet<QByteArray> set = [] {
            QSet<QByteArray> s;
            for (const char *name : {
                     "Adlam", "Ahom", "Anatolianhieroglyphs", "Any", "Arabic", "Armenian", "Ascii", "Assigned",
                     "Avestan", "Balinese", "Bamum", "Bassavah", "Batak", "Bengali", "Bhaiksuki", "Bopomofo", "Brahmi",
                     "Braille", "Buginese", "Buhid", "C", "Canadianaboriginal", "Carian", "Casedletter",
                     "Caucasianalbanian", "Cc", "Cf", "Chakma", "Cham", "Cherokee", "Chorasmian", "Closepunctuation",
                     "Cn", "Cntrl", "Co", "Combiningmark", "Common", "Connectorpunctuation", "Control", "Coptic", "Cs",
                     "Cuneiform", "Currencysymbol", "Cypriot", "Cyprominoan", "Cyrillic", "Dashpunctuation",
                     "Decimalnumber", "Deseret", "Devanagari", "Digit", "Divesakuru", "Dogra", "Duployan",
                     "Egyptianhieroglyphs", "Elbasan", "Elymaic", "Enclosingmark", "Ethiopic", "Finalpunctuation",
                     "Format", "Georgian", "Glagolitic", "Gothic", "Grantha", "Greek", "Gujarati", "Gunjalagondi",
                     "Gurmukhi", "Han", "Hangul", "Hanifirohingya", "Hanunoo", "Hatran", "Hebrew", "Hiragana",
                     "Imperialaramaic", "Inherited", "Initialpunctuation", "Inscriptionalpahlavi",
                     "Inscriptionalparthian", "Javanese", "Kaithi", "Kannada", "Katakana", "Kawi", "Kayahli",
                     "Kharoshthi", "Khitansmallscript", "Khmer", "Khojki", "Khudawadi", "L", "Lao", "Latin", "Lc",
                     "Lepcha", "Letter", "Letternumber", "Limbu", "Lineara", "Linearb", "Lineseparator", "Lisu", "Ll",
                     "Lm", "Lo", "Lowercaseletter", "Lt", "Lu", "Lycian", "Lydian", "M", "Mahajani", "Makasar",
                     "Malayalam", "Mandaic", "Manichaean", "Marchen", "Mark", "Masaramgondi", "Mathsymbol", "Mc", "Me",
                     "Medefaidrin", "Meeteimayek", "Mendekikakui", "Meroiticcursive", "Meroitichieroglyphs", "Miao",
                     "Mn", "Modi", "Modifierletter", "Modifiersymbol", "Mongolian", "Mro", "Multani", "Myanmar", "N",
                     "Nabataean", "Nagmundari", "Nandinagari", "Nd", "Newa", "Newtailue", "Nko", "Nl", "No",
                     "Nonspacingmark", "Number", "Nushu", "Nyiakengpuachuehmong", "Ogham", "Olchiki", "Oldhungarian",
                     "Olditalic", "Oldnortharabian", "Oldpermic", "Oldpersian", "Oldsogdian", "Oldsoutharabian",
                     "Oldturkic", "Olduyghur", "Openpunctuation", "Oriya", "Osage", "Osmanya", "Other", "Otherletter",
                     "Othernumber", "Otherpunctuation", "Othersymbol", "P", "Pahawhhmong", "Palmyrene",
                     "Paragraphseparator", "Paucinhau", "Pc", "Pd", "Pe", "Pf", "Phagspa", "Phoenician", "Pi", "Po",
                     "Privateuse", "Ps", "Psalterpahlavi", "Punct", "Punctuation", "Rejang", "Runic", "S", "Samaritan",
                     "Saurashtra", "Sc", "Separator", "Sharada", "Shavian", "Siddham", "Signwriting", "Sinhala", "Sk",
                     "Sm", "So", "Sogdian", "Sorasompeng", "Soyombo", "Spaceseparator", "Spacingmark", "Sundanese",
                     "Surrogate", "Sylotinagri", "Symbol", "Syriac", "Tagalog", "Tagbanwa", "Taile", "Taitham",
                     "Taiviet", "Takri", "Tamil", "Tangsa", "Tangut", "Telugu", "Thaana", "Thai", "Tibetan",
                     "Tifinagh", "Tirhuta", "Titlecaseletter", "Toto", "Ugaritic", "Unassigned", "Uppercaseletter",
                     "Vai", "Vithkuqi", "Wancho", "Warangciti", "Yezidi", "Yi", "Z", "Zanabazarsquare", "Zl", "Zp",
                     "Zs"})
                s.insert(QByteArray(name));
            return s;
        }();
        return set;
    }

    const QByteArray m_s;
    // Where the rest of the pattern starts (Go's t).
    int m_i = 0;
    std::vector<NodePtr> m_stack;
    Problem m_problem = Problem::None;
};

} // namespace

QString patternError(const QString &pattern) {
    Parser parser(pattern);
    return problemText(parser.check());
}

} // namespace jirasettings
} // namespace malachi
