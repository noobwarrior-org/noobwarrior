/*
 * Copyright (C) 2026 Hattozo
 *
 * This file is part of noobWarrior.
 *
 * noobWarrior is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * noobWarrior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with noobWarrior; if not, see
 * <https://www.gnu.org/licenses/>.
 */
// === noobWarrior ===
// File: LineEditor.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Line editing for a raw terminal.
#include <NoobWarrior/Shell/LineEditor.h>

#include <format>

using namespace NoobWarrior;

namespace {
bool IsContinuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

// Characters rather than bytes, so the cursor lands right after UTF-8 text.
size_t Columns(std::string_view text) {
    size_t columns = 0;
    for (char c : text)
        if (!IsContinuation(c))
            columns++;
    return columns;
}

std::string MoveLeftBy(size_t columns) {
    return columns == 0 ? std::string() : std::format("\x1b[{}D", columns);
}
}

LineEditor::LineEditor(Callbacks callbacks) : mCallbacks(std::move(callbacks)) {}

const std::string &LineEditor::GetLine() const {
    return mLine;
}

const std::deque<std::string> &LineEditor::GetHistory() const {
    return mHistory;
}

void LineEditor::Feed(std::string_view bytes) {
    size_t i = 0;
    while (i < bytes.size()) {
        const char c = bytes[i];
        const auto byte = static_cast<unsigned char>(c);

        if (mEscape == EscapeState::Escape) {
            mEscape = c == '[' ? EscapeState::Csi : c == 'O' ? EscapeState::Ss3 : EscapeState::None;
            mEscapeBuffer.clear();
            i++;
            continue;
        }
        if (mEscape == EscapeState::Csi) {
            mEscapeBuffer += c;
            if (byte >= 0x40 && byte <= 0x7E) {
                mEscape = EscapeState::None;
                HandleCsi(mEscapeBuffer);
            } else if (mEscapeBuffer.size() > 16) {
                mEscape = EscapeState::None;
            }
            i++;
            continue;
        }
        if (mEscape == EscapeState::Ss3) {
            mEscape = EscapeState::None;
            HandleCsi(std::string(1, c));
            i++;
            continue;
        }

        if (c == '\n' && mSkipNewline) {
            mSkipNewline = false;
            i++;
            continue;
        }
        mSkipNewline = false;

        if (byte >= 0x20 && byte != 0x7F) {
            // Pasted text arrives as one long run, so insert it in one go rather than redrawing per key.
            size_t end = i;
            while (end < bytes.size() && static_cast<unsigned char>(bytes[end]) >= 0x20 &&
                   static_cast<unsigned char>(bytes[end]) != 0x7F)
                end++;
            Insert(bytes.substr(i, end - i));
            i = end;
            continue;
        }

        switch (c) {
        case '\r':
            mSkipNewline = true;
            Submit();
            break;
        case '\n':
            Submit();
            break;
        case 0x7F:
        case '\b':
            Backspace();
            break;
        case '\t':
            Insert("    ");
            break;
        case 0x1B:
            mEscape = EscapeState::Escape;
            break;
        case 0x01: Home(); break;
        case 0x02: MoveLeft(); break;
        case 0x05: End(); break;
        case 0x06: MoveRight(); break;
        case 0x0B: KillToEnd(); break;
        case 0x0E: HandleCsi("B"); break;
        case 0x10: HandleCsi("A"); break;
        case 0x15: KillToStart(); break;
        case 0x17: KillWordBack(); break;
        case 0x03:
            mCallbacks.Write("^C\r\n");
            mLine.clear();
            mCursor = 0;
            mHistoryIndex = mHistory.size();
            mDraft.clear();
            if (mCallbacks.OnInterrupt)
                mCallbacks.OnInterrupt();
            break;
        case 0x04:
            if (!mLine.empty())
                Delete();
            else if (mCallbacks.OnEndOfInput) {
                mCallbacks.Write("\r\n");
                mCallbacks.OnEndOfInput();
            }
            break;
        default:
            break;
        }
        i++;
    }
}

void LineEditor::HandleCsi(const std::string &sequence) {
    if (sequence.empty())
        return;
    const char final = sequence.back();
    if (final == '~') {
        // Home/End/Delete on keyboards that send numbered keys, like "\x1b[3~".
        const std::string number = sequence.substr(0, sequence.find_first_of(";~"));
        if (number == "1" || number == "7")
            Home();
        else if (number == "4" || number == "8")
            End();
        else if (number == "3")
            Delete();
        return;
    }
    switch (final) {
    case 'A':
        if (mHistoryIndex > 0) {
            if (mHistoryIndex == mHistory.size())
                mDraft = mLine;
            ShowHistory(mHistoryIndex - 1);
        }
        break;
    case 'B':
        if (mHistoryIndex < mHistory.size())
            ShowHistory(mHistoryIndex + 1);
        break;
    case 'C': MoveRight(); break;
    case 'D': MoveLeft(); break;
    case 'H': Home(); break;
    case 'F': End(); break;
    default: break;
    }
}

void LineEditor::Insert(std::string_view text) {
    if (mLine.size() + text.size() > kMaxLineLength)
        return;
    mLine.insert(mCursor, text);
    mCursor += text.size();
    if (mCursor == mLine.size()) {
        mCallbacks.Write(text);
        return;
    }
    const std::string_view rest = std::string_view(mLine).substr(mCursor);
    mCallbacks.Write(std::string(text) + std::string(rest) + "\x1b[K" + MoveLeftBy(Columns(rest)));
}

void LineEditor::Backspace() {
    if (mCursor == 0)
        return;
    size_t start = mCursor - 1;
    while (start > 0 && IsContinuation(mLine[start]))
        start--;
    const size_t oldColumns = Columns(std::string_view(mLine).substr(0, mCursor));
    mLine.erase(start, mCursor - start);
    mCursor = start;
    Redraw(oldColumns);
}

void LineEditor::Delete() {
    if (mCursor >= mLine.size())
        return;
    size_t end = mCursor + 1;
    while (end < mLine.size() && IsContinuation(mLine[end]))
        end++;
    const size_t oldColumns = Columns(std::string_view(mLine).substr(0, mCursor));
    mLine.erase(mCursor, end - mCursor);
    Redraw(oldColumns);
}

void LineEditor::MoveLeft() {
    if (mCursor == 0)
        return;
    mCursor--;
    while (mCursor > 0 && IsContinuation(mLine[mCursor]))
        mCursor--;
    mCallbacks.Write("\x1b[D");
}

void LineEditor::MoveRight() {
    if (mCursor >= mLine.size())
        return;
    mCursor++;
    while (mCursor < mLine.size() && IsContinuation(mLine[mCursor]))
        mCursor++;
    mCallbacks.Write("\x1b[C");
}

void LineEditor::Home() {
    const size_t oldColumns = Columns(std::string_view(mLine).substr(0, mCursor));
    mCursor = 0;
    mCallbacks.Write(MoveLeftBy(oldColumns));
}

void LineEditor::End() {
    const size_t columns = Columns(std::string_view(mLine).substr(mCursor));
    mCursor = mLine.size();
    if (columns > 0)
        mCallbacks.Write(std::format("\x1b[{}C", columns));
}

void LineEditor::KillToStart() {
    const size_t oldColumns = Columns(std::string_view(mLine).substr(0, mCursor));
    mLine.erase(0, mCursor);
    mCursor = 0;
    Redraw(oldColumns);
}

void LineEditor::KillToEnd() {
    if (mCursor >= mLine.size())
        return;
    mLine.erase(mCursor);
    mCallbacks.Write("\x1b[K");
}

void LineEditor::KillWordBack() {
    if (mCursor == 0)
        return;
    size_t start = mCursor;
    while (start > 0 && mLine[start - 1] == ' ')
        start--;
    while (start > 0 && mLine[start - 1] != ' ')
        start--;
    const size_t oldColumns = Columns(std::string_view(mLine).substr(0, mCursor));
    mLine.erase(start, mCursor - start);
    mCursor = start;
    Redraw(oldColumns);
}

void LineEditor::ShowHistory(size_t index) {
    const size_t oldColumns = Columns(std::string_view(mLine).substr(0, mCursor));
    mHistoryIndex = index;
    mLine = index < mHistory.size() ? mHistory[index] : mDraft;
    mCursor = mLine.size();
    Redraw(oldColumns);
}

void LineEditor::Redraw(size_t oldColumns) {
    mCallbacks.Write(MoveLeftBy(oldColumns) + mLine + "\x1b[K" +
                     MoveLeftBy(Columns(std::string_view(mLine).substr(mCursor))));
}

void LineEditor::Submit() {
    mCallbacks.Write("\r\n");
    std::string line = std::move(mLine);
    mLine.clear();
    mCursor = 0;
    mDraft.clear();
    if (!line.empty() && (mHistory.empty() || mHistory.back() != line)) {
        mHistory.push_back(line);
        if (mHistory.size() > kMaxHistory)
            mHistory.pop_front();
    }
    mHistoryIndex = mHistory.size();
    if (mCallbacks.OnLine)
        mCallbacks.OnLine(line);
}
