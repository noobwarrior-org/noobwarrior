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
// File: NegotiateHandler.cpp
// Started by: Hattozo
// Started on: 3/22/2026
// Description:
#include <NoobWarrior/HttpServer/Emulator/NegotiateHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <cstring>

using namespace NoobWarrior;

NegotiateHandler::NegotiateHandler(ServerEmulator *emu) : mEmu(emu) {

}

void NegotiateHandler::OnRequest(evhttp_request *req, void *userdata) {
    const char* uri = evhttp_request_get_uri(req);
    evhttp_connection* conn = evhttp_request_get_connection(req);

    const char* peer_address = "";
    uint16_t peer_port {};

    if (conn != NULL)
        evhttp_connection_get_peer(conn, &peer_address, &peer_port);
    mCore->Out("NegotiateHandler", "{}:{} requested {}", peer_address, peer_port, uri);

    // Old-scheme Players (-a/-t) hand their launch ticket only to this URL, as suggest=, before they
    // ask PlaceLauncher and Join.ashx, which then read the launch user. The client asks twice, so a
    // ticket already used leaves the identity it set alone.
    Registry *reg = mEmu->GetCore()->GetRegistry();
    const bool localPeer = mEmu->IsTrustedLoopback(req);
    evkeyvalq query;
    if (localPeer && reg != nullptr && reg->GetKeyValue<bool>("emu.auth.enabled").value_or(false) &&
        Handler::ParseQuery(uri, &query) == 0) {
        ScopedHeaders queryGuard(&query);
        const char *suggest = evhttp_find_header(&query, "suggest");
        const std::string ticket = suggest != nullptr ? suggest : "";
        std::optional<AuthUtil::SessionUser> user;
        if (auto guest = AuthUtil::DecodeGuestTicket(ticket))
            user = guest;
        else if (auto federated = AuthUtil::DecodeFederatedTicket(ticket))
            user = federated;
        else if (ticket.rfind("fedvoucher.", 0) == 0)
            user = mEmu->ResolveFederatedVoucher(ticket);
        else if (EmuDb *master = mEmu->GetCore()->GetEmuDbManager()->GetMasterDatabase(); master && ticket.size() > 1)
            user = AuthUtil::RedeemAuthTicket(master, ticket, reg->GetKeyValue<int64_t>("emu.auth.ticket_ttl").value_or(120));
        if (user) {
            mEmu->SetCurrentLaunchUser(*user);
            mCore->Out("NegotiateHandler", "Launch ticket is {} (id {})", user->name, user->id);
        }
    }

    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "text/plain");
    evbuffer* reply = evbuffer_new();
    evbuffer_add_printf(reply, "true");
    evhttp_send_reply(req, 200, nullptr, reply);
    evbuffer_free(reply);
}
