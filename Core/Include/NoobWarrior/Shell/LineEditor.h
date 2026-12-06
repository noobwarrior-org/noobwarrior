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
// File: LineEditor.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Line editing for a raw terminal, like an SSH session or a terminal in the browser.
//              Nothing on the other end edits the line for us there, so this echoes keys back and
//              handles backspace, the arrow keys and history itself.
#pragma once
#include <deque>
#include <functional>
#include <string>
#include <string_view>

namespace NoobWarrior {
class LineEditor {
public:
    struct Callbacks {
        // Text to send to the terminal.
        std::function<void(std::string_view text)> Write;
        std::function<void(const std::string &line)> OnLine;
        // Ctrl+C. The line is already gone and "^C" printed.
        std::function<void()> OnInterrupt;
        // Ctrl+D on an empty line.
        std::function<void()> OnEndOfInput;
    };

    explicit LineEditor(Callbacks callbacks);

    // Takes keys as the terminal sent them, in pieces of any size.
    void Feed(std::string_view bytes);

    const std::string &GetLine() const;
    const std::deque<std::string> &GetHistory() const;

    static constexpr size_t kMaxHistory = 200;
    static constexpr size_t kMaxLineLength = 16384;
private:
    enum class EscapeState { None, Escape, Csi, Ss3 };

    void Insert(std::string_view text);
    void Backspace();
    void Delete();
    void MoveLeft();
    void MoveRight();
    void Home();
    void End();
    void KillToStart();
    void KillToEnd();
    void KillWordBack();
    void ShowHistory(size_t index);
    void Submit();
    void HandleCsi(const std::string &sequence);

    // Puts the cursor back where the line starts, rewrites the line and moves the cursor to mCursor.
    // Moving relative to the cursor means it never needs to know how long the prompt is.
    void Redraw(size_t oldCursor);

    Callbacks mCallbacks;
    std::string mLine;
    size_t mCursor { 0 };
    std::deque<std::string> mHistory;
    size_t mHistoryIndex { 0 };
    std::string mDraft;
    EscapeState mEscape { EscapeState::None };
    std::string mEscapeBuffer;
    bool mSkipNewline { false };
};
}
