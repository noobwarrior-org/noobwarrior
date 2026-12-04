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
// File: GameLaunch.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: The Java half of joining an experience.
#include "GameLaunch.h"
#include "Bionic/Bionic.h"
#include "ElfImage.h"
#include "Jni.h"
#include "Runtime.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace NoobWarrior::Android {

namespace {

GameLaunchContext sContext;
JObject *sLaunchConnection = nullptr;
std::atomic<bool> sInGame{false};
std::atomic<bool> sLeaving{false};
std::mutex sLeaveMutex;
std::condition_variable sLeaveCv;
bool sLeft = false;

void SignalGameLeft(const char *how) {
    Log("[game] %s", how);
    {
        std::lock_guard lock(sLeaveMutex);
        sLeft = true;
    }
    sLeaveCv.notify_all();
}

SYSV void *LeaveThread(void *) {
    using LeaveFn = SYSV void (*)(void *, JObject *);
    auto leave = (LeaveFn)sContext.image->FindExport("Java_com_roblox_engine_jni_NativeGLInterface_nativeAppBridgeV2LeaveGame");
    if (leave) {
        Log("[game] leaving the game before exit");
        leave(CurrentJniEnv(), sContext.glClass);
        std::unique_lock lock(sLeaveMutex);
        if (!sLeaveCv.wait_for(lock, std::chrono::seconds(3), [] { return sLeft; }))
            Log("[game] timed out waiting for the engine to leave");
        lock.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    Log("[game] exiting");
    FlushLog();
    std::_Exit(0);
}

size_t FindKey(const std::string &json, const char *key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string::npos) {
        size_t p = pos + needle.size();
        while (p < json.size() && isspace((unsigned char)json[p]))
            p++;
        if (p < json.size() && json[p] == ':') {
            p++;
            while (p < json.size() && isspace((unsigned char)json[p]))
                p++;
            return p;
        }
        pos = p;
    }
    return std::string::npos;
}

void ReadString(const std::string &json, const char *key, std::string &out) {
    size_t p = FindKey(json, key);
    if (p == std::string::npos || p >= json.size())
        return;
    if (json[p] != '"') {
        size_t end = json.find_first_of(",}", p);
        std::string raw = json.substr(p, end == std::string::npos ? std::string::npos : end - p);
        while (!raw.empty() && isspace((unsigned char)raw.back()))
            raw.pop_back();
        if (raw != "null")
            out = raw;
        return;
    }
    std::string value;
    for (size_t i = p + 1; i < json.size() && json[i] != '"'; i++) {
        if (json[i] == '\\' && i + 1 < json.size()) {
            char c = json[++i];
            value += c == 'n' ? '\n' : c == 't' ? '\t' : c;
        } else {
            value += json[i];
        }
    }
    out = value;
}

void ReadInteger(const std::string &json, const char *key, int64_t &out) {
    std::string raw;
    ReadString(json, key, raw);
    if (!raw.empty())
        out = strtoll(raw.c_str(), nullptr, 10);
}

int32_t JoinRequestType(const GameLaunchRequest &r) {
    if (r.conversationId > 0) return 6;
    if (r.userId > 0) return 1;
    if (!r.accessCode.empty() || !r.linkCode.empty()) return 2;
    if (!r.gameInstanceId.empty()) return 3;
    if (!r.reservedServerAccessCode.empty()) return 8;
    return 0;
}

JObject *BuildStartGameParams(const GameLaunchRequest &r) {
    JObject *p = NewJavaObject("com/roblox/engine/jni/autovalue/StartGameParams");
    auto s = [&](const char *name, const std::string &v) { p->fields[name] = JValue::Object(NewJavaString(v)); };
    auto i = [&](const char *name, int64_t v) { p->fields[name] = JValue::Int(v); };
    p->fields["surface"] = JValue::Object(sContext.surface);
    p->fields["platformParams"] = JValue::Object(sContext.platformParams);
    p->fields["deviceParams"] = JValue::Object(nullptr);
    p->fields["vrContext"] = JValue::Object(nullptr);
    i("placeId", r.placeId);
    i("userId", r.userId);
    i("conversationId", r.conversationId);
    i("referredByPlayerId", r.referredByPlayerId);
    i("joinRequestType", JoinRequestType(r));
    i("isUnder13", 0);
    s("accessCode", r.accessCode);
    s("callId", r.callId);
    s("linkCode", r.linkCode);
    s("reservedServerAccessCode", r.reservedServerAccessCode);
    s("gameId", r.gameInstanceId);
    s("username", sContext.username);
    s("referralPage", r.referralPage);
    s("launchData", r.launchData);
    s("gameJoinContext", r.gameJoinContext);
    s("eventId", r.eventId);
    s("joinAttemptId", r.joinAttemptId);
    s("joinAttemptOrigin", r.joinAttemptOrigin);
    s("isoContext", r.isoContext);
    return p;
}

SYSV void *LaunchThread(void *arg) {
    auto *request = (GameLaunchRequest *)arg;
    void *env = CurrentJniEnv();
    ElfImage &image = *sContext.image;
    Log("[game] launching place %lld (join type %d, game \"%s\")", (long long)request->placeId,
        JoinRequestType(*request), request->gameInstanceId.c_str());
    using StartFn = SYSV int32_t (*)(void *, JObject *, JObject *);
    using SurfaceFn = SYSV void (*)(void *, JObject *, JObject *, JObject *, JObject *);
    using BackgroundFn = SYSV void (*)(void *, JObject *, uint8_t, JObject *);
    auto start = (StartFn)image.FindExport("Java_com_roblox_engine_jni_NativeGLInterface_nativeAppBridgeV2StartGameWithParam");
    auto surface = (SurfaceFn)image.FindExport(
        "Java_com_roblox_engine_jni_NativeGLInterface_nativeAppBridgeV2UpdateSurfaceGameWithPlatformParams");
    auto background =
        (BackgroundFn)image.FindExport("Java_com_roblox_engine_jni_NativeGLInterface_setTaskSchedulerBackgroundMode");
    if (!start) {
        Log("[game] nativeAppBridgeV2StartGameWithParam is not exported");
        delete request;
        return nullptr;
    }
    if (background)
        background(env, sContext.glClass, 0, NewJavaString("onResume"));
    int32_t result = start(env, sContext.glClass, BuildStartGameParams(*request));
    Log("[game] nativeAppBridgeV2StartGameWithParam returned %d", result);
    sInGame = true;
    if (surface) {
        surface(env, sContext.glClass, sContext.surface, sContext.platformParams, sContext.activity);
        Log("[game] game surface attached");
    }
    delete request;
    return nullptr;
}

}

bool ParseGameLaunchJson(const std::string &json, GameLaunchRequest &r) {
    ReadInteger(json, "placeId", r.placeId);
    ReadInteger(json, "userId", r.userId);
    ReadInteger(json, "conversationId", r.conversationId);
    ReadInteger(json, "referredByPlayerId", r.referredByPlayerId);
    ReadString(json, "gameInstanceId", r.gameInstanceId);
    ReadString(json, "accessCode", r.accessCode);
    ReadString(json, "linkCode", r.linkCode);
    ReadString(json, "reservedServerAccessCode", r.reservedServerAccessCode);
    ReadString(json, "callId", r.callId);
    ReadString(json, "referralPage", r.referralPage);
    ReadString(json, "launchData", r.launchData);
    ReadString(json, "eventId", r.eventId);
    ReadString(json, "gameJoinContext", r.gameJoinContext);
    ReadString(json, "joinAttemptId", r.joinAttemptId);
    ReadString(json, "joinAttemptOrigin", r.joinAttemptOrigin);
    ReadString(json, "isoContext", r.isoContext);
    return r.placeId > 0;
}

void InitializeGameLaunch(const GameLaunchContext &context) {
    sContext = context;
    const char *cls = "com/roblox/engine/jni/NativeGLJavaInterface";
    RegisterJavaMethod(cls, "gameDidLeave", "()V", [](JObject *, const std::vector<JValue> &) {
        SignalGameLeft("engine left the game");
        return JValue{};
    });
    RegisterJavaMethod(cls, "exitGameWithError", "(I)V", [](JObject *, const std::vector<JValue> &args) {
        Log("[game] exitGameWithError(%d)", args.empty() ? 0 : (int)args[0].i);
        SignalGameLeft("engine left the game with an error");
        return JValue{};
    });
}

void LeaveGameAndExit() {
    if (sLeaving.exchange(true))
        return;
    if (!sInGame || !sContext.image) {
        FlushLog();
        std::_Exit(0);
    }
    StartElfThread(&LeaveThread, nullptr, 1 << 20);
}

void LaunchGame(const GameLaunchRequest &request) {
    if (!sContext.image) {
        Log("[game] launch requested before the runtime was ready");
        return;
    }
    StartElfThread(&LaunchThread, new GameLaunchRequest(request), 1 << 20);
}

void SubscribeToExperienceLaunches() {
    ElfImage &image = *sContext.image;
    void *env = CurrentJniEnv();
    using GetIdFn = SYSV JObject *(*)(void *, JObject *);
    using SubscribeFn = SYSV JObject *(*)(void *, JObject *, JObject *, JObject *, uint8_t);
    auto getId = (GetIdFn)image.FindExport("Java_com_roblox_universalapp_experience_JNIExperienceProtocol_getLaunchId");
    auto subscribe = (SubscribeFn)image.FindExport("Java_com_roblox_universalapp_messagebus_MessageBus_doSubscribeRaw");
    if (!getId || !subscribe) {
        Log("[game] experience launch MessageBus symbols are missing");
        return;
    }
    JObject *id = getId(env, FindJavaClass("com/roblox/universalapp/experience/JNIExperienceProtocol"));
    const char *callbackClass = "com/roblox/universalapp/messagebus/RawCallback";
    RegisterJavaMethod(callbackClass, "run", "(Ljava/lang/String;)V", [](JObject *, const std::vector<JValue> &args) {
        std::string json = !args.empty() && args[0].l ? args[0].l->text : std::string();
        Log("[game] experience launch message: %s", json.c_str());
        GameLaunchRequest request;
        if (ParseGameLaunchJson(json, request))
            LaunchGame(request);
        else
            Log("[game] launch message has no placeId");
        return JValue{};
    });
    JObject *bus = NewJavaObject("com/roblox/universalapp/messagebus/MessageBus");
    sLaunchConnection = subscribe(env, bus, id, NewJavaObject(callbackClass), 0);
    Log("[game] subscribed to experience launches on \"%s\" (connection %p)", id ? id->text.c_str() : "",
        (void *)sLaunchConnection);
}

}
