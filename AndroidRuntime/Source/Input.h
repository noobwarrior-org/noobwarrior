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
// File: Input.h
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Window input forwarded to the engine's input natives.
#pragma once

#include <cstdint>
#include <string>

namespace NoobWarrior::Android {

class ElfImage;

struct InputEvent {
    enum class Type { Move, Button, Wheel, Key, Text, TextEdit, GamepadConnect, GamepadDisconnect, GamepadButton, GamepadAxis } type = Type::Move;
    float x = 0, y = 0, dx = 0, dy = 0;
    bool pressed = false;
    int32_t button = 0;
    int32_t scanCode = 0, keyCode = 0;
    bool repeat = false;
    int32_t device = 0;
    std::string text;
};

void StartInputThread(ElfImage &image);
void PushInput(const InputEvent &event);
bool TextInputActive();
std::string TextInputText();

}
