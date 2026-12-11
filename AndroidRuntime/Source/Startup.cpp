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
// File: Startup.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Replays what the Java MainGameActivity does when the Android
//              client starts: asset manager setup, GameActivity native init,
//              asset path, global init, client settings and app bridge init.
#include "Startup.h"
#include "ElfImage.h"
#include "Jni.h"
#include "Runtime.h"

#include <cstring>
#include <filesystem>
#include <fstream>

#include "Platform.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif
#include "Bionic/Bionic.h"
#include "Graphics/Gles.h"
#include "Window.h"
#include "Audio.h"
#include "GameLaunch.h"
#include "Input.h"
#include "Permissions.h"

namespace NoobWarrior::Android {

namespace {

constexpr const char *kPackageData = "/data/user/0/com.roblox.client";

template <typename R, typename... Args> R CallNative(ElfImage &image, const char *symbol, Args... args) {
    auto fn = (SYSV R(*)(Args...))image.FindExport(symbol);
    if (!fn) {
        Log("[startup] %s is not exported", symbol);
        if constexpr (!std::is_void_v<R>)
            return R{};
        else
            return;
    }
    Log("[startup] -> %s", symbol);
    if constexpr (std::is_void_v<R>) {
        fn(args...);
        Log("[startup] <- %s", symbol);
    } else {
        R r = fn(args...);
        Log("[startup] <- %s", symbol);
        return r;
    }
}

JObject *Str(const std::string &s) { return NewJavaString(s); }

// Replayed on resize; must run on an ELF thread.
struct ResizeState {
    ElfImage *image;
    JObject *glClass;
    JObject *surface;
    JObject *platformParams;
    JObject *activity;
    int64_t handle;
    JObject *configuration;
    JObject *metrics;
    std::atomic<int> width, height;
    std::atomic<bool> busy {false};
};
ResizeState *sResize = nullptr;

struct ObjectBuilder {
    JObject *object;
    explicit ObjectBuilder(const char *cls) : object(NewJavaObject(cls)) {}
    ObjectBuilder &S(const char *name, const std::string &v) { object->fields[name] = JValue::Object(Str(v)); return *this; }
    ObjectBuilder &I(const char *name, int64_t v) { object->fields[name] = JValue::Int(v); return *this; }
    ObjectBuilder &F(const char *name, double v) { object->fields[name] = JValue::Double(v); return *this; }
    ObjectBuilder &O(const char *name, JObject *v) { object->fields[name] = JValue::Object(v); return *this; }
    operator JObject *() const { return object; }
};

constexpr const char *kAssetContent = "/data/app/com.roblox.client/assets/content";

#ifdef _WIN32
std::string EmulatorGet(const char *path, const char *host, unsigned long *statusOut) {
    const char *port = getenv("NW_EMU_HTTP_PORT");
    *statusOut = 0;
    if (!port)
        return {};
    std::string body;
    DWORD status = 0, statusSize = sizeof(status);
    const std::wstring widePath(path, path + strlen(path));
    const char *token = getenv("NW_SESSION_TOKEN");
    const std::string hostHeader = std::string("Host: ") + host + "\r\n" +
                                   (token && *token ? std::string("Cookie: .ROBLOSECURITY=") + token + "\r\n" : "");
    const std::wstring wideHost(hostHeader.begin(), hostHeader.end());
    HINTERNET session = WinHttpOpen(L"noobWarrior", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET connection = session ? WinHttpConnect(session, L"127.0.0.1", (INTERNET_PORT)atoi(port), 0) : nullptr;
    HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", widePath.c_str(), nullptr,
                                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0)
                                   : nullptr;
    if (request &&
        WinHttpSendRequest(request, wideHost.c_str(), (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr) &&
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &statusSize, WINHTTP_NO_HEADER_INDEX) &&
        status == 200) {
        for (;;) {
            DWORD available = 0, read = 0;
            if (!WinHttpQueryDataAvailable(request, &available) || !available)
                break;
            const size_t at = body.size();
            body.resize(at + available);
            if (!WinHttpReadData(request, body.data() + at, available, &read))
                break;
            body.resize(at + read);
        }
    }
    for (HINTERNET h : {request, connection, session})
        if (h)
            WinHttpCloseHandle(h);
    *statusOut = status;
    return body;
}
#else
std::string EmulatorGet(const char *path, const char *host, unsigned long *statusOut) {
    const char *port = getenv("NW_EMU_HTTP_PORT");
    *statusOut = 0;
    if (!port)
        return {};
    std::string body;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)atoi(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    timeval timeout{10, 0};
    if (s >= 0) {
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
#ifdef SO_NOSIGPIPE
        int one = 1;
        setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    }
    if (s >= 0 && connect(s, (sockaddr *)&addr, sizeof(addr)) == 0) {
        const char *token = getenv("NW_SESSION_TOKEN");
        const std::string cookie = token && *token ? std::string("Cookie: .ROBLOSECURITY=") + token + "\r\n" : "";
        const std::string request = std::string("GET ") + path + " HTTP/1.0\r\nHost: " + host + "\r\n" + cookie +
                                    "Connection: close\r\n\r\n";
        if (send(s, request.data(), request.size(), 0) == (ssize_t)request.size()) {
            std::string response;
            char buf[16384];
            ssize_t n;
            while ((n = recv(s, buf, sizeof(buf), 0)) > 0)
                response.append(buf, (size_t)n);
            const size_t headerEnd = response.find("\r\n\r\n");
            if (response.rfind("HTTP/", 0) == 0 && headerEnd != std::string::npos) {
                const size_t space = response.find(' ');
                *statusOut = strtoul(response.c_str() + space + 1, nullptr, 10);
                if (*statusOut == 200)
                    body = response.substr(headerEnd + 4);
            }
        }
    }
    if (s >= 0)
        close(s);
    return body;
}
#endif

std::string FetchEmulatorSettings() {
    unsigned long status = 0;
    std::string body = EmulatorGet("/v2/settings/application/AndroidApp", "clientsettingscdn.roblox.com", &status);
    if (body.find("\"applicationSettings\"") == std::string::npos) {
        Log("[startup] could not load AndroidApp settings from the emulator (status %lu, %zu bytes)", status,
            body.size());
        return {};
    }
    Log("[startup] loaded %zu bytes of AndroidApp settings from the emulator", body.size());
    return body;
}

struct LocalUser {
    int64_t id = 0;
    std::string name, displayName;
};

LocalUser sLocalUser;

std::string JsonString(const std::string &json, const char *key) {
    const std::string needle = std::string("\"") + key + "\":\"";
    const size_t at = json.find(needle);
    if (at == std::string::npos)
        return {};
    std::string out;
    for (size_t i = at + needle.size(); i < json.size() && json[i] != '"'; i++) {
        if (json[i] == '\\' && i + 1 < json.size())
            i++;
        out += json[i];
    }
    return out;
}

int64_t JsonInteger(const std::string &json, const char *key) {
    const std::string needle = std::string("\"") + key + "\":";
    const size_t at = json.find(needle);
    return at == std::string::npos ? 0 : strtoll(json.c_str() + at + needle.size(), nullptr, 10);
}

LocalUser FetchLocalUser() {
    unsigned long status = 0;
    const std::string body = EmulatorGet("/v1/users/authenticated", "users.roblox.com", &status);
    LocalUser user;
    user.id = JsonInteger(body, "id");
    user.name = JsonString(body, "name");
    user.displayName = JsonString(body, "displayName");
    if (user.id <= 0) {
        Log("[startup] the emulator did not report a signed-in user (status %lu); the app will ask to sign in", status);
        return {};
    }
    if (user.displayName.empty())
        user.displayName = user.name;
    Log("[startup] signing in as %s (%lld)", user.name.c_str(), (long long)user.id);
    return user;
}

void MergeSettingsEntries(std::string &json, const std::string &entries) {
    const size_t outer = json.rfind('}');
    const size_t inner = outer == std::string::npos || outer == 0 ? std::string::npos : json.rfind('}', outer - 1);
    if (inner == std::string::npos) {
        json = "{\"applicationSettings\":{" + entries + "}}";
        return;
    }
    const size_t last = json.find_last_not_of(" \t\r\n", inner - 1);
    json.insert(inner, (last != std::string::npos && json[last] == '{' ? "" : ",") + entries);
}

}

void RegisterPlatformJava(const StartupOptions &options) {
    JObject *version = FindJavaClass("android/os/Build$VERSION");
    version->fields["SDK_INT"] = JValue::Int(options.sdkVersion);
    version->fields["RELEASE"] = JValue::Object(Str(options.osRelease));
    version->fields["CODENAME"] = JValue::Object(Str("REL"));
    JObject *build = FindJavaClass("android/os/Build");
    for (const char *field : {"MANUFACTURER", "BRAND", "MODEL", "HARDWARE", "BOARD"})
        build->fields[field] = JValue::Object(Str("noobWarrior"));
    for (const char *field : {"DEVICE", "PRODUCT"})
        build->fields[field] = JValue::Object(Str(std::string("noobwarrior_") + kKernelMachine));
    JObject *deviceStatic = ObjectBuilder("com/roblox/engine/jni/model/DeviceStaticParams")
                                .S("osVersion", std::to_string(options.sdkVersion)).S("deviceName", "noobWarrior")
                                .S("appVersion", options.appVersion).S("manufacturer", "noobWarrior")
                                .S("deviceSku", std::string("noobwarrior_") + kKernelMachine).S("appBuildVariant", "googleProdRelease")
                                .I("cpu64Bit", 1).S("socModel", kKernelMachine);
    RegisterJavaMethod("com/roblox/engine/jni/NativeGLJavaInterface", "getDeviceStaticParams",
                       "()Lcom/roblox/engine/jni/model/DeviceStaticParams;",
                       [deviceStatic](JObject *, const std::vector<JValue> &) { return JValue::Object(deviceStatic); });

    sLocalUser = FetchLocalUser();
    const char *user = "com/roblox/engine/jni/user/NativeUserJavaInterface";
    auto string = [&](const char *name, const std::string &value) {
        RegisterJavaMethod(user, name, "()Ljava/lang/String;",
                           [value](JObject *, const std::vector<JValue> &) { return JValue::Object(Str(value)); });
    };
    RegisterJavaMethod(user, "getUserId", "()J",
                       [](JObject *, const std::vector<JValue> &) { return JValue::Int(sLocalUser.id); });
    string("getUsername", sLocalUser.name);
    string("getDisplayName", sLocalUser.displayName);
}

std::string JsonEscape(const std::string &value) {
    std::string out;
    for (char c : value) {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out;
}

void SetStorageValue(std::string &json, const std::string &key, const std::string &value) {
    const std::string entry = "\"" + key + "\":\"" + JsonEscape(value) + "\"";
    const std::string needle = "\"" + key + "\":\"";
    if (size_t at = json.find(needle); at != std::string::npos) {
        size_t end = at + needle.size();
        while (end < json.size() && json[end] != '"')
            end += json[end] == '\\' ? 2 : 1;
        json.replace(at, end + 1 - at, entry);
        return;
    }
    const size_t open = json.find('{');
    const size_t next = open == std::string::npos ? open : json.find_first_not_of(" \t\r\n", open + 1);
    if (next == std::string::npos)
        json = "{" + entry + "}";
    else
        json.insert(open + 1, json[next] == '}' ? entry : entry + ",");
}

void SeedAppStorage() {
    const std::string dir = MapAndroidPath((std::string(kPackageData) + "/files/appData/LocalStorage").c_str());
    const std::string path = dir + "/appStorage.json";
    std::string json;
    {
        std::ifstream in(path, std::ios::binary);
        if (in)
            json.assign(std::istreambuf_iterator<char>(in), {});
    }
    if (json.find("\"SessionWithKeyboardAndMouse\"") == std::string::npos) {
        SetStorageValue(json, "SessionWithKeyboardAndMouse", "True");
        Log("[startup] seeded a keyboard-and-mouse session so the engine starts in keyboard mode");
    }
    if (sLocalUser.id > 0) {
        SetStorageValue(json, "UserId", std::to_string(sLocalUser.id));
        SetStorageValue(json, "Username", sLocalUser.name);
        SetStorageValue(json, "DisplayName", sLocalUser.displayName);
    }
    std::filesystem::create_directories(dir);
    std::ofstream(path, std::ios::binary) << json;
}

void InstallCertificateBundle() {
    std::string source = MapAndroidPath("/data/app/com.roblox.client/assets/ssl/cacert.pem");
    std::ifstream in(source, std::ios::binary);
    if (!in) {
        Log("[startup] no bundled cacert.pem in the APK assets");
        return;
    }
    std::string bundle((std::istreambuf_iterator<char>(in)), {});
    if (const char *extra = getenv("NW_EXTRA_CA")) {
        std::ifstream ex(extra, std::ios::binary);
        if (ex) {
            bundle += '\n';
            bundle.append(std::istreambuf_iterator<char>(ex), std::istreambuf_iterator<char>());
            Log("[startup] appended %s to the certificate bundle", extra);
        }
    }
    for (const char *rel : {"exe", "exe/ssl"}) {
        std::string dir = MapAndroidPath((std::string(kPackageData) + "/files/" + rel).c_str());
        std::filesystem::create_directories(dir);
        std::ofstream(dir + "/cacert.pem", std::ios::binary) << bundle;
    }
}

void RunStartup(ElfImage &image, const StartupOptions &options) {
    void *env = CurrentJniEnv();
    InstallCertificateBundle();
    SeedAppStorage();
    RegisterAudioMethods();
    JObject *platformParams = ObjectBuilder("com/roblox/engine/jni/model/PlatformParams")
                                  .S("assetFolderPath", kAssetContent).F("dpiScale", HostDisplayScale()).I("isTouchDevice", 0);
    JObject *assetManager = NewJavaObject("android/content/res/AssetManager");
    JObject *activity = NewJavaObject("com/roblox/client/startup/MainGameActivity");
    const double density = HostDisplayScale();
    const int dpi = (int)(160 * density);
    Log("[startup] display density %.2f (%d dpi)", density, dpi);
    JObject *configuration = ObjectBuilder("android/content/res/Configuration")
                                 .I("densityDpi", dpi).F("fontScale", 1.0)
                                 .I("screenWidthDp", (int64_t)(options.width / density))
                                 .I("screenHeightDp", (int64_t)(options.height / density))
                                 .I("smallestScreenWidthDp", (int64_t)(options.height / density))
                                 .I("orientation", 2).I("uiMode", 0x21).I("touchscreen", 1).I("keyboard", 2)
                                 .I("keyboardHidden", 1).I("hardKeyboardHidden", 1).I("navigation", 1)
                                 .I("screenLayout", 0x24);
    JObject *metrics = ObjectBuilder("android/util/DisplayMetrics")
                           .F("density", density).I("densityDpi", dpi).F("scaledDensity", density)
                           .I("widthPixels", options.width).I("heightPixels", options.height).F("xdpi", dpi).F("ydpi", dpi);
    JObject *resources = ObjectBuilder("android/content/res/Resources").O("displayMetrics", metrics)
                             .O("configuration", configuration);
    for (const char *cls : {"com/roblox/client/startup/MainGameActivity", "android/content/Context", "android/app/Activity"})
        RegisterJavaMethod(cls, "getResources", "()Landroid/content/res/Resources;",
                           [resources](JObject *, const std::vector<JValue> &) { return JValue::Object(resources); });
    JObject *physical = ObjectBuilder("android/graphics/Point").I("x", 344).I("y", 194);
    for (const char *cls : {"", "com/roblox/engine/jni/NativeGLJavaInterface"})
        RegisterJavaMethod(cls, "getScreenPhysicalSizeInMillimeters", "(Landroid/content/Context;)Landroid/graphics/Point;",
                           [physical](JObject *, const std::vector<JValue> &) { return JValue::Object(physical); });
    PrepareMainLooper();

    CallNative<void>(image, "Java_com_roblox_client_JNIAAssetManagerSetup_initNative", env,
                     FindJavaClass("com/roblox/client/JNIAAssetManagerSetup"), assetManager);

    CallNative<void>(image, "Java_com_roblox_engine_jni_NativeSettingsInterface_nativeSetBaseUrl", env,
                     FindJavaClass("com/roblox/engine/jni/NativeSettingsInterface"), Str(options.baseUrl),
                     Str(options.apiBaseUrl));

    int64_t handle = CallNative<int64_t>(image, "Java_com_google_androidgamesdk_GameActivity_initializeNativeCode", env,
                                         activity, Str(std::string(kPackageData) + "/files"),
                                         Str("/sdcard/Android/obb/com.roblox.client"),
                                         Str("/sdcard/Android/data/com.roblox.client/files"), assetManager,
                                         (JObject *)nullptr, configuration);
    Log("[startup] GameActivity native handle 0x%llx", (unsigned long long)handle);
    if (!WaitForAppThreadLooper(15000))
        Log("[startup] android_main never reached its looper");
    else
        Log("[startup] android_main is running");

    JObject *startupClass = FindJavaClass("com/roblox/client/startup/MainGameActivity");
    CallNative<void>(image, "Java_com_roblox_client_startup_MainGameActivity_nativeSetAssetPath", env, startupClass,
                     Str("/data/app/com.roblox.client/assets/content"));

    JObject *glClass = FindJavaClass("com/roblox/engine/jni/NativeGLInterface");
    CallNative<void>(image, "Java_com_roblox_engine_jni_NativeGLInterface_nativeGameGlobalInit", env, glClass);

    std::string settingsJson = FetchEmulatorSettings();
    if (settingsJson.empty())
        settingsJson = options.clientSettingsJson;
    const std::string entries = "\"DFFlagHttpUseEmbeddedCaCerts\":\"False\",\"FFlagSlowDownRendering\":\"False\",\"FFlagVideoCaptureUseNewService6\":\"False\",\"FFlagVideoCaptureSelfTest\":\"False\",\"FFlagAssetProviderUseAssetDeliveryV3\":\"False\",\"FFlagVideo2YcbcrSamplerFallback\":\"True\",\"DFFlagVideo2YcbcrSamplerFallback\":\"True\",\"FFlagAutomaticDRSDisableHighDPIFramebufferHalving5\":\"False\"";
    MergeSettingsEntries(settingsJson, entries);
    Log("[startup] client settings overrides: %s", entries.c_str());
    int32_t settings = CallNative<int32_t>(image, "Java_com_roblox_engine_jni_NativeGLInterface_nativeInitClientSettings",
                                           env, glClass, Str(settingsJson), Str("{}"),
                                           Str("GoogleAndroidApp"));
    Log("[startup] nativeInitClientSettings returned %d", settings);

    CallNative<JObject *>(image, "Java_com_roblox_client_flags_FlagJniInterface_nativeInitializeNativeFlags", env,
                          FindJavaClass("com/roblox/client/flags/FlagJniInterface"),
                          NewJavaObjectArray("java/lang/String", {}));

    JObject *initParams = ObjectBuilder("com/roblox/engine/jni/autovalue/InitParams")
                              .S("baseURL", options.baseUrl).S("userAgent", options.userAgent)
                              .O("platformParams", platformParams).I("isTablet", 0).I("isPotato", 0)
                              .S("buildVariant", "googleProdRelease").I("isVrDevice", 0).I("pioneerPlaceId", 0);
    if (sLocalUser.id > 0) {
        const char *token = getenv("NW_SESSION_TOKEN");
        const std::string cookie = std::string(".ROBLOSECURITY=") + (token && *token ? token : "noobwarrior-local") +
                                   "; domain=.roblox.com; path=/; secure; HttpOnly";
        CallNative<void>(image, "Java_com_roblox_universalapp_cookie_JNICookieManager_setCookie", env,
                         FindJavaClass("com/roblox/universalapp/cookie/JNICookieManager"), Str("https://www.roblox.com"),
                         Str(cookie));
    }
    CallNative<void>(image, "Java_com_roblox_client_startup_MainGameActivity_nativeAppBridgeSetInitParams", env,
                     startupClass, initParams);
    CallNative<void>(image, "Java_com_roblox_engine_jni_NativeGLInterface_nativeAppBridgeV2InitWithParams", env, glClass,
                     initParams);

    GameWindow *window = CreateGameWindow(options.width, options.height);
    JObject *surface = NewJavaObject("android/view/Surface");
    surface->fields["nwWindow"].i = (int64_t)(uintptr_t)window;

    JObject *view = NewJavaObject("android/view/View");
    JObject *startAppParams = ObjectBuilder("com/roblox/engine/jni/autovalue/StartAppParams")
                                  .O("platformParams", platformParams)
                                  .O("surface", nullptr)
                                  .S("appStarterScript", "LuaAppStarterScript").I("appUserId", sLocalUser.id).I("isUnder13", 0)
                                  .S("username", sLocalUser.name).I("membershipType", 0).S("selectedTheme", "dark")
                                  .S("appParams", "{\"launchMode\":\"normal\",\"placeId\":0}")
                                  .S("appParamsJson", "{}").S("launchParams", "")
                                  .O("activity", activity).O("robloxActivity", activity).O("mainActivity", activity)
                                  .O("context", activity).O("applicationContext", activity)
                                  .O("assetManager", assetManager).O("assets", assetManager)
                                  .O("window", NewJavaObject("android/view/Window"))
                                  .O("display", NewJavaObject("android/view/Display"))
                                  .O("surfaceHolder", NewJavaObject("android/view/SurfaceHolder"))
                                  .O("view", view).O("decorView", view).O("rootView", view);
    CallNative<void>(image, "Java_com_roblox_engine_jni_NativeGLInterface_nativeAppBridgeV2StartAppWithParams", env,
                     glClass, startAppParams);

    Log("[startup] reached the end of the scripted startup");
    const char *username = getenv("NW_USERNAME");
    InitializeGameLaunch({&image, glClass, surface, platformParams, activity, username ? username : ""});
    SubscribeToExperienceLaunches();
    AnswerPermissionRequests(image);
    const char *ga = "com/google/androidgamesdk/GameActivity";
    auto lifecycle = [&](const char *name) {
        auto fn = (SYSV void (*)(void *, JObject *, int64_t))FindNativeMethod(ga, name);
        Log("[startup] GameActivity.%s", name);
        if (fn) fn(env, activity, handle);
    };
    lifecycle("onStartNative");
    lifecycle("onResumeNative");
    CallNative<void>(image, "Java_com_roblox_engine_jni_NativeGLInterface_updateAppUISizes", env, glClass,
                     GameWindowWidth(window), GameWindowHeight(window), (int32_t)0, (int32_t)0, (int32_t)0);
    CallNative<void>(image, "Java_com_roblox_engine_jni_NativeGLInterface_nativeAppBridgeV2UpdateSurfaceAppWithPlatformParams",
                     env, glClass, surface, platformParams);
    if (auto created = (SYSV void (*)(void *, JObject *, int64_t, JObject *))FindNativeMethod(ga, "onSurfaceCreatedNative")) {
        Log("[startup] GameActivity.onSurfaceCreatedNative");
        created(env, activity, handle, surface);
    }
    if (auto changed = (SYSV void (*)(void *, JObject *, int64_t, JObject *, int32_t, int32_t, int32_t))FindNativeMethod(ga, "onSurfaceChangedNative")) {
        Log("[startup] GameActivity.onSurfaceChangedNative %dx%d", GameWindowWidth(window), GameWindowHeight(window));
        changed(env, activity, handle, surface, 1, GameWindowWidth(window), GameWindowHeight(window));
    }
    if (auto focus = (SYSV void (*)(void *, JObject *, int64_t, uint8_t))FindNativeMethod(ga, "onWindowFocusChangedNative")) {
        Log("[startup] GameActivity.onWindowFocusChangedNative");
        focus(env, activity, handle, 1);
    }
    const char *lc = "Java_com_roblox_universalapp_activitylifecyclecallbacks_JNIActivityLifecycleCallbacks_";
    JObject *callbacks = NewJavaObject("com/roblox/universalapp/activitylifecyclecallbacks/JNIActivityLifecycleCallbacks");
    JObject *activityName = Str("com.roblox.client.startup.MainGameActivity");
    for (const char *step : {"nativeOnPreCreated", "nativeOnCreated", "nativeOnPostCreated", "nativeOnPreStarted",
                             "nativeOnStarted", "nativeOnPostStarted", "nativeOnPreResumed", "nativeOnResumed",
                             "nativeOnPostResumed"})
        CallNative<void>(image, (std::string(lc) + step).c_str(), env, callbacks, activityName);
    CallNative<void>(image, "Java_com_roblox_universalapp_applifecyclenativeadapter_JNIAppLifecycleNativeAdapter_setActive",
                     env, NewJavaObject("com/roblox/universalapp/applifecyclenativeadapter/JNIAppLifecycleNativeAdapter"));
    CallNative<void>(image, "Java_com_roblox_engine_jni_NativeGLInterface_setTaskSchedulerBackgroundMode", env, glClass,
                     (uint8_t)0, Str("onResume"));
    CallNative<void>(image, "Java_com_roblox_engine_jni_NativeReportingInterface_applicationForegrounded", env,
                     FindJavaClass("com/roblox/engine/jni/NativeReportingInterface"));
    sResize = new ResizeState{&image, glClass, surface, platformParams, activity, handle, configuration, metrics,
                              GameWindowWidth(window), GameWindowHeight(window)};

    GameLaunchRequest join;
    if (const char *place = getenv("NW_PLACE_ID"))
        join.placeId = strtoll(place, nullptr, 10);
    if (join.placeId > 0) {
        StartElfThread(
            [](void *p) SYSV -> void * {
                auto *r = (GameLaunchRequest *)p;
                if (!WaitForAppSurface(60000))
                    Log("[startup] the app never presented; launching the game anyway");
                SleepMs(1000);
                LaunchGame(*r);
                delete r;
                return nullptr;
            },
            new GameLaunchRequest(join), 1 << 20);
    }

    StartInputThread(image);
    Log("[startup] running the main thread looper");
    RunMainLooper();
}

void NotifySurfaceResized(int width, int height) {
    ResizeState *state = sResize;
    if (!state || width <= 0 || height <= 0)
        return;
    state->width = width;
    state->height = height;
    if (state->busy.exchange(true))
        return;
    StartElfThread(
        [](void *p) SYSV -> void * {
            auto *s = (ResizeState *)p;
            for (;;) {
                const int w = s->width, h = s->height;
                Log("[startup] surface resized to %dx%d", w, h);
                const char *ga = "com/google/androidgamesdk/GameActivity";
                const double density = s->metrics->fields["density"].d > 0 ? s->metrics->fields["density"].d : 1.0;
                s->configuration->fields["screenWidthDp"].i = (int64_t)(w / density);
                s->configuration->fields["screenHeightDp"].i = (int64_t)(h / density);
                s->configuration->fields["smallestScreenWidthDp"].i = (int64_t)(std::min(w, h) / density);
                s->metrics->fields["widthPixels"].i = w;
                s->metrics->fields["heightPixels"].i = h;
                if (auto changed = (SYSV void (*)(void *, JObject *, int64_t, JObject *, int32_t, int32_t,
                                                  int32_t))FindNativeMethod(ga, "onSurfaceChangedNative"))
                    changed(CurrentJniEnv(), s->activity, s->handle, s->surface, 1, w, h);
                CallNative<void>(*s->image, "Java_com_roblox_engine_jni_NativeGLInterface_updateAppUISizes",
                                 CurrentJniEnv(), s->glClass, w, h, (int32_t)0, (int32_t)0, (int32_t)0);
                CallNative<void>(*s->image,
                                 "Java_com_roblox_engine_jni_NativeGLInterface_nativeAppBridgeV2UpdateSurfaceAppWithPlatformParams",
                                 CurrentJniEnv(), s->glClass, s->surface, s->platformParams);
                s->busy = false;
                if (s->width == w && s->height == h)
                    return nullptr;
                if (s->busy.exchange(true))
                    return nullptr;
            }
        },
        sResize, 1 << 20);
}

}
