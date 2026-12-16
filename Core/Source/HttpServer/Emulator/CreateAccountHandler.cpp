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
#include <NoobWarrior/Email/EmailSender.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <openssl/evp.h>

#include <algorithm>
#include <cctype>
#include <ctime>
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

    auto getParam = [&](const char *key) -> std::string {
        auto it = params.find(key);
        return it != params.end() ? it->second : "";
    };
    auto isChecked = [&](const char *key) -> bool {
        auto it = params.find(key);
        return it != params.end() && it->second == "on";
    };

    std::string email = getParam("email");
    email.erase(std::remove_if(email.begin(), email.end(),
                               [](unsigned char c) { return std::isspace(c) != 0; }),
                email.end());

    AuthUtil::RegistrationInput input;
    input.username = getParam("username");
    input.password = getParam("password");
    input.email = email;
    input.ageConfirmed = isChecked("age_confirm") || isChecked("iam13");
    input.birthDate = getParam("birth_date");
    input.tosAccepted = isChecked("accept_tos") || isChecked("accept_legal");
    input.privacyAccepted = isChecked("accept_privacy") || isChecked("accept_legal");
    input.rulesAccepted = isChecked("accept_rules");

    Registry* reg = mEmu->GetCore()->GetRegistry();
    if (std::string problem = AuthUtil::ValidateRegistration(reg, input); !problem.empty())
        return fail(problem);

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

    if (AuthUtil::LocalAccountExists(masterDb, input.username))
        return fail("That username is taken.");

    std::optional<int64_t> newUserId = AuthUtil::CreateLocalAccount(masterDb, input.username, input.password);
    if (!newUserId)
        return fail("The account couldn't be created.");
    // The key was checked above, and nothing else runs on the event loop in between.
    if (mode == "invite")
        AuthUtil::UseInviteKey(masterDb, invite, *newUserId);
    AuthUtil::RecordRegistrationMetadata(masterDb, *newUserId, reg, input);
    mCore->Out("CreateAccountHandler", "Created account \"{}\" with ID {}", input.username, *newUserId);

    std::string location = "/login";
    const AuthUtil::RegistrationRules rules = AuthUtil::GetRegistrationRules(reg);
    EmailSender *emailSender = mEmu->GetCore()->GetEmailSender();
    const std::string linkBase = reg != nullptr ? reg->GetKeyValue<std::string>("email.link_url").value_or("") : "";
    if (rules.requireEmail && rules.requireEmailVerification && !input.email.empty() &&
        emailSender != nullptr && emailSender->IsReady() && !linkBase.empty()) {
        std::string rawToken = AuthUtil::RandomHex(32);
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int digestLen = 0;
        if (!rawToken.empty() &&
            EVP_Digest(rawToken.data(), rawToken.size(), digest, &digestLen, EVP_sha256(), nullptr) == 1) {
            std::string tokenHash = AuthUtil::ToHex(digest, digestLen);
            Statement del = masterDb->PrepareStatement("DELETE FROM EmailToken WHERE UserId = ? AND Purpose = 'verify';");
            del.Bind(1, *newUserId);
            del.Step();
            Statement ins = masterDb->PrepareStatement(
                "INSERT INTO EmailToken (TokenHash, UserId, Purpose, Email, ExpiresAt, Payload) "
                "VALUES (?, ?, 'verify', ?, ?, '');"
            );
            ins.Bind(1, tokenHash);
            ins.Bind(2, *newUserId);
            ins.Bind(3, input.email);
            ins.Bind(4, static_cast<int64_t>(std::time(nullptr)) + 24 * 3600);
            ins.Step();
            masterDb->MarkDirty();

            const std::string siteName = reg->GetKeyValue<std::string>("emu.branding.title").value_or("noobWarrior");
            EmailSender::Message msg;
            msg.To = input.email;
            msg.Subject = "Confirm your email address for " + siteName;
            msg.Text = std::format(
                "Hi {},\n\nTo confirm this is your email address on {}, open this link:\n\n{}/verify-email?token={}\n\n"
                "It works for 24 hours. If you didn't create this account, you can ignore this email.\n",
                input.username, siteName, linkBase, rawToken);
            if (emailSender->Send(msg) == EmailSender::Response::Queued) {
                location = "/login?msg=" + UrlEncode("Account created. Check your email to confirm your address.");
            }
        }
    }

    evhttp_add_header(evhttp_request_get_output_headers(req), "Location", location.c_str());
    evbuffer *reply = evbuffer_new();
    evhttp_send_reply(req, 302, "Found", reply);
    evbuffer_free(reply);
}
