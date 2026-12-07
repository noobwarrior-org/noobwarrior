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
// File: Input.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Forwards window input to the engine's input natives. The window
//              thread only queues events; a runtime thread with bionic thread
//              state delivers them, since engine code cannot run on a plain
//              Win32 thread.
#include "Input.h"
#include "Bionic/Bionic.h"
#include "ElfImage.h"
#include "Jni.h"
#include "Runtime.h"
#include "Window.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>

namespace NoobWarrior::Android {

namespace {

std::mutex sMutex;
std::condition_variable sCv;
std::deque<InputEvent> sQueue;
ElfImage *sImage = nullptr;

std::mutex sTextMutex;
std::atomic<bool> sTextActive{false};
int64_t sTextBox = 0;
bool sTextMultiline = false;
std::string sText;

int32_t Utf16Length(const std::string &s) {
    int32_t n = 0;
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xc0) != 0x80)
            n += c >= 0xf0 ? 2 : 1;
    }
    return n;
}

void PopCodepoint(std::string &s) {
    while (!s.empty()) {
        unsigned char c = (unsigned char)s.back();
        s.pop_back();
        if ((c & 0xc0) != 0x80)
            break;
    }
}

void EndTextInput() {
    {
        std::lock_guard lock(sTextMutex);
        sTextActive = false;
        sTextBox = 0;
    }
    SetTextInputActive(false);
}

void RegisterKeyboardMethods() {
    const char *cls = "com/roblox/engine/jni/NativeGLJavaInterface";
    RegisterJavaMethod(cls, "showKeyboard", "(JZ[BLcom/roblox/engine/jni/model/NativeTextBoxInfo;)V",
                       [](JObject *, const std::vector<JValue> &args) {
                           std::lock_guard lock(sTextMutex);
                           sTextBox = args.size() > 0 ? args[0].i : 0;
                           JObject *bytes = args.size() > 2 ? args[2].l : nullptr;
                           sText = bytes ? std::string(bytes->bytes.begin(), bytes->bytes.end()) : std::string();
                           JObject *info = args.size() > 3 ? args[3].l : nullptr;
                           sTextMultiline = false;
                           if (info)
                               if (auto it = info->fields.find("multiline"); it != info->fields.end())
                                   sTextMultiline = it->second.i != 0;
                           sTextActive = true;
                           Log("[input] showKeyboard textBox=%llx multiline=%d text=\"%s\"", (unsigned long long)sTextBox,
                               sTextMultiline, sText.c_str());
                           SetTextInputActive(true);
                           return JValue{};
                       });
    RegisterJavaMethod(cls, "hideKeyboard", "()V", [](JObject *, const std::vector<JValue> &) {
        Log("[input] hideKeyboard");
        EndTextInput();
        return JValue{};
    });
}

using MoveFn = SYSV void (*)(void *, JObject *, float, float, float, float);
using ButtonFn = SYSV void (*)(void *, JObject *, float, float, uint8_t, int32_t);
using WheelFn = SYSV void (*)(void *, JObject *, float, float, float);
using KeyFn = SYSV void (*)(void *, JObject *, uint8_t, int32_t, int32_t, uint8_t);
using PassTextFn = SYSV void (*)(void *, JObject *, int64_t, JObject *, uint8_t, int32_t);
using ReturnPressedFn = SYSV void (*)(void *, JObject *, int64_t);
using SyncTextFn = SYSV void (*)(void *, JObject *, JObject *, int32_t);
using PadConnectFn = SYSV void (*)(void *, JObject *, int32_t, int32_t);
using PadDisconnectFn = SYSV void (*)(void *, JObject *, int32_t);
using PadButtonFn = SYSV void (*)(void *, JObject *, int32_t, int32_t, int32_t);
using PadAxisFn = SYSV void (*)(void *, JObject *, int32_t, int32_t, float, float, float);
using PadKeySupportFn = SYSV void (*)(void *, JObject *, int32_t, int32_t, uint8_t, int32_t);
using PadMotionSupportFn = SYSV void (*)(void *, JObject *, int32_t, int32_t, int32_t, uint8_t, int32_t);

const int32_t kGamepadKeys[] = {96, 97, 99, 100, 102, 103, 104, 105, 106, 107, 108, 109, 110, 19, 20, 21, 22};
const int32_t kGamepadAxes[] = {0, 1, 11, 14, 17, 18};

// UserInputService.MouseBehavior: 0 default, 1 lock center, 2 lock current
// position. The only native query, nativeGetMainWindowIsMouseLockedCenter,
// reports just "== 1", so the field it reads is located from that export's
// code (a singleton getter call, then [[obj + a] + b]) and read directly.
struct MouseBehaviorReader {
    SYSV uint8_t *(*getter)(int32_t) = nullptr;
    int32_t outer = 0, inner = 0;
    int Read() const {
        if (!getter)
            return 0;
        for (int32_t context : {3, 4}) {
            uint8_t *obj = getter(context);
            uint8_t *state = obj ? *(uint8_t **)(obj + outer) : nullptr;
            if (int mode = state ? *(int32_t *)(state + inner) : 0)
                return mode;
        }
        return 0;
    }
};

#if defined(__aarch64__)
const uint32_t *BranchTarget(const uint32_t *at) {
    int32_t imm = (int32_t)(*at << 6) >> 6;
    return at + imm;
}

MouseBehaviorReader FindMouseBehavior() {
    MouseBehaviorReader r;
    auto *ex = (const uint32_t *)sImage->FindExport(
        "Java_com_roblox_engine_jni_NativeInputInterface_nativeGetMainWindowIsMouseLockedCenter");
    const uint32_t *calls[2] = {};
    int found = 0;
    for (int i = 0; ex && i < 24 && found < 2; i++)
        if ((ex[i] & 0xfc000000u) == 0x94000000u)
            calls[found++] = BranchTarget(&ex[i]);
    if (found < 2 || calls[0][0] != 0x52800080u || (calls[0][1] & 0xfc000000u) != 0x14000000u) {
        Log("[input] mouse behavior query not recognised (%p); right-click camera lock unavailable", (const void *)ex);
        return r;
    }
    const uint32_t *query = calls[1];
    int objectReg = -1;
    for (int i = 0; i < 24; i++) {
        const uint32_t insn = query[i];
        if (objectReg < 0 && (insn & 0xffc003e0u) == (0xf9400000u | (19u << 5))) {
            objectReg = (int)(insn & 31);
            r.outer = (int32_t)(((insn >> 10) & 0xfff) * 8);
        } else if (objectReg >= 0 && (insn & 0xffc00000u) == 0xb9400000u && (int)((insn >> 5) & 31) == objectReg) {
            r.inner = (int32_t)(((insn >> 10) & 0xfff) * 4);
            r.getter = (SYSV uint8_t *(*)(int32_t))BranchTarget(&calls[0][1]);
            Log("[input] mouse behavior is at [[object + 0x%x] + 0x%x]", r.outer, r.inner);
            return r;
        }
    }
    Log("[input] mouse behavior field not recognised (%p); right-click camera lock unavailable", (const void *)query);
    return r;
}
#else
MouseBehaviorReader FindMouseBehavior() {
    MouseBehaviorReader r;
    auto *ex = (uint8_t *)sImage->FindExport(
        "Java_com_roblox_engine_jni_NativeInputInterface_nativeGetMainWindowIsMouseLockedCenter");
    auto target = [](uint8_t *call) { return call + 5 + *(int32_t *)(call + 1); };
    if (!ex || ex[0x1c] != 0xe8 || ex[0x24] != 0xe8) {
        Log("[input] mouse behavior query not recognised (%p: %02x %02x); right-click camera lock unavailable",
            (void *)ex, ex ? ex[0x1c] : 0, ex ? ex[0x24] : 0);
        return r;
    }
    uint8_t *query = target(ex + 0x24);
    static const uint8_t kLoadObject[3] = {0x49, 0x8b, 0x86}, kLoadMode[3] = {0x44, 0x8b, 0xb0};
    if (memcmp(query + 0x1b, kLoadObject, 3) != 0 || memcmp(query + 0x22, kLoadMode, 3) != 0) {
        Log("[input] mouse behavior field not recognised (%p: %02x %02x %02x / %02x %02x %02x); right-click camera "
            "lock unavailable", (void *)query, query[0x1b], query[0x1c], query[0x1d], query[0x22], query[0x23], query[0x24]);
        return r;
    }
    r.getter = (SYSV uint8_t *(*)(int32_t))target(ex + 0x1c);
    r.outer = *(int32_t *)(query + 0x1e);
    r.inner = *(int32_t *)(query + 0x25);
    return r;
}
#endif

SYSV void *InputThread(void *) {
    void *env = CurrentJniEnv();
    JObject *input = FindJavaClass("com/roblox/engine/jni/NativeInputInterface");
    JObject *gl = FindJavaClass("com/roblox/engine/jni/NativeGLInterface");
    auto move = (MoveFn)sImage->FindExport("Java_com_roblox_engine_jni_NativeInputInterface_nativePassMouseMove");
    auto button = (ButtonFn)sImage->FindExport("Java_com_roblox_engine_jni_NativeInputInterface_nativePassMouseButton");
    auto wheel = (WheelFn)sImage->FindExport("Java_com_roblox_engine_jni_NativeInputInterface_nativePassMouseWheel");
    auto key = (KeyFn)sImage->FindExport("Java_com_roblox_engine_jni_NativeGLInterface_nativePassKeyEvent");
    auto export_ = [](const char *name) { return sImage->FindExport(std::string("Java_com_roblox_engine_jni_NativeInputInterface_") + name); };
    auto padConnect = (PadConnectFn)export_("nativeGamepadConnectEventWithGamepadType");
    auto padDisconnect = (PadDisconnectFn)export_("nativeGamepadDisconnectEvent");
    auto padButton = (PadButtonFn)export_("nativeGamepadButtonEvent");
    auto padAxis = (PadAxisFn)export_("nativeGamepadAxisEvent");
    auto padKeySupport = (PadKeySupportFn)export_("nativeSetGamepadSupportedKeyWithGamepadType");
    auto padMotionSupport = (PadMotionSupportFn)export_("nativeSetGamepadSupportedMotionWithGamepadType");
    auto passText = (PassTextFn)sImage->FindExport("Java_com_roblox_engine_jni_NativeGLInterface_nativePassText");
    auto syncText =(SyncTextFn)sImage->FindExport("Java_com_roblox_engine_jni_NativeGLInterface_syncTextboxTextAndCursorPosition2");
    auto returnPressed =
        (ReturnPressedFn)sImage->FindExport("Java_com_roblox_engine_jni_NativeGLInterface_nativeReturnPressedFromOnScreenKeyboard");
    auto sendText = [&](bool commit) {
        int64_t box;
        std::string text;
        {
            std::lock_guard lock(sTextMutex);
            box = sTextBox;
            text = sText;
        }
        if (box && syncText)
            syncText(env, gl, NewJavaString(text), Utf16Length(text));
        if (box && passText)
            passText(env, gl, box, NewJavaString(text), commit, Utf16Length(text));
        return box;
    };
    Log("[input] delivering input (move=%p button=%p wheel=%p key=%p)", (void *)move, (void *)button, (void *)wheel,
        (void *)key);
    MouseBehaviorReader mouseBehavior = FindMouseBehavior();
    int lockMode = 0;
    auto syncMouseLock = [&] {
        const int wanted = mouseBehavior.Read();
        if (wanted != lockMode) {
            lockMode = wanted;
            Log("[input] mouse behavior %d", lockMode);
            SetMouseLock(lockMode);
        }
    };
    for (;;) {
        InputEvent e;
        {
            std::unique_lock lock(sMutex);
            while (!sCv.wait_for(lock, std::chrono::milliseconds(50), [] { return !sQueue.empty(); })) {
                lock.unlock();
                syncMouseLock();
                lock.lock();
            }
            e = sQueue.front();
            sQueue.pop_front();
        }
        switch (e.type) {
        case InputEvent::Type::Move: if (move) move(env, input, e.x, e.y, e.dx, e.dy); break;
        case InputEvent::Type::Button: if (button) button(env, input, e.x, e.y, e.pressed, e.button); break;
        case InputEvent::Type::Wheel: if (wheel) wheel(env, input, e.x, e.y, e.dy); break;
        case InputEvent::Type::Key: if (key) key(env, gl, e.pressed, e.scanCode, e.keyCode, e.repeat); break;
        case InputEvent::Type::Text: {
            {
                std::lock_guard lock(sTextMutex);
                if (!sTextActive)
                    break;
                for (char c : e.text)
                    if (c != '\r' && (c != '\n' || sTextMultiline))
                        sText += c;
            }
            sendText(false);
            break;
        }
        case InputEvent::Type::TextEdit: {
            bool multiline;
            {
                std::lock_guard lock(sTextMutex);
                if (!sTextActive)
                    break;
                multiline = sTextMultiline;
                if (e.keyCode == 67)
                    PopCodepoint(sText);
                else if (e.keyCode == 66 && multiline)
                    sText += '\n';
            }
            if (e.keyCode == 67 || (e.keyCode == 66 && multiline)) {
                sendText(false);
                break;
            }
            int64_t box = sendText(true);
            if (e.keyCode == 66 && box && returnPressed)
                returnPressed(env, gl, box);
            EndTextInput();
            break;
        }
        case InputEvent::Type::GamepadConnect:
            Log("[input] gamepad %d connected (type %d)", e.device, e.button);
            if (padKeySupport)
                for (int32_t k : kGamepadKeys)
                    padKeySupport(env, input, e.device, k, 1, e.button);
            if (padMotionSupport) {
                for (int32_t a : kGamepadAxes)
                    padMotionSupport(env, input, e.device, a, -1, 1, e.button);
                for (int32_t a : {15, 16}) {
                    padMotionSupport(env, input, e.device, a, -1, 0, e.button);
                    padMotionSupport(env, input, e.device, a, 1, 0, e.button);
                }
            }
            if (padConnect) padConnect(env, input, e.device, e.button);
            break;
        case InputEvent::Type::GamepadDisconnect: if (padDisconnect) padDisconnect(env, input, e.device); break;
        case InputEvent::Type::GamepadButton: if (padButton) padButton(env, input, e.device, e.button, e.pressed); break;
        case InputEvent::Type::GamepadAxis: if (padAxis) padAxis(env, input, e.device, e.button, e.x, e.y, e.dx); break;
        }
        syncMouseLock();
    }
}

}

bool TextInputActive() { return sTextActive; }

std::string TextInputText() {
    std::lock_guard lock(sTextMutex);
    return sText;
}

void StartInputThread(ElfImage &image) {
    sImage = &image;
    RegisterKeyboardMethods();
    StartElfThread(&InputThread, nullptr, 1 << 20);
}

void PushInput(const InputEvent &event) {
    {
        std::lock_guard lock(sMutex);
        if (event.type == InputEvent::Type::GamepadAxis)
            for (auto it = sQueue.rbegin(); it != sQueue.rend() && it->type == InputEvent::Type::GamepadAxis; ++it)
                if (it->device == event.device && it->button == event.button) {
                    *it = event;
                    return;
                }
        if (event.type == InputEvent::Type::Move && !sQueue.empty() && sQueue.back().type == InputEvent::Type::Move) {
            InputEvent &last = sQueue.back();
            last.dx += event.dx;
            last.dy += event.dy;
            last.x = event.x;
            last.y = event.y;
            return;
        }
        sQueue.push_back(event);
    }
    sCv.notify_one();
}

}
