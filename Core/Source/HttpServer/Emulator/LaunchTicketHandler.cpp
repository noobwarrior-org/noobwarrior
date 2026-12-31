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
// File: LaunchTicketHandler.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: One-time launch tickets for joining from the website.
#include <NoobWarrior/HttpServer/Emulator/LaunchTicketHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>

#include <nlohmann/json.hpp>
#include <openssl/rand.h>

#include <cstdlib>
#include <format>
#include <string_view>

using namespace NoobWarrior;

namespace {
constexpr auto kTicketLife = std::chrono::minutes(2);
constexpr int kMaxPerAccount = 5;

void SendJson(evhttp_request *req, int code, const nlohmann::json &body) {
    const std::string text = body.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evhttp_add_header(evhttp_request_get_output_headers(req), "Cache-Control", "no-store");
    evbuffer *buf = evbuffer_new();
    evbuffer_add(buf, text.data(), text.size());
    evhttp_send_reply(req, code, nullptr, buf);
    evbuffer_free(buf);
}
}

LaunchTicketHandler::LaunchTicketHandler(ServerEmulator* emu) : mEmu(emu) {}

void LaunchTicketHandler::Prune() {
    const auto now = std::chrono::steady_clock::now();
    for (auto it = mTickets.begin(); it != mTickets.end();)
        it = it->second.Expires <= now ? mTickets.erase(it) : std::next(it);
}

std::string LaunchTicketHandler::Mint(int64_t userId, int64_t placeId) {
    Prune();
    int open = 0;
    for (const auto &[_, t] : mTickets)
        if (t.UserId == userId)
            ++open;
    if (open >= kMaxPerAccount)
        return {};
    unsigned char bytes[32];
    if (RAND_bytes(bytes, sizeof(bytes)) != 1)
        return {};
    std::string ticket;
    for (unsigned char b : bytes)
        ticket += std::format("{:02x}", b);
    mTickets[ticket] = { userId, placeId, std::chrono::steady_clock::now() + kTicketLife };
    return ticket;
}

void LaunchTicketHandler::OnRequest(evhttp_request *req, void *userdata) {
    // GET /emu/v1/place-engine?placeId=: the era a place's servers run on, so the app can launch a
    // Player that can join them before any server exists.
    const char *uri = evhttp_request_get_uri(req);
    if (uri != nullptr && std::string_view(uri).find("/emu/v1/place-engine") != std::string_view::npos) {
        int64_t placeId = 0;
        evkeyvalq query;
        if (Handler::ParseQuery(uri, &query) == 0) {
            if (const char *v = evhttp_find_header(&query, "placeId"))
                placeId = std::strtoll(v, nullptr, 10);
            evhttp_clear_headers(&query);
        }
        std::optional<int> era = placeId > 0 ? mEmu->ChooseEraForPlace(placeId) : std::nullopt;
        bool allowEngineDownload = false;
        nlohmann::json engineDownloads = nlohmann::json::array();
        Core *core = mEmu->GetCore();
        Registry *registry = core != nullptr ? core->GetRegistry() : nullptr;
        if (core != nullptr && era.has_value() && (registry == nullptr ||
                registry->GetKeyValue<bool>("emu.auto_download_engines").value_or(true))) {
            const std::vector<DownloadableEngineInfo> offers = ListDownloadableEngines(
                core->GetInstalledEngines(), std::format("0.{}.0", *era));
            for (const auto &offer : offers) {
                nlohmann::json item = {{"Os", EngineOsAsQueryValue(offer.Os)}};
                if (offer.Architecture.has_value())
                    item["Arch"] = EngineArchitectureAsQueryValue(*offer.Architecture);
                engineDownloads.push_back(std::move(item));
            }
            allowEngineDownload = !offers.empty();
        }
        SendJson(req, 200, {
            {"Era", era.has_value() ? nlohmann::json(*era) : nlohmann::json(nullptr)},
            {"AllowEngineDownload", allowEngineDownload},
            {"EngineDownloads", engineDownloads},
        });
        return;
    }
    if (evhttp_request_get_command(req) != EVHTTP_REQ_POST) {
        SendJson(req, 405, {{"Error", "Send this as a POST."}});
        return;
    }
    std::string body;
    if (evbuffer *in = evhttp_request_get_input_buffer(req)) {
        body.resize(evbuffer_get_length(in));
        if (!body.empty())
            evbuffer_copyout(in, body.data(), body.size());
    }
    nlohmann::json json = nlohmann::json::parse(body, nullptr, false);
    const std::string ticket = json.is_object() ? json.value("Ticket", std::string()) : std::string();

    Prune();
    auto it = mTickets.find(ticket);
    if (ticket.empty() || it == mTickets.end()) {
        SendJson(req, 404, {{"Error", "This join link has expired. Press Play on the website again."}});
        return;
    }
    const Ticket found = it->second;
    mTickets.erase(it);

    EmuDb *master = mEmu->GetCore()->GetEmuDbManager()->GetMasterDatabase();
    if (master == nullptr || master->Fail()) {
        SendJson(req, 500, {{"Error", "The server has no usable master database."}});
        return;
    }
    std::optional<AuthUtil::SessionUser> user = AuthUtil::GetAccount(master, found.UserId);
    if (!user.has_value()) {
        SendJson(req, 404, {{"Error", "The account this link was made for no longer exists."}});
        return;
    }
    if (std::optional<AuthUtil::UserBan> ban = AuthUtil::GetActiveBan(master, user->id)) {
        SendJson(req, 403, {{"Error", AuthUtil::BanMessage(*ban)}});
        return;
    }

    const char *peer = "";
    uint16_t peerPort = 0;
    if (evhttp_connection *conn = evhttp_request_get_connection(req))
        evhttp_connection_get_peer(conn, &peer, &peerPort);
    std::string token = AuthUtil::CreateLoginSession(master, user->id, peer != nullptr ? peer : "", "noobWarrior app");
    if (token.empty()) {
        SendJson(req, 500, {{"Error", "Couldn't sign you in."}});
        return;
    }
    mCore->Out("LaunchTicketHandler", "{} joined place {} from the website", user->name, found.PlaceId);
    SendJson(req, 200, {{"Token", token}, {"UserId", user->id}, {"Name", user->name}, {"PlaceId", found.PlaceId}});
}
