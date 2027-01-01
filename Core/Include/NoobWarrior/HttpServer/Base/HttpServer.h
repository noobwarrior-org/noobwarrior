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
// File: HttpServer.h
// Started by: Hattozo
// Started on: 3/10/2025
// Description:
#pragma once
#include "Handler.h"
#include "RootHandler.h"
#include "TestHandler.h"
#include "TrafficRecorder.h"
#include "WasmClientHandler.h"

#include <NoobWarrior/Lua/LuaSignal.h>
#include <NoobWarrior/Url.h>
#include <NoobWarrior/FileSystem/OverlayFileSystem.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <memory>
#include <tuple>
#include <map>

#include <evhttp.h>
#include <filesystem>
#include <openssl/ssl.h>
#include <nlohmann/json_fwd.hpp>

#define NOOBWARRIOR_SET_URI(uri, handler)
#define NOOBWARRIOR_LINK_URI_TO_TEMPLATE(uri, fileName) SetRequestHandler(uri, mWebHandler.get(), (void*)fileName);

namespace NoobWarrior { class Core; }
namespace NoobWarrior {
class HttpServer {
    friend class RootHandler;
    friend class WebHandler;
public:
    enum class Response {
        Failed,
        Success
    };

    HttpServer(Core *core, std::string logName = "HttpServer");
    virtual ~HttpServer();
    
    virtual int Start(uint16_t port);
    virtual int Stop();

    bool SetTlsCertificatePaths(std::filesystem::path certificate, std::filesystem::path key);
    virtual int StartSecure(uint16_t port);
    virtual int StopSecure();

    bool        IsRunning();
    void        SetRequestHandler(const char *uri, Handler *handler, void *userdata = nullptr);
    // Returns an id for RemoveLuaRouteHandler.
    uint64_t    AddLuaRouteHandler(std::string route, sol::protected_function callback);
    void        RemoveLuaRouteHandler(uint64_t id);
    std::weak_ptr<void> GetLifetimeToken() const { return mLifetime; }
    
    const std::map<std::string, std::string>& GetRouteParams() const;
    std::string GetRouteParam(const std::string &name) const;

    VirtualFileSystem::Response MountVolume(const std::string &root, const Url &urlPath);
    VirtualFileSystem::Response UnmountVolume(const std::string &root, const Url &urlPath);

    LuaSignal* GetPreStartSignal();
    LuaSignal* GetPreStopSignal();
    LuaSignal* GetPostStartSignal();
    LuaSignal* GetPostStopSignal();
    LuaSignal* GetOnRequestSignal();

    Core *GetCore();
    OverlayFileSystem* GetVfs();
    TrafficRecorder *GetTrafficRecorder();

    std::string RegisterWasmProxySession(const std::string &host, uint16_t port, const std::string &cookie);

protected:
    virtual void SetupHandlers();
    bool mRunning;

    // This is used in logging.
    std::string mLogName;
    
    Core *mCore;
    // Declared before the evhttp servers so ~TrafficRecorder runs after Stop()/StopSecure().
    TrafficRecorder mTrafficRecorder;
    evhttp* mServer;
    OverlayFileSystem* mVfs;

    std::filesystem::path mCertificatePath;
    std::filesystem::path mPrivateKeyPath;
    SSL_CTX* mSslCtx;
    evhttp* mServerSecure;
    bool mRunningSecure;

    //////////////// Handlers ////////////////
    RootHandler mRootHandler;
    TestHandler mTestHandler;
    WasmClientHandler mWasmClientHandler;

    std::vector<std::unique_ptr<std::tuple<Handler*, void*>>> HandlerUserdata;

    bool mHandlersSetUp { false };

    struct StoredHandler {
        std::optional<std::string> uri;
        std::tuple<Handler*, void*>* raw;
    };
    std::vector<StoredHandler> mStoredHandlers;
    void ApplyHandlersToServer(evhttp *server);

    // Set by RootHandler when a :param route matches, read back via GetRouteParam(s).
    std::map<std::string, std::string> mRouteParams;

    struct MountedVolume {
        std::string root;
        std::string url;
        VirtualFileSystem *vfs;
    };
    std::vector<MountedVolume> mVolumes;
    std::shared_ptr<void> mLifetime { std::make_shared<char>() };

    struct LuaRouteHandler {
        uint64_t id;
        std::string route;
        sol::protected_function callback;
    };
    std::vector<LuaRouteHandler> mLuaRouteHandlers;
    uint64_t mNextRouteHandlerId { 1 };

    ////////////// Signals ////////////////
    LuaSignal mPreStartSignal;
    LuaSignal mPreStopSignal;
    LuaSignal mPostStartSignal;
    LuaSignal mPostStopSignal;
    LuaSignal mOnRequestSignal;
};
}