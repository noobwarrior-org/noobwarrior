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
// File: Permissions.cpp
// Started by: Hattozo
// Started on: 12/3/2026
// Description: Answers the app's PermissionsProtocol requests in place of the
//              Java side. Voice chat waits for this answer before starting.
#include "Permissions.h"
#include "Bionic/Bionic.h"
#include "ElfImage.h"
#include "Jni.h"
#include "Runtime.h"

#include <string>

namespace NoobWarrior::Android {

namespace {

using SubscribeFn = SYSV JObject *(*)(void *, JObject *, JObject *, JObject *, JObject *, uint8_t);
using PublishFn = SYSV void (*)(void *, JObject *, JObject *, JObject *, JObject *, int32_t, JObject *);

const char *kCallbackClass = "com/roblox/universalapp/messagebus/NewRawCallback";
PublishFn sPublish = nullptr;

struct Reply {
    std::string method;
    std::string params;
};

// Only the microphone is granted.
std::string Missing(const std::string &params) {
    std::string out;
    for (const char *p : {"CAMERA_ACCESS", "CONTACTS_ACCESS", "LOCAL_NETWORK", "POST_NOTIFICATIONS", "WRITE_MEDIA_STORAGE"}) {
        if (params.find(p) == std::string::npos)
            continue;
        out += out.empty() ? "\"" : ",\"";
        out += p;
        out += '"';
    }
    return out;
}

std::string Answer(const std::string &method, const std::string &params) {
    if (method == "HasPermissions" || method == "PermissionsRequest") {
        std::string missing = Missing(params);
        return std::string("{\"status\":\"") + (missing.empty() ? "AUTHORIZED" : "DENIED") +
               "\",\"missingPermissions\":[" + missing + "]}";
    }
    if (method == "SupportsPermissions")
        return R"({"permissions":["MICROPHONE_ACCESS"]})";
    if (method == "ShouldShowPermissionUpsell" || method == "ShouldShowRequestPermissionRationale")
        return R"({"hiddenUpsellPermissions":[],"upsellStatus":"HIDE"})";
    if (method == "GetPushNotificationsEnabled")
        return R"({"enabled":false})";
    return R"({"status":"FAILED"})";
}

// Reply on a separate thread, like the Java side would.
SYSV void *ReplyThread(void *arg) {
    auto *reply = (Reply *)arg;
    std::string json = Answer(reply->method, reply->params);
    Log("[permissions] %s %s -> %s", reply->method.c_str(), reply->params.c_str(), json.c_str());
    sPublish(CurrentJniEnv(), NewJavaObject("com/roblox/universalapp/messagebus/MessageBus"),
             NewJavaString("PermissionsProtocol"), NewJavaString(reply->method), NewJavaString(json), 0,
             NewJavaString("{}"));
    delete reply;
    return nullptr;
}

}

void AnswerPermissionRequests(ElfImage &image) {
    const char *prefix = "Java_com_roblox_universalapp_messagebus_MessageBus_";
    auto subscribe = (SubscribeFn)image.FindExport(std::string(prefix) + "doSubscribeProtocolMethodRequestRaw");
    sPublish = (PublishFn)image.FindExport(std::string(prefix) + "publishProtocolMethodResponseRaw");
    if (!subscribe || !sPublish) {
        Log("[permissions] MessageBus protocol symbols are missing");
        return;
    }
    RegisterJavaMethod(kCallbackClass, "run", "(Ljava/lang/String;)V", [](JObject *self, const std::vector<JValue> &args) {
        std::string params = !args.empty() && args[0].l ? args[0].l->text : std::string();
        StartElfThread(&ReplyThread, new Reply{self->text, params}, 1 << 18);
        return JValue{};
    });
    void *env = CurrentJniEnv();
    JObject *bus = NewJavaObject("com/roblox/universalapp/messagebus/MessageBus");
    for (const char *method : {"HasPermissions", "PermissionsRequest", "SupportsPermissions", "ShouldShowPermissionUpsell",
                               "ShouldShowRequestPermissionRationale", "OpenNotificationSettings",
                               "GetPushNotificationsEnabled"}) {
        JObject *callback = NewJavaObject(kCallbackClass);
        callback->text = method;
        subscribe(env, bus, NewJavaString("PermissionsProtocol"), NewJavaString(method), callback, 0);
    }
    Log("[permissions] answering PermissionsProtocol requests");
}

}
