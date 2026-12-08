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
// File: ServerConsoleHandler.cpp
// Started by: Hattozo
// Started on: 12/8/2026
// Description: /emu/v1/server-console, where a headless game server's bridge script sends its
//              output and players and collects the commands typed into its status window.
#include <NoobWarrior/HttpServer/Emulator/ServerConsoleHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>

#include <nlohmann/json.hpp>

using namespace NoobWarrior;

ServerConsoleHandler::ServerConsoleHandler(ServerEmulator* emu) : mEmu(emu) {

}

void ServerConsoleHandler::OnRequest(evhttp_request *req, void *userdata) {
    // The reply carries what the host types, and the commands run on the server, so only a game
    // server on this machine may use it.
    const char *peerAddress = "";
    uint16_t peerPort {};
    if (evhttp_connection *conn = evhttp_request_get_connection(req))
        evhttp_connection_get_peer(conn, &peerAddress, &peerPort);
    const std::string peer = peerAddress ? peerAddress : "";
    if (peer.empty() || !IsLoopbackOrEmpty(peer)) {
        evhttp_send_error(req, HTTP_NOTFOUND, "Not Found");
        return;
    }

    if (evhttp_request_get_command(req) != EVHTTP_REQ_POST) {
        evhttp_send_error(req, HTTP_BADMETHOD, "Request method needs to be POST");
        return;
    }

    evbuffer *buf = evhttp_request_get_input_buffer(req);
    std::string body(evbuffer_get_length(buf), '\0');
    evbuffer_copyout(buf, body.data(), body.size());

    nlohmann::json json = nlohmann::json::parse(body, nullptr, false);
    if (json.is_discarded() || !json.is_object() || !json.contains("PlaceId")
        || !json["PlaceId"].is_number_integer()) {
        evhttp_send_error(req, HTTP_BADREQUEST, "Missing PlaceId");
        return;
    }
    const int64_t placeId = json["PlaceId"].get<int64_t>();

    std::vector<ServerConsoleLine> lines;
    if (auto logs = json.find("Logs"); logs != json.end() && logs->is_array()) {
        for (const nlohmann::json &log : *logs) {
            if (!log.is_object() || !log.contains("Message") || !log["Message"].is_string())
                continue;
            ServerConsoleLine line;
            line.Message = log["Message"].get<std::string>();
            line.Type = log.value("Type", std::string("Output"));
            if (log.contains("Time") && log["Time"].is_number())
                line.Time = static_cast<time_t>(log["Time"].get<double>());
            lines.push_back(std::move(line));
        }
    }

    std::optional<std::vector<ServerConsolePlayer>> players;
    if (auto list = json.find("Players"); list != json.end() && list->is_array()) {
        players.emplace();
        std::vector<int64_t> ids;
        for (const nlohmann::json &entry : *list) {
            if (!entry.is_object() || !entry.contains("UserId") || !entry["UserId"].is_number_integer())
                continue;
            ServerConsolePlayer player;
            player.UserId = entry["UserId"].get<int64_t>();
            player.Name = entry.value("Name", std::string());
            ids.push_back(player.UserId);
            players->push_back(std::move(player));
        }
        mEmu->ReportGameServerPlayers(placeId, ids);
    }

    std::optional<int> maxPlayers;
    if (json.contains("MaxPlayers") && json["MaxPlayers"].is_number_integer())
        maxPlayers = json["MaxPlayers"].get<int>();

    std::vector<std::string> commands =
        mEmu->GetServerConsole()->Report(placeId, std::move(lines), std::move(players), maxPlayers);

    nlohmann::json reply = { {"Commands", nlohmann::json::array()} };
    for (const std::string &command : commands)
        reply["Commands"].push_back(command);

    evkeyvalq *headers = evhttp_request_get_output_headers(req);
    evhttp_add_header(headers, "Content-Type", "application/json");
    evbuffer *out = evbuffer_new();
    const std::string text = reply.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    evbuffer_add(out, text.data(), text.size());
    evhttp_send_reply(req, HTTP_OK, nullptr, out);
    evbuffer_free(out);
}
