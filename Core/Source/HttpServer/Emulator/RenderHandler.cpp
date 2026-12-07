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
// File: RenderHandler.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Rendered avatar and asset images for the website.
#include <NoobWarrior/HttpServer/Emulator/RenderHandler.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/HttpServer/Emulator/AvatarAppearance.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/Render/RenderService.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstring>

using namespace NoobWarrior;

std::shared_ptr<DeferredReply> DeferredReply::Begin(evhttp_request *req) {
    auto reply = std::make_shared<DeferredReply>();
    reply->mReq = req;
    reply->mConn = evhttp_request_get_connection(req);
    if (reply->mConn)
        evhttp_connection_set_closecb(reply->mConn, &DeferredReply::OnClose, reply.get());
    return reply;
}

void DeferredReply::OnClose(evhttp_connection *, void *arg) {
    static_cast<DeferredReply *>(arg)->mConnected = false;
}

bool DeferredReply::Finish() {
    if (mSent)
        return false;
    mSent = true;
    if (!mConnected)
        return false;
    if (mConn)
        evhttp_connection_set_closecb(mConn, nullptr, nullptr);
    return true;
}

void DeferredReply::SendPng(const std::vector<unsigned char> &png, const char *cacheControl) {
    if (!Finish())
        return;
    evkeyvalq *headers = evhttp_request_get_output_headers(mReq);
    evhttp_add_header(headers, "Content-Type", "image/png");
    evhttp_add_header(headers, "X-Content-Type-Options", "nosniff");
    evhttp_add_header(headers, "Cache-Control", cacheControl);
    evbuffer *buf = evbuffer_new();
    evbuffer_add(buf, png.data(), png.size());
    evhttp_send_reply(mReq, HTTP_OK, nullptr, buf);
    evbuffer_free(buf);
}

void DeferredReply::SendJson(const std::string &json, const char *cacheControl) {
    if (!Finish())
        return;
    evkeyvalq *headers = evhttp_request_get_output_headers(mReq);
    evhttp_add_header(headers, "Content-Type", "application/json; charset=utf-8");
    evhttp_add_header(headers, "X-Content-Type-Options", "nosniff");
    evhttp_add_header(headers, "Cache-Control", cacheControl);
    evbuffer *buf = evbuffer_new();
    evbuffer_add(buf, json.data(), json.size());
    evhttp_send_reply(mReq, HTTP_OK, nullptr, buf);
    evbuffer_free(buf);
}

void DeferredReply::SendError(int code, const char *reason) {
    if (!Finish())
        return;
    evhttp_send_error(mReq, code, reason);
}

namespace {
std::string Query(const char *uri, const char *key) {
    std::string out;
    evkeyvalq query;
    if (uri && Handler::ParseQuery(uri, &query) == 0) {
        if (const char *v = evhttp_find_header(&query, key))
            out = v;
        evhttp_clear_headers(&query);
    }
    return out;
}

int SizeParam(const char *uri, int fallback) {
    std::string s = Query(uri, "size");
    // Accept both "420" and Roblox's "420x420".
    if (auto x = s.find('x'); x != std::string::npos)
        s.resize(x);
    const int v = s.empty() ? fallback : std::atoi(s.c_str());
    return std::clamp(v > 0 ? v : fallback, 48, 1024);
}

Render::AvatarView ViewParam(const char *uri) {
    const std::string v = Query(uri, "view");
    return v == "headshot" || v == "head" || v == "bust" ? Render::AvatarView::Headshot : Render::AvatarView::FullBody;
}

std::optional<AuthUtil::SessionUser> SessionOf(Core *core, evhttp_request *req) {
    const char *cookie = evhttp_find_header(evhttp_request_get_input_headers(req), "Cookie");
    const std::string token = AuthUtil::ExtractCookieValue(cookie, ".ROBLOSECURITY");
    if (token.empty())
        return std::nullopt;
    Registry *reg = core->GetRegistry();
    const int64_t ttl = reg ? reg->GetKeyValue<int64_t>("emu.auth.session_ttl_days").value_or(30) * 86400 : 0;
    return AuthUtil::ResolveSessionUser(core->GetEmuDbManager(), reg, token, ttl);
}
}

RenderHandler::RenderHandler(ServerEmulator *emu) : mEmu(emu) {}

void RenderHandler::OnRequest(evhttp_request *req, void *) {
    const char *uri = evhttp_request_get_uri(req);
    std::string path = uri ? uri : "";
    if (auto q = path.find('?'); q != std::string::npos)
        path.resize(q);
    if (mEmu->GetCore()->GetRenderService() == nullptr) {
        evhttp_send_error(req, 503, "Rendering is unavailable");
        return;
    }
    if (path.ends_with("/asset"))
        ServeAsset(req);
    else if (path.ends_with("/avatar-scene"))
        ServeAvatarScene(req);
    else
        ServeAvatar(req);
}

void RenderHandler::ServeAvatar(evhttp_request *req) {
    Core *core = mEmu->GetCore();
    const char *uri = evhttp_request_get_uri(req);
    const Render::AvatarView view = ViewParam(uri);
    const int size = SizeParam(uri, 420);
    Render::AvatarDescription avatar;
    const char *cache = "max-age=60";

    if (evhttp_request_get_command(req) == EVHTTP_REQ_POST) {
        // The avatar editor previews what isn't saved yet, so this one is for signed-in users only.
        if (!SessionOf(core, req)) {
            evhttp_send_error(req, 401, "Sign in to preview an avatar");
            return;
        }
        std::string body;
        if (evbuffer *in = evhttp_request_get_input_buffer(req)) {
            const size_t len = evbuffer_get_length(in);
            if (len > 64 * 1024) {
                evhttp_send_error(req, 413, "Avatar description too large");
                return;
            }
            body.resize(len);
            evbuffer_copyout(in, body.data(), len);
        }
        const nlohmann::json j = nlohmann::json::parse(body, nullptr, false);
        if (!j.is_object()) {
            evhttp_send_error(req, 400, "Expected a JSON avatar description");
            return;
        }
        avatar = Render::AvatarDescription::FromEditorJson(j);
        cache = "no-store";
    } else {
        int64_t userId = std::strtoll(Query(uri, "userId").c_str(), nullptr, 10);
        if (userId <= 0)
            if (auto session = SessionOf(core, req))
                userId = session->id;
        if (userId <= 0) {
            evhttp_send_error(req, 400, "Missing userId");
            return;
        }
        avatar = Render::AvatarDescription::FromAvatarFetchJson(AvatarAppearance::BuildAvatarFetchJsonForUser(core, userId));
    }

    auto reply = DeferredReply::Begin(req);
    core->GetRenderService()->RenderAvatarAsync(avatar, view, size, [reply, cache](Render::RenderResult r) {
        if (!r.Ok)
            reply->SendError(500, "Render failed");
        else
            reply->SendPng(r.Picture.EncodePng(), cache);
    });
}

void RenderHandler::ServeAvatarScene(evhttp_request *req) {
    Core *core = mEmu->GetCore();
    const char *uri = evhttp_request_get_uri(req);
    Render::AvatarDescription avatar;
    const char *cache = "max-age=60";

    if (evhttp_request_get_command(req) == EVHTTP_REQ_POST) {
        if (!SessionOf(core, req)) {
            evhttp_send_error(req, 401, "Sign in to preview an avatar");
            return;
        }
        std::string body;
        if (evbuffer *in = evhttp_request_get_input_buffer(req)) {
            const size_t len = evbuffer_get_length(in);
            if (len > 64 * 1024) {
                evhttp_send_error(req, 413, "Avatar description too large");
                return;
            }
            body.resize(len);
            evbuffer_copyout(in, body.data(), len);
        }
        const nlohmann::json j = nlohmann::json::parse(body, nullptr, false);
        if (!j.is_object()) {
            evhttp_send_error(req, 400, "Expected a JSON avatar description");
            return;
        }
        avatar = Render::AvatarDescription::FromEditorJson(j);
        cache = "no-store";
    } else {
        int64_t userId = std::strtoll(Query(uri, "userId").c_str(), nullptr, 10);
        if (userId <= 0)
            if (auto session = SessionOf(core, req))
                userId = session->id;
        if (userId <= 0) {
            evhttp_send_error(req, 400, "Missing userId");
            return;
        }
        avatar = Render::AvatarDescription::FromAvatarFetchJson(AvatarAppearance::BuildAvatarFetchJsonForUser(core, userId));
    }

    auto reply = DeferredReply::Begin(req);
    core->GetRenderService()->RenderAvatarSceneAsync(avatar, [reply, cache](std::string json) {
        if (json.empty())
            reply->SendError(500, "Scene build failed");
        else
            reply->SendJson(json, cache);
    });
}

void RenderHandler::ServeAsset(evhttp_request *req) {
    const char *uri = evhttp_request_get_uri(req);
    const int64_t id = std::strtoll(Query(uri, "id").c_str(), nullptr, 10);
    if (id <= 0) {
        evhttp_send_error(req, 400, "Missing id");
        return;
    }
    const int size = SizeParam(uri, 420);
    auto reply = DeferredReply::Begin(req);
    mEmu->GetCore()->GetRenderService()->RenderAssetAsync(id, size, size, [reply](Render::RenderResult r) {
        if (!r.Ok)
            reply->SendError(404, "Nothing to render");
        else
            reply->SendPng(r.Picture.EncodePng(), "max-age=300");
    });
}
