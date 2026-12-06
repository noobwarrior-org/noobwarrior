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
// File: LoginHandler.cpp
// Started by: Hattozo
// Started on: 5/13/2026
// Description:
#include <NoobWarrior/HttpServer/Emulator/LoginHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>
#include <nlohmann/json.hpp>


using namespace NoobWarrior;

LoginHandler::LoginHandler(ServerEmulator* emu) : mEmu(emu) {

}

namespace {
void SendJson(evhttp_request *req, int status, const nlohmann::json &body) {
    const std::string encoded = body.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *reply = evbuffer_new();
    evbuffer_add(reply, encoded.data(), encoded.size());
    evhttp_send_reply(req, status, nullptr, reply);
    evbuffer_free(reply);
}

std::map<std::string, std::string> GetPlayerLoginParameters(evhttp_request *req) {
    std::map<std::string, std::string> params;
    evbuffer *input = evhttp_request_get_input_buffer(req);
    const size_t length = evbuffer_get_length(input);
    std::string body(length, '\0');
    if (length != 0)
        evbuffer_copyout(input, body.data(), length);

    const nlohmann::json json = nlohmann::json::parse(body, nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        // Core::LoginToRemoteHost signs in to a host with a form, not the app's JSON.
        evkeyvalq form;
        if (evhttp_parse_query_str(body.c_str(), &form) == 0) {
            for (const char *key : {"username", "password"})
                if (const char *value = evhttp_find_header(&form, key))
                    params[key] = value;
            evhttp_clear_headers(&form);
        }
        return params;
    }

    for (const char *key : {"cvalue", "username", "userName"}) {
        if (json.contains(key) && json[key].is_string()) {
            params["username"] = json[key].get<std::string>();
            break;
        }
    }
    if (json.contains("password") && json["password"].is_string())
        params["password"] = json["password"].get<std::string>();
    return params;
}
}

void LoginHandler::OnRequest(evhttp_request *req, void *userdata) {
    std::map<std::string, std::string> params = GetPlayerLoginParameters(req);

    Registry *registry = mEmu->GetCore()->GetRegistry();
    const bool authEnabled = registry != nullptr
        && registry->GetKeyValue<bool>("emu.auth.enabled").value_or(false);

    if (!authEnabled) {
        const AuthUtil::SessionUser player = AuthUtil::LocalPlayer(mEmu->GetCore());
        const int64_t userId = player.id;
        const std::string &userName = player.name;
        const std::string &displayName = player.displayName;

        evhttp_add_header(evhttp_request_get_output_headers(req), "Set-Cookie",
            ".ROBLOSECURITY=noobwarrior-local-session; Domain=.roblox.com; Path=/; "
            "Max-Age=2592000; Secure; HttpOnly; SameSite=None");
        mCore->Out("LoginHandler", "Desktop Player signed into local user \"{}\" (id {})",
            userName, userId);
        SendJson(req, HTTP_OK, {
            {"user", {{"id", userId}, {"name", userName}, {"displayName", displayName}}},
            {"userId", userId},
            {"isBanned", false}
        });
        return;
    }

    auto userIt = params.find("username");
    auto passIt = params.find("password");

    if (userIt == params.end() || passIt == params.end()) {
        evhttp_send_error(req, HTTP_BADREQUEST, "Missing username or password");
        return;
    }

    const std::string &username = userIt->second;
    const std::string &password = passIt->second;

    if (username.empty() || password.empty()) {
        evhttp_send_error(req, HTTP_BADREQUEST, "Username and password cannot be empty");
        return;
    }

    // Password login can be turned off in favor of OAuth2-only auth.
    if (registry != nullptr &&
        !registry->GetKeyValue<bool>("emu.auth.password_based").value_or(true)) {
        evhttp_send_error(req, HTTP_FORBIDDEN, "Password-based login is disabled on this server");
        return;
    }

    EmuDb* masterDb = mEmu->GetCore()->GetEmuDbManager()->GetMasterDatabase();
    if (masterDb == nullptr || masterDb->Fail()) {
        evhttp_send_error(req, HTTP_INTERNAL, "No usable master database is mounted");
        return;
    }

    Statement lookupStmt = masterDb->PrepareStatement(
        "SELECT Id, PasswordHash, PasswordSalt FROM User WHERE Name = ? COLLATE NOCASE;"
    );
    lookupStmt.Bind(1, username);
    if (lookupStmt.Step() != SQLITE_ROW) {
        evhttp_send_error(req, HTTP_FORBIDDEN, "Invalid username or password");
        return;
    }

    int64_t userId = lookupStmt.GetInt64FromColumnIndex(0);
    std::string storedHash = lookupStmt.GetStringFromColumnIndex(1);
    std::string storedSalt = lookupStmt.GetStringFromColumnIndex(2);

    if (!AuthUtil::VerifyPassword(password, storedSalt, storedHash)) {
        evhttp_send_error(req, HTTP_FORBIDDEN, "Invalid username or password");
        return;
    }

    if (std::optional<AuthUtil::UserBan> ban = AuthUtil::GetActiveBan(masterDb, userId)) {
        evhttp_send_error(req, HTTP_FORBIDDEN, AuthUtil::BanMessage(*ban).c_str());
        return;
    }

    const char* peerAddress = "";
    uint16_t peerPort {};
    evhttp_connection* conn = evhttp_request_get_connection(req);
    if (conn != nullptr)
        evhttp_connection_get_peer(conn, &peerAddress, &peerPort);

    const char* userAgent = evhttp_find_header(evhttp_request_get_input_headers(req), "User-Agent");

    std::string token = AuthUtil::CreateLoginSession(masterDb, userId,
        peerAddress ? peerAddress : "", userAgent ? userAgent : "");
    if (token.empty()) {
        evhttp_send_error(req, HTTP_INTERNAL, "Failed to create session");
        return;
    }
    mCore->Out("LoginHandler", "Player \"{}\" (id {}) logged in from {}", username, userId, peerAddress);
    
    if (Registry *reg = mEmu->GetCore()->GetRegistry()) {
        int64_t ttlSeconds = reg->GetKeyValue<int64_t>("emu.auth.session_ttl_days").value_or(30) * 86400;
        int reaped = AuthUtil::ReapExpiredSessions(masterDb, ttlSeconds);
        if (reaped > 0)
            mCore->Out("LoginHandler", "Reaped {} expired login session(s)", reaped);
    }

    const std::string playerCookie = std::format(
        ".ROBLOSECURITY={}; Domain=.roblox.com; Path=/; Max-Age=2592000; "
        "Secure; HttpOnly; SameSite=None", token);
    evhttp_add_header(evhttp_request_get_output_headers(req), "Set-Cookie",
                      playerCookie.c_str());
    SendJson(req, HTTP_OK, {
        {"user", {{"id", userId}, {"name", username}, {"displayName", username}}},
        {"userId", userId},
        {"isBanned", false}
    });
}
