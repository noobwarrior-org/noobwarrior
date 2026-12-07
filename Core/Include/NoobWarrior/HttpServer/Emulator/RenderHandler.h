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
// File: RenderHandler.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Rendered images for the website.
//                GET  /emu/v1/render/avatar?userId=&view=full|headshot&size=   a user's saved avatar
//                POST /emu/v1/render/avatar?view=&size=   the avatar editor's unsaved state (JSON body)
//                GET  /emu/v1/render/asset?id=&size=      an asset as the catalog would show it
//              Renders happen off the event loop; the reply is sent when they finish.
#pragma once
#include <NoobWarrior/HttpServer/Base/Handler.h>

#include <memory>
#include <vector>

namespace NoobWarrior {
class ServerEmulator;

// Holds an evhttp request across an async render. evhttp frees the request if the client hangs
// up, so the connection's close callback marks it gone and the reply is skipped.
class DeferredReply {
public:
    static std::shared_ptr<DeferredReply> Begin(evhttp_request *req);
    void SendPng(const std::vector<unsigned char> &png, const char *cacheControl);
    void SendJson(const std::string &json, const char *cacheControl);
    void SendError(int code, const char *reason);

private:
    evhttp_request *mReq {nullptr};
    evhttp_connection *mConn {nullptr};
    bool mConnected {true};
    bool mSent {false};

    static void OnClose(evhttp_connection *conn, void *arg);
    bool Finish();
};

class RenderHandler : public Handler {
public:
    explicit RenderHandler(ServerEmulator *emu);
    void OnRequest(evhttp_request *req, void *userdata) override;

private:
    ServerEmulator *mEmu;

    void ServeAvatar(evhttp_request *req);
    void ServeAvatarScene(evhttp_request *req);
    void ServeAsset(evhttp_request *req);
};
}
