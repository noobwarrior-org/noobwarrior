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
// File: HttpServer.cpp
// Started by: Hattozo
// Started on: 3/10/2025
// Description: A HTTP server.
#include <NoobWarrior/HttpServer/Base/HttpServer.h>
#include <NoobWarrior/HttpServer/Base/RootHandler.h>
#include <NoobWarrior/HttpServer/Base/TestHandler.h>
#include <NoobWarrior/FileSystem/OverlayFileSystem.h>
#include <NoobWarrior/FileSystem/StdFileSystem.h>
#include <NoobWarrior/FileSystem/ZipFileSystem.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Macros.h>
#include <NoobWarrior/Log.h>

#include <openssl/ssl.h>
#include <openssl/err.h>

#include <event2/http.h>
#include <event2/buffer.h>
#include <event2/bufferevent_ssl.h>

using namespace NoobWarrior;

static bufferevent* bevcb(struct event_base *base, void *arg) {
    bufferevent* r;
    if (arg == nullptr) {
        r = bufferevent_socket_new(base, -1, BEV_OPT_CLOSE_ON_FREE);
    } else {
        SSL_CTX* ssl_ctx = static_cast<SSL_CTX*>(arg);
        // glad this is built-in
        r = bufferevent_openssl_socket_new(base, -1, SSL_new(ssl_ctx), BUFFEREVENT_SSL_ACCEPTING, BEV_OPT_CLOSE_ON_FREE);
    }
    return r;
}

// Example taken from https://linux.die.net/man/3/ssl_ctx_set_default_passwd_cb
static int pem_passwd_cb(char *buf, int size, int rwflag, void *password)
{
    strncpy(buf, (char *)(password), size);
    buf[size - 1] = '\0';
    return(strlen(buf));
}

HttpServer::HttpServer(Core *core, std::string logName) :
    mRunning(false),
    mLogName(std::move(logName)),
    mCore(core),
    mServer(nullptr),
    mVfs(new OverlayFileSystem()),

    mSslCtx(nullptr),
    mServerSecure(nullptr),
    mRunningSecure(false),
    
    mRootHandler(this),
    mTestHandler(),
    mWasmClientHandler(this)
{}

HttpServer::~HttpServer() {
    HttpServer::Stop();
    HttpServer::StopSecure();
    NOOBWARRIOR_FREE_PTR(mVfs)
}

static void CFuncToObjectFuncHandler(struct evhttp_request *req, void *userdata) {
    auto tuple = static_cast<std::tuple<Handler*, void*>*>(userdata);
    Handler* handler = std::get<0>(*tuple);
    void* data = std::get<1>(*tuple);
    handler->OnRequest(req, data);
}

void HttpServer::SetupHandlers() {
    SetRequestHandler(nullptr, &mRootHandler);
    SetRequestHandler("/test", &mTestHandler);
    SetRequestHandler("/wasm-client-stub.js", &mWasmClientHandler);
    SetRequestHandler("/wasm-client/*", &mWasmClientHandler);
    SetRequestHandler("/wasm-proxy/*", &mWasmClientHandler);
}

void HttpServer::ApplyHandlersToServer(evhttp *server) {
    for (const auto &entry : mStoredHandlers) {
        if (!entry.uri)
            evhttp_set_gencb(server, CFuncToObjectFuncHandler, entry.raw);
    }
}

int HttpServer::Start(uint16_t port) {
    if (mRunning)
        return 0;

    if (mCore->GetRegistry()->GetKeyValue<bool>("debug.capture_http_traffic").value_or(false))
        mTrafficRecorder.SetEnabled(true);

    mPreStartSignal.Fire(false); // We're passing "false" because this is the insecure variant of the server
    mServer = evhttp_new(mCore->GetEventBase());
    evhttp_set_allowed_methods(mServer, EVHTTP_REQ_GET | EVHTTP_REQ_POST | EVHTTP_REQ_HEAD |
        EVHTTP_REQ_PUT | EVHTTP_REQ_DELETE | EVHTTP_REQ_OPTIONS | EVHTTP_REQ_PATCH);
    evhttp_bind_socket(mServer, "0.0.0.0", port);

    if (!mHandlersSetUp) {
        SetupHandlers();
        mHandlersSetUp = true;
    } else {
        ApplyHandlersToServer(mServer);
    }

    mCore->Out(mLogName, "Started HTTP server on port {}", port);
    mRunning = true;
    mPostStartSignal.Fire(false); // We're passing "false" because this is the insecure variant of the server
    return 1;
}

int HttpServer::Stop() {
    if (!mRunning)
        return 0;

    mPreStopSignal.Fire(false); // We're passing "false" because this is the insecure variant of the server
    mRunning = false;
    mCore->Out(mLogName, "Stopping HTTP server...");

    evhttp_free(mServer);
    mServer = nullptr;
    if (!mRunningSecure) {
        mTrafficRecorder.ResetInFlight();
        HandlerUserdata.clear();
        mStoredHandlers.clear();
        mHandlersSetUp = false;
    }
    mPostStopSignal.Fire(false); // We're passing "false" because this is the insecure variant of the server
    return 1;
}

// do this so that studio doesnt send a http/2 connection that evhttp can't parse.
static int HttpServerAlpnSelectCb(SSL*, const unsigned char** out, unsigned char* outlen,
                                  const unsigned char* in, unsigned int inlen, void*) {
    const unsigned char* h11 = nullptr;
    for (unsigned int i = 0; i < inlen;) {
        unsigned int len = in[i];
        if (i + 1 + len > inlen) break;
        const unsigned char* p = in + i + 1;
        if (len == 8 && p[0]=='h'&&p[1]=='t'&&p[2]=='t'&&p[3]=='p'&&p[4]=='/'&&p[5]=='1'&&p[6]=='.'&&p[7]=='1')
            h11 = p;
        i += 1 + len;
    }
    static const unsigned char kH11[8] = { 'h','t','t','p','/','1','.','1' };
    *out = h11 ? h11 : kH11;
    *outlen = 8;
    return SSL_TLSEXT_ERR_OK;
}

bool HttpServer::SetTlsCertificatePaths(std::filesystem::path certificate, std::filesystem::path key) {
    if (mRunningSecure || certificate.empty() != key.empty())
        return false;
    mCertificatePath = std::move(certificate);
    mPrivateKeyPath = std::move(key);
    return true;
}

int HttpServer::StartSecure(uint16_t port) {
    if (mRunningSecure)
        return 0;

    if (mCore->GetRegistry()->GetKeyValue<bool>("debug.capture_http_traffic").value_or(false))
        mTrafficRecorder.SetEnabled(true);

    mPreStartSignal.Fire(true); // We're passing "true" because this is the secure variant of the server

    if (mSslCtx == nullptr) {
        mSslCtx = SSL_CTX_new(TLS_server_method());
        if (!mSslCtx) {
            mCore->Out(mLogName, "Failed to initialize OpenSSL context");
            return -1;
        }

        SSL_CTX_set_alpn_select_cb(mSslCtx, HttpServerAlpnSelectCb, nullptr); // force HTTP/1.1 (evhttp can't do h2)

        const auto directory = mCore->GetUserDataDir() / NW_PATH_SSL;
        const auto certPath = mCertificatePath.empty() ? directory / "cert.pem" : mCertificatePath;
        const auto keyPath = mPrivateKeyPath.empty() ? directory / "key.pem" : mPrivateKeyPath;
        const auto certificate = certPath.u8string();
        const auto key = keyPath.u8string();
        if (!SSL_CTX_use_certificate_chain_file(mSslCtx, reinterpret_cast<const char *>(certificate.c_str()))) {
            mCore->Out(mLogName, "OpenSSL could not load the TLS certificate chain from {}", certPath.string());
            SSL_CTX_free(mSslCtx);
            mSslCtx = nullptr;
            return -2;
        }
        if (!SSL_CTX_use_PrivateKey_file(mSslCtx, reinterpret_cast<const char *>(key.c_str()), SSL_FILETYPE_PEM) ||
            !SSL_CTX_check_private_key(mSslCtx)) {
            mCore->Out(mLogName, "OpenSSL could not load a matching TLS key from {}", keyPath.string());
            SSL_CTX_free(mSslCtx);
            mSslCtx = nullptr;
            return -3;
        }
    }

    mServerSecure = evhttp_new(mCore->GetEventBase());
    evhttp_set_allowed_methods(mServerSecure, EVHTTP_REQ_GET | EVHTTP_REQ_POST | EVHTTP_REQ_HEAD |
        EVHTTP_REQ_PUT | EVHTTP_REQ_DELETE | EVHTTP_REQ_OPTIONS | EVHTTP_REQ_PATCH);
    if (evhttp_bind_socket(mServerSecure, "0.0.0.0", port) != 0) {
        mCore->Out(mLogName, "Failed to bind HTTPS port {}", port);
        evhttp_free(mServerSecure);
        mServerSecure = nullptr;
        SSL_CTX_free(mSslCtx);
        mSslCtx = nullptr;
        return -4;
    }
    evhttp_set_bevcb(mServerSecure, bevcb, mSslCtx);

    if (!mHandlersSetUp) {
        SetupHandlers();
        mHandlersSetUp = true;
    } else {
        ApplyHandlersToServer(mServerSecure);
    }

    mCore->Out(mLogName, "Started HTTPS server on port {}", port);
    mRunningSecure = true;
    mPostStartSignal.Fire(true); // We're passing "true" because this is the secure variant of the server
    return 1;
}

int HttpServer::StopSecure() {
    if (!mRunningSecure)
        return 0;

    if (mSslCtx != nullptr) {
        SSL_CTX_free(mSslCtx);
        mSslCtx = nullptr;
    }

    /*if (mEcKeyPair != nullptr) {
        EVP_PKEY_free(mEcKeyPair);
        mEcKeyPair = nullptr;
    }*/

    mPreStopSignal.Fire(true); // We're passing "true" because this is the secure variant of the server
    mRunningSecure = false;
    mCore->Out(mLogName, "Stopping HTTPS server...");

    evhttp_free(mServerSecure);
    mServerSecure = nullptr;
    if (!mRunning) {
        mTrafficRecorder.ResetInFlight();
        HandlerUserdata.clear();
        mStoredHandlers.clear();
        mHandlersSetUp = false;
    }
    mPostStopSignal.Fire(true); // We're passing "true" because this is the secure variant of the server
    return 1;
}

void HttpServer::SetRequestHandler(const char *uri, Handler *handler, void *userdata) {
    if (handler != nullptr)
        handler->mCore = mCore;

    // allocate on heap so the pointer remains valid when libevent fires the callback later
    auto handler_userdata_pair = std::make_unique<std::tuple<Handler*, void*>>(handler, userdata);
    auto *raw = handler_userdata_pair.get();
    HandlerUserdata.push_back(std::move(handler_userdata_pair));
    mStoredHandlers.push_back({uri ? std::optional<std::string>(uri) : std::nullopt, raw});
    if (uri == nullptr) {
        if (mServer != nullptr)
            evhttp_set_gencb(mServer, CFuncToObjectFuncHandler, static_cast<void*>(raw));
        if (mServerSecure != nullptr)
            evhttp_set_gencb(mServerSecure, CFuncToObjectFuncHandler, static_cast<void*>(raw));
    }
}

const std::map<std::string, std::string>& HttpServer::GetRouteParams() const {
    return mRouteParams;
}

std::string HttpServer::GetRouteParam(const std::string &name) const {
    auto it = mRouteParams.find(name);
    return it == mRouteParams.end() ? std::string() : it->second;
}

VirtualFileSystem::Response HttpServer::MountVolume(const std::string &root, const Url &urlPath) {
    mCore->Out(mLogName, "Mounting {} to volume {}", urlPath.Resolve(), root);
    std::unique_ptr<VirtualFileSystem> vfs;
    std::filesystem::path path = urlPath.ResolveAsLocalPath(mCore);
    if (path.extension().compare(".zip") == 0) {
        vfs = std::make_unique<ZipFileSystem>(path);
    } else vfs = std::make_unique<StdFileSystem>(path);
    VirtualFileSystem *mounted = vfs.get();
    const VirtualFileSystem::Response res = mVfs->Mount(root, std::move(vfs));
    if (res == VirtualFileSystem::Response::Success)
        mVolumes.push_back({ root, urlPath.Resolve(), mounted });
    return res;
}

VirtualFileSystem::Response HttpServer::UnmountVolume(const std::string &root, const Url &urlPath) {
    const std::string url = urlPath.Resolve();
    const auto it = std::find_if(mVolumes.rbegin(), mVolumes.rend(), [&](const MountedVolume &volume) {
        return volume.root == root && volume.url == url;
    });
    if (it == mVolumes.rend())
        return VirtualFileSystem::Response::NotFound;
    const VirtualFileSystem::Response res = mVfs->Unmount(it->vfs);
    mVolumes.erase(std::next(it).base());
    return res;
}

LuaSignal* HttpServer::GetPreStartSignal() {
    return &mPreStartSignal;
}

LuaSignal* HttpServer::GetPreStopSignal() {
    return &mPreStopSignal;
}

LuaSignal* HttpServer::GetPostStartSignal() {
    return &mPostStartSignal;
}

LuaSignal* HttpServer::GetPostStopSignal() {
    return &mPostStopSignal;
}

LuaSignal* HttpServer::GetOnRequestSignal() {
    return &mOnRequestSignal;
}

bool HttpServer::IsRunning() {
    return mRunning || mRunningSecure;
}

Core *HttpServer::GetCore() {
    return mCore;
}

OverlayFileSystem* HttpServer::GetVfs() {
    return mVfs;
}

TrafficRecorder *HttpServer::GetTrafficRecorder() {
    return &mTrafficRecorder;
}

std::string HttpServer::RegisterWasmProxySession(const std::string &host, uint16_t port, const std::string &cookie) {
    return mWasmClientHandler.RegisterProxySession(host, port, cookie);
}

uint64_t HttpServer::AddLuaRouteHandler(std::string route, sol::protected_function callback) {
    const uint64_t id = mNextRouteHandlerId++;
    mLuaRouteHandlers.push_back({id, std::move(route), std::move(callback)});
    return id;
}

void HttpServer::RemoveLuaRouteHandler(uint64_t id) {
    std::erase_if(mLuaRouteHandlers, [id](const LuaRouteHandler &handler) { return handler.id == id; });
}
