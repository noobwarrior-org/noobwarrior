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
// File: CreateAccountHandler.cpp
// Started by: Hattozo
// Started on: 5/1/2026
// Description:
#include <NoobWarrior/HttpServer/Emulator/CreateAccountHandler.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <cctype>
#include <format>

using namespace NoobWarrior;

static std::string UrlEncode(const std::string &s) {
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
            out += static_cast<char>(c);
        else
            out += std::format("%{:02X}", c);
    }
    return out;
}

CreateAccountHandler::CreateAccountHandler(ServerEmulator* emu) : mEmu(emu) {

}

void CreateAccountHandler::OnRequest(evhttp_request *req, void *userdata) {
    std::map<std::string, std::string> params = GetPostFormParameters(req);
    const std::string invite = params.contains("invite") ? params["invite"] : "";

    // Back to the form with the reason, keeping the invite key so it doesn't have to be pasted again.
    auto fail = [&](const std::string &reason) {
        std::string location = "/register?err=" + UrlEncode(reason);
        if (!invite.empty())
            location += "&invite=" + UrlEncode(invite);
        evhttp_add_header(evhttp_request_get_output_headers(req), "Location", location.c_str());
        evbuffer *reply = evbuffer_new();
        evhttp_send_reply(req, 302, "Found", reply);
        evbuffer_free(reply);
    };

    auto userIt = params.find("username");
    auto passIt = params.find("password");
    auto iam13It = params.find("iam13");

    if (userIt == params.end() || passIt == params.end())
        return fail("Fill in a username and a password.");

    const std::string &username = userIt->second;
    const std::string &password = passIt->second;

    if (username.empty())
        return fail("Username cannot be empty.");
    if (password.empty())
        return fail("Password cannot be empty.");
    if (username.size() > 20)
        return fail("Username cannot be longer than 20 characters.");
    if (password.size() > 128)
        return fail("Password cannot be longer than 128 characters.");
    if (iam13It == params.end() || iam13It->second != "on")
        return fail("You must confirm you are 13 years or older.");

    Registry* reg = mEmu->GetCore()->GetRegistry();
    const std::string mode = AuthUtil::RegistrationMode(reg);
    if (mode == "closed")
        return fail("Registration is closed on this server.");
    if (reg != nullptr && reg->GetKeyValue<bool>("lockdown.pause_signups").value_or(false))
        return fail("Sign-ups are paused right now.");

    EmuDb* masterDb = mEmu->GetCore()->GetEmuDbManager()->GetMasterDatabase();
    if (masterDb == nullptr || masterDb->Fail())
        return fail("No usable master database is mounted.");

    if (mode == "invite") {
        if (std::string problem = AuthUtil::CheckInviteKey(masterDb, invite); !problem.empty())
            return fail(problem);
    }

    if (AuthUtil::LocalAccountExists(masterDb, username))
        return fail("That username is taken.");

    std::optional<int64_t> newUserId = AuthUtil::CreateLocalAccount(masterDb, username, password);
    if (!newUserId)
        return fail("The account couldn't be created.");
    // The key was checked above, and nothing else runs on the event loop in between.
    if (mode == "invite")
        AuthUtil::UseInviteKey(masterDb, invite, *newUserId);
    mCore->Out("CreateAccountHandler", "Created account \"{}\" with ID {}", username, *newUserId);

    evhttp_add_header(evhttp_request_get_output_headers(req), "Location", "/login");
    evbuffer *reply = evbuffer_new();
    evhttp_send_reply(req, 302, "Found", reply);
    evbuffer_free(reply);
}
