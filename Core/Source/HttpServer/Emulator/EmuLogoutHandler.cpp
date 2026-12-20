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
// File: EmuLogoutHandler.cpp
// Started by: Hattozo
// Started on: 5/13/2026
// Description:
#include <NoobWarrior/HttpServer/Emulator/EmuLogoutHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/NoobWarrior.h>

using namespace NoobWarrior;

EmuLogoutHandler::EmuLogoutHandler(ServerEmulator* emu) : mEmu(emu) {

}

void EmuLogoutHandler::OnRequest(evhttp_request *req, void *userdata) {
    const char* cookieHeader = evhttp_find_header(evhttp_request_get_input_headers(req), "Cookie");
    std::string token = AuthUtil::ExtractCookieValue(cookieHeader, ".ROBLOSECURITY");

    if (!token.empty()) {
        EmuDb* masterDb = mEmu->GetCore()->GetEmuDbManager()->GetMasterDatabase();
        if (masterDb != nullptr && !masterDb->Fail()) {
            Statement deleteStmt = masterDb->PrepareStatement("DELETE FROM LoginSession WHERE Token = ?;");
            deleteStmt.Bind(1, token);
            if (deleteStmt.Step() == SQLITE_DONE)
                masterDb->MarkDirty();
            else
                mCore->Out("LogoutHandler", "Failed to delete session: {}", masterDb->GetLastErrorMsg());
        }
    }

    // delete it
    evhttp_add_header(evhttp_request_get_output_headers(req), "Set-Cookie",
                      ".ROBLOSECURITY=deleted; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
    std::string location = "/";
    evkeyvalq query;
    if (Handler::ParseQuery(evhttp_request_get_uri(req), &query) == 0) {
        const char *returnUrl = evhttp_find_header(&query, "returnUrl");
        const std::string_view url = returnUrl != nullptr ? returnUrl : "";
        if (url.starts_with("/") && !url.starts_with("//") && url.find_first_of("\r\n\\") == std::string_view::npos)
            location = url;
        evhttp_clear_headers(&query);
    }
    evhttp_add_header(evhttp_request_get_output_headers(req), "Location", location.c_str());
    evbuffer *reply = evbuffer_new();
    evhttp_send_reply(req, 302, "Found", reply);
    evbuffer_free(reply);
}
