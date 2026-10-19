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
// File: JniStrings.h
// Started by: Hattozo
// Started on: 10/18/2026
// Description: String conversion for the Android JNI bridges. Database and place-file text is not
//   guaranteed to be valid UTF-8, and NewStringUTF/GetStringUTFChars speak Java's modified UTF-8,
//   so strings cross the boundary as UTF-16 with invalid sequences replaced by U+FFFD.
#pragma once
#include <jni.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace NoobWarrior::Jni {
inline constexpr char16_t kReplacementCharacter = 0xFFFD;

inline std::u16string Utf8ToUtf16(std::string_view text) {
    static constexpr uint32_t kMinimumForLength[] = { 0, 0, 0x80, 0x800, 0x10000 };
    std::u16string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        size_t length = 0;
        uint32_t codePoint = 0;
        if (lead < 0x80) { codePoint = lead; length = 1; }
        else if ((lead & 0xE0) == 0xC0) { codePoint = lead & 0x1F; length = 2; }
        else if ((lead & 0xF0) == 0xE0) { codePoint = lead & 0x0F; length = 3; }
        else if ((lead & 0xF8) == 0xF0) { codePoint = lead & 0x07; length = 4; }

        bool valid = length != 0 && i + length <= text.size();
        for (size_t k = 1; valid && k < length; k++) {
            const auto continuation = static_cast<unsigned char>(text[i + k]);
            valid = (continuation & 0xC0) == 0x80;
            codePoint = (codePoint << 6) | (continuation & 0x3F);
        }
        valid = valid && codePoint >= kMinimumForLength[length] && codePoint <= 0x10FFFF &&
                !(codePoint >= 0xD800 && codePoint <= 0xDFFF);

        if (!valid) {
            out.push_back(kReplacementCharacter);
            i++;
            continue;
        }
        if (codePoint >= 0x10000) {
            codePoint -= 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (codePoint >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (codePoint & 0x3FF)));
        } else {
            out.push_back(static_cast<char16_t>(codePoint));
        }
        i += length;
    }
    return out;
}

inline void AppendUtf8(std::string &out, uint32_t codePoint) {
    if (codePoint < 0x80) {
        out.push_back(static_cast<char>(codePoint));
    } else if (codePoint < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    } else if (codePoint < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
}

inline std::string ToStdString(JNIEnv *env, jstring value) {
    if (value == nullptr) return {};
    const jsize length = env->GetStringLength(value);
    const jchar *chars = env->GetStringChars(value, nullptr);
    std::string out;
    out.reserve(static_cast<size_t>(length));
    for (jsize i = 0; i < length; i++) {
        uint32_t unit = chars[i];
        const bool highSurrogate = unit >= 0xD800 && unit <= 0xDBFF;
        const bool lowFollows = i + 1 < length && chars[i + 1] >= 0xDC00 && chars[i + 1] <= 0xDFFF;
        if (highSurrogate && lowFollows) {
            AppendUtf8(out, 0x10000 + ((unit - 0xD800) << 10) + (chars[i + 1] - 0xDC00));
            i++;
        } else if (unit >= 0xD800 && unit <= 0xDFFF) {
            AppendUtf8(out, kReplacementCharacter);
        } else {
            AppendUtf8(out, unit);
        }
    }
    env->ReleaseStringChars(value, chars);
    return out;
}

inline jstring ToJString(JNIEnv *env, std::string_view value) {
    const std::u16string utf16 = Utf8ToUtf16(value);
    return env->NewString(reinterpret_cast<const jchar *>(utf16.data()), static_cast<jsize>(utf16.size()));
}
}
