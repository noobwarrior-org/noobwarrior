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
// File: Window.h
// Started by: Hattozo
// Started on: 12/2/2026
// Description: The SDL3 window that stands in for the app's ANativeWindow.
#pragma once

#include <atomic>
#include <functional>

namespace NoobWarrior::Android {

struct GameWindow {
    void *nativeHandle = nullptr;
    std::atomic<int> width{0}, height{0};
    std::atomic<int> refs{1};
};

GameWindow *CreateGameWindow(int width, int height);
int GameWindowWidth(GameWindow *window);
int GameWindowHeight(GameWindow *window);
GameWindow *MainGameWindow();
double HostDisplayScale();
void SetTextInputActive(bool active);
void SetMouseLock(int mode);
void MarkAppSurfacePresented();
bool WaitForAppSurface(unsigned long timeoutMs);
void RunOnHostMainThread(std::function<void()> task);
[[noreturn]] void RunHostMainLoop();

}
