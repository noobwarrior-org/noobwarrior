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
// File: TerminalStream.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: A stream buffer that hands console output to a remote terminal whenever the console
//              flushes. On a terminal "\n" alone only moves down a line, so it can become "\r\n".
#pragma once
#include <functional>
#include <streambuf>
#include <string>
#include <string_view>

namespace NoobWarrior {
class TerminalStreamBuf : public std::streambuf {
public:
    explicit TerminalStreamBuf(std::function<void(std::string_view)> send) : mSend(std::move(send)) {}

    bool TranslateNewlines { false };
protected:
    int_type overflow(int_type ch) override {
        if (traits_type::eq_int_type(ch, traits_type::eof()))
            return traits_type::not_eof(ch);
        Append(traits_type::to_char_type(ch));
        return ch;
    }

    std::streamsize xsputn(const char *text, std::streamsize count) override {
        for (std::streamsize i = 0; i < count; i++)
            Append(text[i]);
        return count;
    }

    int sync() override {
        if (!mBuffer.empty()) {
            std::string out = std::move(mBuffer);
            mBuffer.clear();
            mSend(out);
        }
        return 0;
    }
private:
    void Append(char c) {
        if (c == '\n' && TranslateNewlines && (mBuffer.empty() || mBuffer.back() != '\r'))
            mBuffer += '\r';
        mBuffer += c;
        if (mBuffer.size() >= 64 * 1024)
            sync();
    }

    std::function<void(std::string_view)> mSend;
    std::string mBuffer;
};
}
