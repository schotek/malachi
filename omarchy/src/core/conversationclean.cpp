// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/conversationclean.h"

#include <QByteArray>
#include <QChar>

#include <algorithm>
#include <climits>

namespace malachi {
namespace conversation {

namespace {

// The joiners and the variation selectors the joiner rule looks at.
constexpr char32_t Zwnj = 0x200C;
constexpr char32_t Zwj = 0x200D;
constexpr char32_t Vs15 = 0xFE0E;
constexpr char32_t Vs16 = 0xFE0F;
constexpr char32_t RuneError = 0xFFFD;

void appendRune(QByteArray &out, char32_t r) {
    if (r < 0x80) {
        out.append(char(r));
    } else if (r < 0x800) {
        out.append(char(0xC0 | (r >> 6)));
        out.append(char(0x80 | (r & 0x3F)));
    } else if (r < 0x10000) {
        out.append(char(0xE0 | (r >> 12)));
        out.append(char(0x80 | ((r >> 6) & 0x3F)));
        out.append(char(0x80 | (r & 0x3F)));
    } else {
        out.append(char(0xF0 | (r >> 18)));
        out.append(char(0x80 | ((r >> 12) & 0x3F)));
        out.append(char(0x80 | ((r >> 6) & 0x3F)));
        out.append(char(0x80 | (r & 0x3F)));
    }
}

// The length of the UTF-8 sequence led by byte c (the cleaner's own,
// valid output).
int runeWidth(unsigned char c) {
    if (c < 0x80)
        return 1;
    if (c >= 0xF0)
        return 4;
    if (c >= 0xE0)
        return 3;
    return 2;
}

// The rune at byte i of b (valid UTF-8) and its width.
char32_t decodeRune(const QByteArray &b, int i, int *width) {
    const auto c = static_cast<unsigned char>(b.at(i));
    const int w = std::min(runeWidth(c), int(b.size()) - i);
    *width = w;
    if (w == 1)
        return c;
    char32_t r = c & (0xFF >> (w + 1));
    for (int k = 1; k < w; ++k)
        r = (r << 6) | (static_cast<unsigned char>(b.at(i + k)) & 0x3F);
    return r;
}

// The rune that ends at byte end of b, and its width.
char32_t decodeLastRune(const QByteArray &b, int end, int *width) {
    int start = end - 1;
    while (start > 0 && (static_cast<unsigned char>(b.at(start)) & 0xC0) == 0x80)
        --start;
    int w = 0;
    const char32_t r = decodeRune(b, start, &w);
    *width = end - start;
    return r;
}

// Go's unicode.IsSpace (the White_Space property).
bool isSpace(char32_t r) {
    return QChar::isSpace(r);
}

// The control and format characters the cleaners drop (Cc, Cf, Zl, Zp).
bool dropped(char32_t r) {
    switch (QChar::category(r)) {
    case QChar::Other_Control:
    case QChar::Other_Format:
    case QChar::Separator_Line:
    case QChar::Separator_Paragraph:
        return true;
    default:
        return false;
    }
}

// Whether the cleaners keep r as it is (not whitespace, not dropped).
bool kept(char32_t r) {
    return r != RuneError && !isSpace(r) && !dropped(r);
}

// Other_Grapheme_Extend of the Unicode data that is no mark (Mn, Me, Mc).
bool otherGraphemeExtend(char32_t r) {
    return r == 0x200C || (r >= 0xFF9E && r <= 0xFF9F) || (r >= 0xE0020 && r <= 0xE007F) || r == 0x09BE
           || r == 0x09D7 || r == 0x0B3E || r == 0x0B57 || r == 0x0BBE || r == 0x0BD7 || r == 0x0CC2
           || (r >= 0x0CD5 && r <= 0x0CD6) || r == 0x0D3E || r == 0x0D57 || r == 0x0DCF || r == 0x0DDF
           || r == 0x1B35 || (r >= 0x302E && r <= 0x302F) || r == 0x1133E || r == 0x11357 || r == 0x114B0
           || r == 0x114BD || r == 0x115AF || r == 0x11930 || r == 0x1D165 || (r >= 0x1D16E && r <= 0x1D172);
}

// A character that belongs to the cluster before it: a mark, an emoji
// modifier, or one of the two spacing marks that are letters.
bool extends(char32_t r) {
    if (r == Zwj || r == Zwnj)
        return true;
    switch (QChar::category(r)) {
    case QChar::Mark_NonSpacing:
    case QChar::Mark_Enclosing:
    case QChar::Mark_SpacingCombining:
        return true;
    default:
        break;
    }
    return otherGraphemeExtend(r) || (r >= 0x1F3FB && r <= 0x1F3FF) || r == 0x0E33 || r == 0x0EB3;
}

bool regionalIndicator(char32_t r) {
    return r >= 0x1F1E6 && r <= 0x1F1FF;
}

// The Hangul syllable types of UAX #29.
enum Hangul { HangulNone, HangulL, HangulV, HangulT, HangulLV, HangulLVT };

Hangul hangulKind(char32_t r) {
    if ((r >= 0x1100 && r <= 0x115F) || (r >= 0xA960 && r <= 0xA97C))
        return HangulL;
    if ((r >= 0x1160 && r <= 0x11A7) || (r >= 0xD7B0 && r <= 0xD7C6))
        return HangulV;
    if ((r >= 0x11A8 && r <= 0x11FF) || (r >= 0xD7CB && r <= 0xD7FB))
        return HangulT;
    if (r >= 0xAC00 && r <= 0xD7A3)
        return (r - 0xAC00) % 28 == 0 ? HangulLV : HangulLVT;
    return HangulNone;
}

bool hangulJoins(Hangul p, Hangul n) {
    switch (p) {
    case HangulL:
        return n == HangulL || n == HangulV || n == HangulLV || n == HangulLVT;
    case HangulLV:
    case HangulV:
        return n == HangulV || n == HangulT;
    case HangulLVT:
    case HangulT:
        return n == HangulT;
    default:
        return false;
    }
}

// Whether a cut at byte i of b falls between two grapheme clusters, by the
// rules of UAX #29 that cleaned text can still meet.
bool graphemeBoundary(const QByteArray &b, int i) {
    if (i <= 0 || i >= b.size())
        return true;
    int w = 0;
    const char32_t prev = decodeLastRune(b, i, &w);
    const char32_t next = decodeRune(b, i, &w);
    if (prev == '\n' || next == '\n')
        return true;
    if (hangulJoins(hangulKind(prev), hangulKind(next)))
        return false;
    if (extends(next))
        return false;
    if (regionalIndicator(prev) && regionalIndicator(next)) {
        int n = 0;
        for (int j = i; j > 0;) {
            const char32_t r = decodeLastRune(b, j, &w);
            if (!regionalIndicator(r))
                break;
            ++n;
            j -= w;
        }
        return n % 2 == 0;
    }
    return true;
}

// out cut to at most n bytes on a character boundary, the whitespace
// before the cut trimmed; a cut inside a grapheme cluster drops the whole
// cluster.
QString capped(const QByteArray &out, int n) {
    int end = 0;
    int w = 0;
    while (end < out.size()) {
        decodeRune(out, end, &w);
        if (end + w > n)
            break;
        end += w;
    }
    while (end > 0 && !graphemeBoundary(out, end)) {
        decodeLastRune(out, end, &w);
        end -= w;
    }
    while (end > 0) {
        if (out.at(end - 1) == ' ' || out.at(end - 1) == '\n') {
            --end;
            continue;
        }
        // A joiner the cut left last joins nothing.
        const char32_t r = decodeLastRune(out, end, &w);
        if (r == Zwj || r == Zwnj) {
            end -= w;
            continue;
        }
        break;
    }
    return QString::fromUtf8(out.constData(), end);
}

// How many input characters the cleaner reads for a cap of maxBytes bytes.
qint64 budget(int maxBytes) {
    return qint64(maxBytes) * 8;
}

// A joiner the cleaner holds back until it sees what follows it.
struct JoinerState {
    char32_t joiner = 0;
    bool stray = false;

    bool take(char32_t r, bool atStart) {
        if (r == Zwnj || r == Zwj) {
            if (joiner != 0) {
                stray = true;
            } else {
                joiner = r;
                stray = atStart;
            }
            return true;
        }
        return (r == Vs15 || r == Vs16) && joiner != 0;
    }
    void flush(QByteArray &out) {
        if (joiner != 0 && !stray)
            appendRune(out, joiner);
        reset();
    }
    void reset() {
        joiner = 0;
        stray = false;
    }
};

} // namespace

QString cleanBlock(const QString &text, int maxBytes) {
    if (maxBytes <= 0)
        return QString();
    QByteArray out;
    int limit = maxBytes;
    int spaces = 0;
    int breaks = 0;
    bool afterCR = false;
    JoinerState j;
    qint64 left = budget(maxBytes);
    Runes it(text);
    while (it.hasNext()) {
        const char32_t r = it.next();
        if (left == 0) {
            // Out of budget: the text ends here. r goes along past the
            // limit only so the cut can tell whether it broke a character.
            limit = std::min(limit, int(out.size()));
            if (spaces == 0 && breaks == 0 && kept(r))
                appendRune(out, r);
            break;
        }
        --left;
        const bool cr = afterCR;
        afterCR = false;
        if (r == RuneError)
            continue;
        if (isSpace(r)) {
            switch (r) {
            case '\n':
                if (!cr)
                    ++breaks;
                spaces = 0;
                break;
            case '\r':
                ++breaks;
                spaces = 0;
                afterCR = true;
                break;
            case '\v':
            case '\f':
            case 0x85:
            case 0x2028:
            case 0x2029:
                ++breaks;
                spaces = 0;
                break;
            default:
                if (spaces < INT_MAX)
                    ++spaces;
            }
            j.reset();
            continue;
        }
        if (j.take(r, out.isEmpty() || spaces > 0 || breaks > 0))
            continue;
        if (dropped(r))
            continue;
        if (!out.isEmpty()) {
            // A run of whitespace is bounded by the cap: it is cut anyway.
            for (int k = 0; k < std::min(breaks, 2); ++k)
                out.append('\n');
            out.append(std::min(spaces, maxBytes), ' ');
        }
        breaks = 0;
        spaces = 0;
        j.flush(out);
        appendRune(out, r);
        if (out.size() > maxBytes)
            break;
    }
    return capped(out, limit);
}

} // namespace conversation
} // namespace malachi
