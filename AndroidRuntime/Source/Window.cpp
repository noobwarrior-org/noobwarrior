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
// File: Window.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Owns the SDL3 window, gamepads and event pump on a thread of its
//              own, translating SDL events into the queue Input.cpp delivers
//              to the engine. ANGLE renders straight into the window's native
//              handle.
#include "Window.h"
#include "GameLaunch.h"
#include "Input.h"
#include "Startup.h"
#include "Runtime.h"
#include "Bionic/Bionic.h"

#include <SDL3/SDL.h>
#ifdef __APPLE__
#include <SDL3/SDL_metal.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#endif

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace NoobWarrior::Android {

namespace {

struct KeyCodes {
    int32_t scan = 0, android = 0;
};

KeyCodes TranslateScancode(SDL_Scancode sc) {
    static const int32_t kLetterLinux[26] = {30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50,
                                             49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44};
    static const int32_t kKeypadLinux[9] = {79, 80, 81, 75, 76, 77, 71, 72, 73};
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z)
        return {kLetterLinux[sc - SDL_SCANCODE_A], 29 + (sc - SDL_SCANCODE_A)};
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9)
        return {2 + (sc - SDL_SCANCODE_1), 8 + (sc - SDL_SCANCODE_1)};
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F10)
        return {59 + (sc - SDL_SCANCODE_F1), 131 + (sc - SDL_SCANCODE_F1)};
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9)
        return {kKeypadLinux[sc - SDL_SCANCODE_KP_1], 145 + (sc - SDL_SCANCODE_KP_1)};
    switch (sc) {
    case SDL_SCANCODE_0: return {11, 7};
    case SDL_SCANCODE_RETURN: return {28, 66};
    case SDL_SCANCODE_ESCAPE: return {1, 111};
    case SDL_SCANCODE_BACKSPACE: return {14, 67};
    case SDL_SCANCODE_TAB: return {15, 61};
    case SDL_SCANCODE_SPACE: return {57, 62};
    case SDL_SCANCODE_MINUS: return {12, 69};
    case SDL_SCANCODE_EQUALS: return {13, 70};
    case SDL_SCANCODE_LEFTBRACKET: return {26, 71};
    case SDL_SCANCODE_RIGHTBRACKET: return {27, 72};
    case SDL_SCANCODE_BACKSLASH: return {43, 73};
    case SDL_SCANCODE_SEMICOLON: return {39, 74};
    case SDL_SCANCODE_APOSTROPHE: return {40, 75};
    case SDL_SCANCODE_GRAVE: return {41, 68};
    case SDL_SCANCODE_COMMA: return {51, 55};
    case SDL_SCANCODE_PERIOD: return {52, 56};
    case SDL_SCANCODE_SLASH: return {53, 76};
    case SDL_SCANCODE_CAPSLOCK: return {58, 115};
    case SDL_SCANCODE_F11: return {87, 141};
    case SDL_SCANCODE_F12: return {88, 142};
    case SDL_SCANCODE_PRINTSCREEN: return {99, 120};
    case SDL_SCANCODE_SCROLLLOCK: return {70, 116};
    case SDL_SCANCODE_PAUSE: return {119, 121};
    case SDL_SCANCODE_INSERT: return {110, 124};
    case SDL_SCANCODE_HOME: return {102, 122};
    case SDL_SCANCODE_PAGEUP: return {104, 92};
    case SDL_SCANCODE_DELETE: return {111, 112};
    case SDL_SCANCODE_END: return {107, 123};
    case SDL_SCANCODE_PAGEDOWN: return {109, 93};
    case SDL_SCANCODE_RIGHT: return {106, 22};
    case SDL_SCANCODE_LEFT: return {105, 21};
    case SDL_SCANCODE_DOWN: return {108, 20};
    case SDL_SCANCODE_UP: return {103, 19};
    case SDL_SCANCODE_NUMLOCKCLEAR: return {69, 143};
    case SDL_SCANCODE_KP_DIVIDE: return {98, 154};
    case SDL_SCANCODE_KP_MULTIPLY: return {55, 155};
    case SDL_SCANCODE_KP_MINUS: return {74, 156};
    case SDL_SCANCODE_KP_PLUS: return {78, 157};
    case SDL_SCANCODE_KP_ENTER: return {96, 160};
    case SDL_SCANCODE_KP_0: return {82, 144};
    case SDL_SCANCODE_KP_PERIOD: return {83, 158};
    case SDL_SCANCODE_LCTRL: return {29, 113};
    case SDL_SCANCODE_LSHIFT: return {42, 59};
    case SDL_SCANCODE_LALT: return {56, 57};
    case SDL_SCANCODE_LGUI: return {125, 117};
    case SDL_SCANCODE_RCTRL: return {97, 114};
    case SDL_SCANCODE_RSHIFT: return {54, 60};
    case SDL_SCANCODE_RALT: return {100, 58};
    case SDL_SCANCODE_RGUI: return {126, 118};
    default: return {};
    }
}

int32_t AndroidGamepadButton(Uint8 button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return 96;
    case SDL_GAMEPAD_BUTTON_EAST: return 97;
    case SDL_GAMEPAD_BUTTON_WEST: return 99;
    case SDL_GAMEPAD_BUTTON_NORTH: return 100;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return 102;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return 103;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return 106;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return 107;
    case SDL_GAMEPAD_BUTTON_START: return 108;
    case SDL_GAMEPAD_BUTTON_BACK: return 109;
    case SDL_GAMEPAD_BUTTON_GUIDE: return 110;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return 19;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return 20;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return 21;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return 22;
    default: return 0;
    }
}

int32_t RobloxGamepadType(SDL_Gamepad *pad) {
    switch (SDL_GetGamepadType(pad)) {
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE: return 3;
    case SDL_GAMEPAD_TYPE_PS5: return 2;
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4: return 1;
    default: return 0;
    }
}

float StickValue(Sint16 v) { return v < 0 ? (float)v / 32768.f : (float)v / 32767.f; }

struct PadState {
    SDL_Gamepad *pad = nullptr;
    float axes[SDL_GAMEPAD_AXIS_COUNT] = {};
};

std::unordered_map<SDL_JoystickID, PadState> sPads;
SDL_Window *sWindow = nullptr;
GameWindow *sGameWindow = nullptr;
Uint32 sTextInputEvent = 0;
Uint32 sRelativeMouseEvent = 0;
int sMouseLock = 0;
float sLockX = 0, sLockY = 0;

void PushStick(SDL_JoystickID id, const PadState &s, SDL_GamepadAxis changed) {
    auto axis = [&](int32_t code, float x, float y, float z) {
        InputEvent e;
        e.type = InputEvent::Type::GamepadAxis;
        e.device = (int32_t)id;
        e.button = code;
        e.x = x;
        e.y = y;
        e.dx = z;
        PushInput(e);
    };
    switch (changed) {
    case SDL_GAMEPAD_AXIS_LEFTX:
    case SDL_GAMEPAD_AXIS_LEFTY:
        axis(0, s.axes[SDL_GAMEPAD_AXIS_LEFTX], -s.axes[SDL_GAMEPAD_AXIS_LEFTY], 0);
        axis(1, s.axes[SDL_GAMEPAD_AXIS_LEFTX], -s.axes[SDL_GAMEPAD_AXIS_LEFTY], 0);
        break;
    case SDL_GAMEPAD_AXIS_RIGHTX:
    case SDL_GAMEPAD_AXIS_RIGHTY:
        axis(11, s.axes[SDL_GAMEPAD_AXIS_RIGHTX], -s.axes[SDL_GAMEPAD_AXIS_RIGHTY], 0);
        axis(14, s.axes[SDL_GAMEPAD_AXIS_RIGHTX], -s.axes[SDL_GAMEPAD_AXIS_RIGHTY], 0);
        break;
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: axis(17, 0, 0, s.axes[changed]); break;
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: axis(18, 0, 0, s.axes[changed]); break;
    default: break;
    }
}

struct WindowPlacement {
    int x = SDL_WINDOWPOS_UNDEFINED, y = SDL_WINDOWPOS_UNDEFINED, w = 0, h = 0;
    bool maximized = false;
};
WindowPlacement sPlacement;

std::string PlacementPath() { return MapAndroidPath("/data/user/0/com.roblox.client/files/noobwarrior-window.txt"); }

bool LoadPlacement(WindowPlacement &p) {
    SDL_IOStream *io = SDL_IOFromFile(PlacementPath().c_str(), "rb");
    if (!io)
        return false;
    char buf[128] = {};
    SDL_ReadIO(io, buf, sizeof(buf) - 1);
    SDL_CloseIO(io);
    int maximized = 0;
    if (sscanf(buf, "%d %d %d %d %d", &p.x, &p.y, &p.w, &p.h, &maximized) != 5 || p.w < 200 || p.h < 150)
        return false;
    p.maximized = maximized != 0;
    return true;
}

void SavePlacement() {
    if (!sWindow)
        return;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(sWindow);
    if (flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN))
        return;
    sPlacement.maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
    if (!sPlacement.maximized) {
        SDL_GetWindowPosition(sWindow, &sPlacement.x, &sPlacement.y);
        SDL_GetWindowSize(sWindow, &sPlacement.w, &sPlacement.h);
    }
    if (sPlacement.w <= 0 || sPlacement.h <= 0)
        return;
    char buf[128];
    const int n = snprintf(buf, sizeof(buf), "%d %d %d %d %d\n", sPlacement.x, sPlacement.y, sPlacement.w,
                           sPlacement.h, sPlacement.maximized ? 1 : 0);
    if (SDL_IOStream *io = SDL_IOFromFile(PlacementPath().c_str(), "wb")) {
        SDL_WriteIO(io, buf, (size_t)n);
        SDL_CloseIO(io);
    }
}

void HandleEvent(const SDL_Event &ev) {
    if (ev.type == sRelativeMouseEvent && sRelativeMouseEvent) {
        const int previous = sMouseLock;
        if (ev.user.code == 2 && previous != 2)
            SDL_GetMouseState(&sLockX, &sLockY);
        sMouseLock = ev.user.code;
        SDL_SetWindowRelativeMouseMode(sWindow, sMouseLock != 0);
        if (previous == 2 && sMouseLock != 2)
            SDL_WarpMouseInWindow(sWindow, sLockX, sLockY);
        return;
    }
    if (ev.type == sTextInputEvent && sTextInputEvent) {
        if (ev.user.code)
            SDL_StartTextInput(sWindow);
        else
            SDL_StopTextInput(sWindow);
        return;
    }
    switch (ev.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        SavePlacement();
        Log("window closed; exiting");
        SDL_HideWindow(sWindow);
        LeaveGameAndExit();
        break;
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
        SavePlacement();
        break;
    case SDL_EVENT_WINDOW_MOVED:
        if (!(SDL_GetWindowFlags(sWindow) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED)))
            SDL_GetWindowPosition(sWindow, &sPlacement.x, &sPlacement.y);
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        sGameWindow->width = ev.window.data1;
        sGameWindow->height = ev.window.data2;
        NotifySurfaceResized(ev.window.data1, ev.window.data2);
        break;
    case SDL_EVENT_MOUSE_MOTION: {
        InputEvent e;
        e.type = InputEvent::Type::Move;
        e.x = sMouseLock == 2 ? sLockX : ev.motion.x;
        e.y = sMouseLock == 2 ? sLockY : ev.motion.y;
        e.dx = ev.motion.xrel;
        e.dy = ev.motion.yrel;
        PushInput(e);
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        InputEvent e;
        e.type = InputEvent::Type::Button;
        e.x = sMouseLock == 2 ? sLockX : ev.button.x;
        e.y = sMouseLock == 2 ? sLockY : ev.button.y;
        e.pressed = ev.button.down;
        switch (ev.button.button) {
        case SDL_BUTTON_LEFT: e.button = 0; break;
        case SDL_BUTTON_RIGHT: e.button = 1; break;
        case SDL_BUTTON_MIDDLE: e.button = 2; break;
        default: return;
        }
        PushInput(e);
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        InputEvent e;
        e.type = InputEvent::Type::Wheel;
        e.x = ev.wheel.mouse_x;
        e.y = ev.wheel.mouse_y;
        e.dy = ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y;
        PushInput(e);
        break;
    }
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        KeyCodes codes = TranslateScancode(ev.key.scancode);
        if (!codes.android)
            break;
        if (TextInputActive()) {
            // On a phone the keyboard does copy and paste, so the engine has no code for it.
            if (ev.key.down && (ev.key.mod & SDL_KMOD_CTRL) && ev.key.scancode == SDL_SCANCODE_V) {
                if (char *clip = SDL_GetClipboardText()) {
                    InputEvent e;
                    e.type = InputEvent::Type::Text;
                    e.text = clip;
                    SDL_free(clip);
                    PushInput(e);
                }
                break;
            }
            if (ev.key.down && (ev.key.mod & SDL_KMOD_CTRL) && ev.key.scancode == SDL_SCANCODE_C) {
                SDL_SetClipboardText(TextInputText().c_str());
                break;
            }
            bool edit = codes.android == 67 || codes.android == 66 || codes.android == 160 || codes.android == 111;
            if (edit && ev.key.down) {
                InputEvent e;
                e.type = InputEvent::Type::TextEdit;
                e.keyCode = codes.android == 160 ? 66 : codes.android;
                PushInput(e);
            }
            if (edit || !(ev.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)))
                break;
        }
        InputEvent e;
        e.type = InputEvent::Type::Key;
        e.pressed = ev.key.down;
        e.repeat = ev.key.repeat;
        e.scanCode = codes.scan;
        e.keyCode = codes.android;
        PushInput(e);
        break;
    }
    case SDL_EVENT_TEXT_INPUT: {
        InputEvent e;
        e.type = InputEvent::Type::Text;
        e.text = ev.text.text;
        PushInput(e);
        break;
    }
    case SDL_EVENT_GAMEPAD_ADDED: {
        SDL_Gamepad *pad = SDL_OpenGamepad(ev.gdevice.which);
        if (!pad)
            break;
        sPads[ev.gdevice.which].pad = pad;
        Log("[window] gamepad %u connected: %s", (unsigned)ev.gdevice.which, SDL_GetGamepadName(pad));
        InputEvent e;
        e.type = InputEvent::Type::GamepadConnect;
        e.device = (int32_t)ev.gdevice.which;
        e.button = RobloxGamepadType(pad);
        PushInput(e);
        break;
    }
    case SDL_EVENT_GAMEPAD_REMOVED: {
        auto it = sPads.find(ev.gdevice.which);
        if (it == sPads.end())
            break;
        SDL_CloseGamepad(it->second.pad);
        sPads.erase(it);
        Log("[window] gamepad %u disconnected", (unsigned)ev.gdevice.which);
        InputEvent e;
        e.type = InputEvent::Type::GamepadDisconnect;
        e.device = (int32_t)ev.gdevice.which;
        PushInput(e);
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        int32_t code = AndroidGamepadButton(ev.gbutton.button);
        if (!code)
            break;
        InputEvent e;
        e.type = InputEvent::Type::GamepadButton;
        e.device = (int32_t)ev.gbutton.which;
        e.button = code;
        e.pressed = ev.gbutton.down;
        PushInput(e);
        break;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        auto it = sPads.find(ev.gaxis.which);
        if (it == sPads.end() || ev.gaxis.axis >= SDL_GAMEPAD_AXIS_COUNT)
            break;
        float v = StickValue(ev.gaxis.value);
        it->second.axes[ev.gaxis.axis] = v < 0 && (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ||
                                                   ev.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) ? 0.f : v;
        PushStick(ev.gaxis.which, it->second, (SDL_GamepadAxis)ev.gaxis.axis);
        break;
    }
    default:
        break;
    }
}

}

GameWindow *CreateGameWindow(int width, int height) {
    auto *w = new GameWindow;
    sGameWindow = w;
    std::mutex m;
    std::condition_variable cv;
    bool ready = false;
    auto run = [&, w] {
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
            Fatal("SDL_Init failed: %s", SDL_GetError());
        const bool restored = LoadPlacement(sPlacement);
        if (restored) {
            width = sPlacement.w;
            height = sPlacement.h;
        }
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "noobWarrior Game");
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, restored ? sPlacement.x : (int)SDL_WINDOWPOS_UNDEFINED);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, restored ? sPlacement.y : (int)SDL_WINDOWPOS_UNDEFINED);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_MAXIMIZED_BOOLEAN, restored && sPlacement.maximized);
#ifdef __linux__
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true);
#endif
        sWindow = SDL_CreateWindowWithProperties(props);
        SDL_DestroyProperties(props);
        if (!sWindow)
            Fatal("SDL_CreateWindow failed: %s", SDL_GetError());
        sTextInputEvent = SDL_RegisterEvents(1);
        sRelativeMouseEvent = SDL_RegisterEvents(1);
        SDL_StopTextInput(sWindow);
        SDL_HideCursor();
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(sWindow, &pw, &ph);
        w->width = pw;
        w->height = ph;
#ifdef _WIN32
        void *handle = SDL_GetPointerProperty(SDL_GetWindowProperties(sWindow), SDL_PROP_WINDOW_WIN32_HWND_POINTER,
                                              nullptr);
#elif defined(__linux__)
        void *handle = sWindow;
#else
        SDL_MetalView view = SDL_Metal_CreateView(sWindow);
        void *handle = view ? SDL_Metal_GetLayer(view) : nullptr;
        if (!handle)
            Log("[window] could not create a Metal layer: %s", SDL_GetError());
        SDL_RaiseWindow(sWindow);
        if (void *nsWindow = SDL_GetPointerProperty(SDL_GetWindowProperties(sWindow), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER,
                                                    nullptr))
            Log("[window] Cocoa window number %ld",
                ((long (*)(void *, SEL))objc_msgSend)(nsWindow, sel_registerName("windowNumber")));
#endif
        Log("[window] SDL %d.%d.%d window %dx%d (handle %p)", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_MICRO_VERSION,
            pw, ph, handle);
        {
            std::lock_guard lock(m);
            w->nativeHandle = handle;
            ready = true;
        }
        cv.notify_all();
        SDL_Event ev;
        while (SDL_WaitEvent(&ev))
            HandleEvent(ev);
        Log("[window] SDL_WaitEvent failed: %s", SDL_GetError());
    };
#ifdef _WIN32
    std::thread(run).detach();
#else
    RunOnHostMainThread(run);
#endif
    std::unique_lock lock(m);
    cv.wait(lock, [&] { return ready; });
    return w;
}

int GameWindowWidth(GameWindow *window) { return window ? window->width.load() : 0; }
int GameWindowHeight(GameWindow *window) { return window ? window->height.load() : 0; }
GameWindow *MainGameWindow() { return sGameWindow; }

double HostDisplayScale() {
#ifndef __APPLE__
    return 1.0;
#else
    double scale = 1.0;
    if (CGDisplayModeRef mode = CGDisplayCopyDisplayMode(CGMainDisplayID())) {
        const size_t points = CGDisplayModeGetWidth(mode), pixels = CGDisplayModeGetPixelWidth(mode);
        if (points > 0 && pixels > points)
            scale = (double)pixels / (double)points;
        CGDisplayModeRelease(mode);
    }
    return scale;
#endif
}

namespace {
std::mutex sSurfaceMutex;
std::condition_variable sSurfaceCv;
bool sSurfacePresented = false;
}

void MarkAppSurfacePresented() {
    {
        std::lock_guard lock(sSurfaceMutex);
        if (sSurfacePresented)
            return;
        sSurfacePresented = true;
    }
    Log("[window] the app is presenting on its surface");
    sSurfaceCv.notify_all();
}

bool WaitForAppSurface(unsigned long timeoutMs) {
    std::unique_lock lock(sSurfaceMutex);
    return sSurfaceCv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [] { return sSurfacePresented; });
}

void SetMouseLock(int mode) {
    if (!sWindow)
        return;
    SDL_Event ev{};
    ev.type = sRelativeMouseEvent;
    ev.user.code = mode;
    SDL_PushEvent(&ev);
}

namespace {
std::mutex sMainTaskMutex;
std::condition_variable sMainTaskCv;
std::deque<std::function<void()>> sMainTasks;
}

void RunOnHostMainThread(std::function<void()> task) {
    {
        std::lock_guard lock(sMainTaskMutex);
        sMainTasks.push_back(std::move(task));
    }
    sMainTaskCv.notify_all();
}

void RunHostMainLoop() {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock lock(sMainTaskMutex);
            sMainTaskCv.wait(lock, [] { return !sMainTasks.empty(); });
            task = std::move(sMainTasks.front());
            sMainTasks.pop_front();
        }
        task();
    }
}

void SetTextInputActive(bool active) {
    if (!sWindow)
        return;
    SDL_Event ev{};
    ev.type = sTextInputEvent;
    ev.user.code = active;
    SDL_PushEvent(&ev);
}

}
