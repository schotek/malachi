// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of board.CleanBlock (ui/internal/board/case.go: CleanBlock with
// joinerState, budget, kept, dropped, capped, graphemeBoundary, extends,
// regionalIndicator, hangulKind, hangulJoins), which the conversation
// package uses for the text of a draft card and of a chat bubble
// (conversation/drafts.go, conversation/chat.go BubbleText). The rest of
// the board package is not ported here. Swift:
// macos/Sources/MalachiCore/Board/BoardText.swift.
//
// The text is mail, so hostile: the cleaner keeps it plain and bounded.
#pragma once

#include <QString>

namespace malachi {
namespace conversation {

// A block of display text made safe: invalid UTF-8 (and the replacement
// character) and control and format characters (Cc, Cf, Zl, Zp) go, but a
// joiner between two kept characters stays; line breaks stay (CR LF, CR,
// NEL, VT, FF, U+2028 and U+2029 become "\n"), other whitespace becomes a
// space, spaces at the end of a line go, at most one empty line is kept in
// a row, and the block is trimmed. The result is at most maxBytes bytes of
// UTF-8, cut on a grapheme boundary. At most 8 × maxBytes input characters
// are read, so a huge input costs no more than a short one.
QString cleanBlock(const QString &text, int maxBytes);

// Walks the code points of a QString; an unpaired surrogate reads as
// U+FFFD, as Go's range over invalid UTF-8 reads utf8.RuneError.
class Runes {
public:
    explicit Runes(const QString &s) : s_(s) {}
    bool hasNext() const { return i_ < s_.size(); }
    char32_t next() {
        const QChar c = s_.at(i_++);
        if (c.isHighSurrogate() && i_ < s_.size() && s_.at(i_).isLowSurrogate())
            return QChar::surrogateToUcs4(c, s_.at(i_++));
        if (c.isSurrogate())
            return 0xFFFD;
        return c.unicode();
    }

private:
    const QString &s_;
    qsizetype i_ = 0;
};

} // namespace conversation
} // namespace malachi
