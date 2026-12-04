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
// File: ThunkGen.h
// Started by: Hattozo
// Started on: 12/3/2026
// Description: Header parsing shared by the thunk generators.
#pragma once

#include <algorithm>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace ThunkGen {

struct Arg {
    std::string type, name;
};

inline bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }

inline std::string Strip(const std::string &s) {
    size_t b = 0, e = s.size();
    while (b < e && IsSpace(s[b])) b++;
    while (e > b && IsSpace(s[e - 1])) e--;
    return s.substr(b, e - b);
}

// Joins the words with single spaces.
inline std::string Collapse(const std::string &s) {
    std::string out;
    std::istringstream words(s);
    for (std::string w; words >> w;)
        out += (out.empty() ? "" : " ") + w;
    return out;
}

inline std::vector<std::string> Split(const std::string &s, char sep) {
    std::vector<std::string> out(1);
    for (char c : s) {
        if (c == sep)
            out.emplace_back();
        else
            out.back() += c;
    }
    return out;
}

inline std::string StripBlockComments(const std::string &s) {
    std::string out;
    size_t pos = 0;
    for (size_t open; (open = s.find("/*", pos)) != std::string::npos;) {
        const size_t close = s.find("*/", open + 2);
        if (close == std::string::npos)
            break;
        out.append(s, pos, open - pos);
        pos = close + 2;
    }
    out.append(s, pos);
    return out;
}

inline std::string StripLineComments(const std::string &s) {
    std::string out;
    size_t pos = 0;
    for (size_t open; (open = s.find("//", pos)) != std::string::npos;) {
        out.append(s, pos, open - pos);
        const size_t end = s.find('\n', open);
        pos = end == std::string::npos ? s.size() : end;
    }
    out.append(s, pos);
    return out;
}

// Every prototype ends at the first ';' after it, so each statement is searched
// on its own, starting at the first marker. std::regex is slow and recursive,
// and a long enum would otherwise be scanned character by character.
inline void ForEachMatch(const std::string &text, std::initializer_list<const char *> markers, const std::regex &re,
                         const std::function<void(const std::smatch &)> &fn) {
    auto nextMarker = [&](size_t from) {
        size_t found = std::string::npos;
        for (const char *m : markers)
            found = std::min(found, text.find(m, from));
        return found;
    };
    size_t start = 0, first = nextMarker(0);
    while (start < text.size()) {
        size_t end = text.find(';', start);
        end = end == std::string::npos ? text.size() : end + 1;
        if (first < start)
            first = nextMarker(start);
        if (first < end) {
            const std::string statement = text.substr(first, end - first);
            std::smatch match;
            if (std::regex_search(statement, match, re))
                fn(match);
        }
        start = end;
    }
}

inline bool ReadFile(const std::string &path, std::string &out) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

inline bool WriteLines(const std::string &path, const std::vector<std::string> &lines) {
    std::ofstream out(path, std::ios::binary);
    for (const std::string &line : lines)
        out << line << '\n';
    return static_cast<bool>(out);
}

}
