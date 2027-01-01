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
// File: RootHandler.cpp
// Started by: Hattozo
// Started on: 9/13/2025
// Description:
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/HttpServer/Base/RootHandler.h>
#include <NoobWarrior/HttpServer/Base/HttpServer.h>
#include <NoobWarrior/HttpServer/Emulator/AvatarAppearance.h>
#include <NoobWarrior/HttpServer/Emulator/RenderHandler.h>
#include <NoobWarrior/Render/RenderService.h>
#include <NoobWarrior/Shell/WebShell.h>
#include <NoobWarrior/Chat/ChatHub.h>
#include <NoobWarrior/Net/TunnelRelayHub.h>
#include <NoobWarrior/FileSystem/FileBrowser.h>

#include <event2/buffer.h>
#include <event2/http.h>
#include <nlohmann/json.hpp>

#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>
#include <map>
#include <optional>
#include <tuple>
#include <string>
#include <vector>

using namespace NoobWarrior;

// Images a browser can show inline. SVG isn't one of them: it can carry script, and these files are
// served from the site's own origin.
static const char *InlineImageType(const std::string &name) {
    std::string ext = name.substr(name.find_last_of('.') == std::string::npos ? name.size() : name.find_last_of('.'));
    for (char &c : ext)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".gif") return "image/gif";
    if (ext == ".webp") return "image/webp";
    if (ext == ".bmp") return "image/bmp";
    if (ext == ".ico") return "image/x-icon";
    return nullptr;
}

static std::string PercentEncode(const std::string &text) {
    static const char *hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : text) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

static std::string CollapseSlashes(const std::string &s) {
    std::string out;
    out.reserve(s.size());
    bool prevSlash = false;
    for (char c : s) {
        if (c == '/') {
            if (prevSlash) continue;
            prevSlash = true;
        } else {
            prevSlash = false;
        }
        out += c;
    }
    return out;
}

static std::vector<std::string> SplitPath(const std::string &s) {
    std::vector<std::string> segs;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == '/') {
            segs.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return segs;
}

static bool MatchRoute(const std::string &pattern, const std::string &path,
                       std::map<std::string, std::string> &params) {
    if (pattern == path) return true;
    if (pattern.size() >= 2 && pattern.compare(pattern.size() - 2, 2, "/*") == 0) {
        std::string_view prefix(pattern.data(), pattern.size() - 1); // includes trailing '/'
        if (path.size() >= prefix.size() && path.compare(0, prefix.size(), prefix) == 0)
            return true;
    }
    if (pattern.find(':') == std::string::npos) return false;

    std::vector<std::string> pp = SplitPath(pattern);
    std::vector<std::string> tp = SplitPath(path);
    if (pp.size() != tp.size()) return false;

    std::map<std::string, std::string> captured;
    for (size_t i = 0; i < pp.size(); i++) {
        if (!pp[i].empty() && pp[i][0] == ':') {
            if (tp[i].empty()) return false; // a :param must capture a non-empty segment
            captured[pp[i].substr(1)] = tp[i];
        } else if (pp[i] != tp[i]) {
            return false;
        }
    }
    params = std::move(captured);
    return true;
}

RootHandler::RootHandler(HttpServer *server) : mServer(server) {

}

void RootHandler::OnRequest(evhttp_request* req, void *userdata) {
    bool sentReply = false;
    const char* uri = evhttp_request_get_uri(req);
    evhttp_connection* conn = evhttp_request_get_connection(req);

    const char* peer_address = "";
    uint16_t peer_port {};
    
    if (conn != NULL)
        evhttp_connection_get_peer(conn, &peer_address, &peer_port);

    evkeyvalq* headers = evhttp_request_get_input_headers(req);

    auto logVal = mServer->GetCore()->GetRegistry()->GetKeyValue<bool>("debug.log_http_server_requests").value_or(false);
    if (logVal)
        mCore->Out(mServer->mLogName, "{}:{} requested URI {}", peer_address, peer_port, uri);

    std::string path = uri ? uri : "";
    if (auto q = path.find('?'); q != std::string::npos)
        path.resize(q);
    path = CollapseSlashes(path);

    TrafficRecorder *recorder = mServer->GetTrafficRecorder();
    const bool isHttps = conn != nullptr && mServer->mServerSecure != nullptr &&
                         evhttp_connection_get_server(conn) == mServer->mServerSecure;
    const bool recording = recorder != nullptr &&
        recorder->BeginRequest(req, peer_address != nullptr ? peer_address : "", peer_port, path, isHttps) != 0;
    if (recording)
        evhttp_request_set_on_complete_cb(req, &TrafficRecorder::OnRequestComplete, recorder);

    // evhttp writes a body for HEAD unless the reply is explicitly empty, which a keep-alive client
    // would then read as the next response. Answer before dispatching to any route handler.
    if (evhttp_request_get_command(req) == EVHTTP_REQ_HEAD) {
        if (recording)
            recorder->SetRouteMatch(req, "<head>", "head");
        evhttp_send_reply(req, HTTP_OK, "OK", nullptr);
        return;
    }

    for (const auto &entry : mServer->mStoredHandlers) {
        if (!entry.uri) continue;
        Handler *handler = std::get<0>(*entry.raw);
        if (handler == this) continue;
        std::map<std::string, std::string> params;
        if (MatchRoute(*entry.uri, path, params)) {
            mServer->mRouteParams = std::move(params);
            if (recording)
                recorder->SetRouteMatch(req, *entry.uri, "cpp");
            handler->OnRequest(req, std::get<1>(*entry.raw));
            return;
        }
    }
    mServer->mRouteParams.clear();

    sol::table reqTbl = mServer->GetCore()->GetLuaState()->create_table();
    reqTbl["Uri"] = uri;
    reqTbl["PeerIp"] = peer_address;
    reqTbl["PeerPort"] = peer_port;
    
    sol::table headersTbl = mServer->GetCore()->GetLuaState()->create_table();
    headersTbl["Cookie"]       = evhttp_find_header(headers, "Cookie");
    headersTbl["User-Agent"]   = evhttp_find_header(headers, "User-Agent");
    headersTbl["Host"]         = evhttp_find_header(headers, "Host");
    headersTbl["Content-Type"] = evhttp_find_header(headers, "Content-Type");
    headersTbl["X-Forwarded-For"] = evhttp_find_header(headers, "X-Forwarded-For");
    headersTbl["X-Real-IP"] = evhttp_find_header(headers, "X-Real-IP");
    headersTbl["Origin"] = evhttp_find_header(headers, "Origin");
    headersTbl["Referer"] = evhttp_find_header(headers, "Referer");
    reqTbl["Headers"] = headersTbl;

    evhttp_cmd_type method = evhttp_request_get_command(req);
    const char* method_str = "GET";
    switch (method) {
    case EVHTTP_REQ_POST:    method_str = "POST";    break;
    case EVHTTP_REQ_HEAD:    method_str = "HEAD";    break;
    case EVHTTP_REQ_PUT:     method_str = "PUT";     break;
    case EVHTTP_REQ_DELETE:  method_str = "DELETE";  break;
    case EVHTTP_REQ_OPTIONS: method_str = "OPTIONS"; break;
    case EVHTTP_REQ_PATCH:   method_str = "PATCH";   break;
    default: break;
    }
    reqTbl["Method"] = method_str;

    // A shell upgrade frees the request, so headers are left alone once it's been answered.
    reqTbl["AddHeader"] = [req, &sentReply](sol::table self, std::string key, std::string val) {
        if (sentReply)
            return;
        evhttp_add_header(evhttp_request_get_output_headers(req), key.c_str(), val.c_str());
    };
    reqTbl["RemoveHeader"] = [req, &sentReply](sol::table self, std::string key) {
        if (sentReply)
            return;
        // evhttp keeps duplicates, so remove every existing entry for this key.
        evkeyvalq* outHeaders = evhttp_request_get_output_headers(req);
        while (evhttp_remove_header(outHeaders, key.c_str()) == 0) {}
    };
    reqTbl["SendReply"] = [req, &sentReply](sol::table self, int code, std::optional<std::string> reason, sol::as_buffer_t<std::span<const uint8_t>> data) {
        if (sentReply)
            return;
        std::span<const uint8_t> val = data.value();
        evbuffer *reply = evbuffer_new();
        evbuffer_add(reply, val.data(), val.size());
        evhttp_send_reply(req, code, reason ? reason->c_str() : nullptr, reply);
        evbuffer_free(reply);
        sentReply = true;
    };
    reqTbl["SendReplyString"] = [req, &sentReply](sol::table self, int code, std::optional<std::string> reason, std::string data) {
        if (sentReply)
            return;
        evbuffer *reply = evbuffer_new();
        evbuffer_add(reply, data.data(), data.size());
        evhttp_send_reply(req, code, reason ? reason->c_str() : nullptr, reply);
        evbuffer_free(reply);
        sentReply = true;
    };
    reqTbl["SendError"] = [req, &sentReply](sol::table self, int error, std::optional<std::string> reason) {
        if (sentReply)
            return;
        evhttp_send_error(req, error, reason ? reason->c_str() : nullptr);
        sentReply = true;
    };
    // Turns the request into the control panel's shell. The page checks who's asking first.
    reqTbl["OpenShell"] = [this, req, &sentReply, recorder, recording](sol::table self, std::string ticket) -> std::tuple<bool, std::string> {
        if (sentReply)
            return { false, "This request was already answered." };
        switch (mServer->GetCore()->GetWebShell()->Open(req, ticket)) {
        case WebShell::OpenResult::Opened:
            if (recording)
                recorder->SetNote(req, "WebSocket upgrade");
            sentReply = true;
            return { true, "" };
        case WebShell::OpenResult::NotWebSocket:
            sentReply = true;
            return { false, "This address only takes WebSocket connections." };
        case WebShell::OpenResult::WrongOrigin:
            return { false, "The shell can only be opened from this site's own pages." };
        case WebShell::OpenResult::TooManySessions:
            return { false, "Too many shells are open. Close one and try again." };
        case WebShell::OpenResult::BadTicket:
        default:
            return { false, "That shell ticket is wrong or has expired. Confirm your password again." };
        }
    };
    // Turns the request into a live chat socket filed under key. The page checks who's asking first.
    reqTbl["OpenChatSocket"] = [this, req, &sentReply, recorder, recording](sol::table self, std::string key) -> std::tuple<bool, std::string> {
        if (sentReply)
            return { false, "This request was already answered." };
        if (key.empty())
            return { false, "Missing chat key." };
        switch (mServer->GetCore()->GetChatHub()->Open(req, key)) {
        case ChatHub::OpenResult::Opened:
            if (recording)
                recorder->SetNote(req, "WebSocket upgrade");
            sentReply = true;
            return { true, "" };
        case ChatHub::OpenResult::NotWebSocket:
            sentReply = true;
            return { false, "This address only takes WebSocket connections." };
        case ChatHub::OpenResult::WrongOrigin:
            return { false, "Chat can only be opened from this site's own pages." };
        case ChatHub::OpenResult::TooMany:
        default:
            return { false, "Too many chat windows are open. Close one and try again." };
        }
    };
    // Upgrades a request into a binary WebSocket tunnel relay paired by token + role ("host" or "joiner").
    reqTbl["OpenTunnelRelay"] = [this, req, &sentReply, recorder, recording](sol::table self, std::string token,
                                                                              std::string role,
                                                                              sol::optional<int> maxPairs)
                                                                              -> std::tuple<bool, std::string> {
        if (sentReply)
            return { false, "This request was already answered." };
        if (token.empty() || (role != "host" && role != "joiner"))
            return { false, "Missing relay token or role." };
        const size_t limit = maxPairs && *maxPairs > 0 ? static_cast<size_t>(*maxPairs) : 32;
        switch (mServer->GetCore()->GetTunnelRelayHub()->Open(req, token, role == "host", limit)) {
        case TunnelRelayHub::OpenResult::Opened:
            if (recording)
                recorder->SetNote(req, "Tunnel relay WebSocket");
            sentReply = true;
            return { true, "" };
        case TunnelRelayHub::OpenResult::NotWebSocket:
            sentReply = true;
            return { false, "This address only takes WebSocket connections." };
        case TunnelRelayHub::OpenResult::DuplicateRole:
            return { false, "That relay slot is already in use." };
        case TunnelRelayHub::OpenResult::TooMany:
        default:
            return { false, "Too many relay sessions are active right now." };
        }
    };
    // Sends a file from the file browser's folders straight from disk, so a big one never passes
    // through Lua. Nothing is ever served as a page: only plain images show inline, everything else
    // downloads, and the sandbox header stops a file from running script on this site.
    reqTbl["SendFile"] = [req, &sentReply, this](sol::table self, std::string rootName, std::string path,
                                                   sol::optional<bool> inlineImage, sol::optional<std::string> downloadName)
                                                   -> std::tuple<bool, std::string> {
        using namespace FileBrowser;
        if (sentReply)
            return { false, "This request was already answered." };
        std::optional<Root> root = ParseRoot(rootName);
        if (!root.has_value())
            return { false, Describe(Error::BadRoot) };
        std::optional<std::filesystem::path> real = Resolve(mServer->GetCore(), *root, path);
        if (!real.has_value())
            return { false, Describe(Error::BadPath) };
        std::error_code ec;
        if (!std::filesystem::is_regular_file(*real, ec))
            return { false, Describe(Error::NotFound) };
        const uint64_t size = std::filesystem::file_size(*real, ec);
#ifdef _WIN32
        int fd = _wopen(real->c_str(), _O_RDONLY | _O_BINARY);
#else
        int fd = open(real->c_str(), O_RDONLY);
#endif
        if (fd < 0)
            return { false, Describe(Error::Failed) };
        evbuffer *body = evbuffer_new();
        if (evbuffer_add_file(body, fd, 0, static_cast<ev_off_t>(size)) != 0) {
            evbuffer_free(body);
            return { false, Describe(Error::Failed) };
        }

        const std::u8string u8name = real->filename().u8string();
        const std::string name = downloadName.value_or(std::string(u8name.begin(), u8name.end()));
        const char *imageType = inlineImage.value_or(false) ? InlineImageType(name) : nullptr;
        evkeyvalq *headers = evhttp_request_get_output_headers(req);
        while (evhttp_remove_header(headers, "Content-Type") == 0) {}
        evhttp_add_header(headers, "Content-Type", imageType != nullptr ? imageType : "application/octet-stream");
        evhttp_add_header(headers, "X-Content-Type-Options", "nosniff");
        evhttp_add_header(headers, "Content-Security-Policy", "sandbox; default-src 'none'");
        evhttp_add_header(headers, "Cache-Control", "no-store");
        const std::string disposition = std::string(imageType != nullptr ? "inline" : "attachment") +
            "; filename*=UTF-8''" + PercentEncode(name);
        evhttp_add_header(headers, "Content-Disposition", disposition.c_str());
        evhttp_send_reply(req, HTTP_OK, "OK", body);
        evbuffer_free(body);
        sentReply = true;
        return { true, "" };
    };
    auto avatarFromLua = [](Core *core, sol::table desc) -> Render::AvatarDescription {
        sol::optional<int64_t> userId = desc["user_id"];
        if (userId)
            return Render::AvatarDescription::FromAvatarFetchJson(
                AvatarAppearance::BuildAvatarFetchJsonForUser(core, *userId));
        nlohmann::json j;
        j["avatarType"] = desc.get_or<std::string>("avatar_type", "R6");
        if (sol::optional<sol::table> colors = desc["colors"]) {
            const std::pair<const char *, const char *> keys[] = {
                {"head", "head"}, {"torso", "torso"},
                {"left_arm", "leftArm"}, {"right_arm", "rightArm"},
                {"left_leg", "leftLeg"}, {"right_leg", "rightLeg"},
            };
            for (auto &[luaKey, jsonKey] : keys) {
                sol::object v = (*colors)[luaKey];
                if (v.is<std::string>())
                    j["colors"][jsonKey] = v.as<std::string>();
                else if (v.is<double>())
                    j["colors"][jsonKey] = std::format("#{:06X}", static_cast<int>(v.as<double>()) & 0xFFFFFF);
            }
        }
        if (sol::optional<sol::table> worn = desc["worn"])
            for (auto &[k, v] : *worn)
                if (v.is<double>())
                    j["worn"].push_back(static_cast<int64_t>(v.as<double>()));
        if (sol::optional<sol::table> scales = desc["scales"])
            for (const char *key : {"height", "width", "depth", "head"}) {
                sol::optional<double> v = (*scales)[key];
                if (v) j["scales"][key] = *v;
            }
        return Render::AvatarDescription::FromEditorJson(j);
    };
    reqTbl["SendRenderedAvatar"] = [req, &sentReply, this, avatarFromLua](sol::table self, sol::table desc,
                                                                          sol::optional<sol::table> opts) -> bool {
        if (sentReply)
            return false;
        Core *core = mServer->GetCore();
        Render::RenderService *svc = core != nullptr ? core->GetRenderService() : nullptr;
        if (svc == nullptr)
            return false;

        Render::AvatarDescription avatar = avatarFromLua(core, desc);

        Render::AvatarView view = Render::AvatarView::FullBody;
        int size = 420;
        std::string cacheControl = "max-age=60";
        int errorCode = 500;
        std::string errorMessage = "Render failed";
        if (opts) {
            if (sol::optional<std::string> v = (*opts)["view"]; v && *v == "headshot")
                view = Render::AvatarView::Headshot;
            if (sol::optional<double> s = (*opts)["size"])
                size = std::clamp(static_cast<int>(*s), 48, 1024);
            if (sol::optional<std::string> cc = (*opts)["cache_control"]; cc && !cc->empty())
                cacheControl = *cc;
            if (sol::optional<double> ec = (*opts)["error_code"])
                errorCode = static_cast<int>(*ec);
            if (sol::optional<std::string> em = (*opts)["error_message"]; em && !em->empty())
                errorMessage = *em;
        }

        auto reply = DeferredReply::Begin(req);
        sentReply = true;
        svc->RenderAvatarAsync(avatar, view, size,
                               [reply, cacheControl = std::move(cacheControl), errorCode,
                                errorMessage = std::move(errorMessage)](Render::RenderResult r) {
            if (r.Ok)
                reply->SendPng(r.Picture.EncodePng(), cacheControl.c_str());
            else
                reply->SendError(errorCode, errorMessage.c_str());
        });
        return true;
    };
    reqTbl["SendRenderedAvatarScene"] = [req, &sentReply, this, avatarFromLua](sol::table self, sol::table desc,
                                                                               sol::optional<sol::table> opts) -> bool {
        if (sentReply)
            return false;
        Core *core = mServer->GetCore();
        Render::RenderService *svc = core != nullptr ? core->GetRenderService() : nullptr;
        if (svc == nullptr)
            return false;

        Render::AvatarDescription avatar = avatarFromLua(core, desc);
        std::string cacheControl = "max-age=60";
        int errorCode = 500;
        std::string errorMessage = "Scene build failed";
        if (opts) {
            if (sol::optional<std::string> cc = (*opts)["cache_control"]; cc && !cc->empty())
                cacheControl = *cc;
            if (sol::optional<double> ec = (*opts)["error_code"])
                errorCode = static_cast<int>(*ec);
            if (sol::optional<std::string> em = (*opts)["error_message"]; em && !em->empty())
                errorMessage = *em;
        }

        auto reply = DeferredReply::Begin(req);
        sentReply = true;
        svc->RenderAvatarSceneAsync(avatar,
                                    [reply, cacheControl = std::move(cacheControl), errorCode,
                                     errorMessage = std::move(errorMessage)](std::string json) {
            if (!json.empty())
                reply->SendJson(json, cacheControl.c_str());
            else
                reply->SendError(errorCode, errorMessage.c_str());
        });
        return true;
    };
    if (method == EVHTTP_REQ_POST) {
        struct evbuffer *buf = evhttp_request_get_input_buffer(req);
        size_t len = evbuffer_get_length(buf);

        std::string body(len, '\0');
        if (len > 0)
            evbuffer_copyout(buf, body.data(), len);
        reqTbl["PostBody"] = std::move(body);
    }
    for (const auto &entry : mServer->mLuaRouteHandlers) {
        std::map<std::string, std::string> params;
        if (MatchRoute(entry.route, path, params)) {
            sol::table paramsTbl = mServer->GetCore()->GetLuaState()->create_table();
            for (const auto &[k, v] : params)
                paramsTbl[k] = v;
            reqTbl["Params"] = paramsTbl;
            if (recording)
                recorder->SetRouteMatch(req, entry.route, "lua");
            sol::protected_function_result res = entry.callback(reqTbl);
            if (!res.valid()) {
                sol::error err = res;
                mCore->Out("HttpServer", "Lua route handler '{}' failed: {}", entry.route, err.what());
                if (!sentReply) {
                    evhttp_send_error(req, HTTP_INTERNAL, "Internal Server Error");
                    sentReply = true;
                }
            }
            if (!sentReply)
                evhttp_send_reply(req, HTTP_OK, nullptr, nullptr);
            return;
        }
    }
    if (recording)
        recorder->SetRouteMatch(req, "<signal>", "signal");
    mServer->GetOnRequestSignal()->Fire(reqTbl);
    if (!sentReply) {
        if (recording)
            recorder->SetRouteMatch(req, "<unhandled>", "unhandled");
        evhttp_send_reply(req, HTTP_OK, nullptr, nullptr);
    }
}