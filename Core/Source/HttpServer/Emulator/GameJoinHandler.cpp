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
// File: GameJoinHandler.cpp
// Started by: Hattozo
// Started on: 5/26/2026
// Description:
#include <cpr/cpr.h>

#include <NoobWarrior/HttpServer/Emulator/GameJoinHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/Keychain/MasterKeychain.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#if !defined(_WIN32)
#include <netinet/in.h>
#else
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include <event2/buffer.h>

#include <optional>
#include <thread>

using namespace NoobWarrior;

GameJoinHandler::GameJoinHandler(ServerEmulator* emu) : mEmu(emu) {

}

namespace {
void SendJoinStatus(evhttp_request *req, const std::string &attemptId, int status, const std::string &message) {
    const nlohmann::json reply = {
        {"jobId", attemptId},
        {"status", status},
        {"joinScriptUrl", nullptr},
        {"authenticationUrl", "http://www.roblox.com/Login/Negotiate.ashx"},
        {"authenticationTicket", nullptr},
        {"message", message},
        {"joinScript", nullptr},
    };
    const std::string body = reply.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *buf = evbuffer_new();
    evbuffer_add(buf, body.data(), body.size());
    evhttp_send_reply(req, 200, nullptr, buf);
    evbuffer_free(buf);
}

// Worker thread. Works out what to send the host as .ROBLOSECURITY, the way the desktop join does:
// nothing when the host has auth off, a voucher from our master when the host trusts a master,
// otherwise a cached login for the host, otherwise a guest if the host allows guests.
bool ResolveHostSession(Core *core, const std::string &host, uint16_t port, const std::string &masterUrl,
                        const std::string &masterToken, const std::string &cachedHostToken,
                        std::string &token, std::string &error) {
    cpr::Response res = cpr::Get(cpr::Url{"https://" + host + ":" + std::to_string(port) + "/emu/v1/auth-info"},
        cpr::Timeout{std::chrono::seconds(8)}, cpr::VerifySsl{false});
    const nlohmann::json info = res.status_code == 200 ? nlohmann::json::parse(res.text, nullptr, false) : nlohmann::json();
    if (!info.is_object()) {
        error = "Couldn't reach the server hosting this game at " + host + ":" + std::to_string(port);
        return false;
    }
    if (!info.value("authEnabled", false)) {
        token.clear();
        return true;
    }
    const bool allowGuests = info.value("allowGuests", false);
    if (info.value("authType", std::string("master")) == "slave") {
        if (!masterUrl.empty() && !masterToken.empty()) {
            if (std::optional<std::string> voucher = core->MintJoinVoucher(masterUrl, masterToken,
                    info.value("authMasterUrl", std::string()), &error)) {
                token = *voucher;
                return true;
            }
        }
    } else if (!cachedHostToken.empty()) {
        token = cachedHostToken;
        return true;
    }
    if (allowGuests) {
        token.clear();
        return true;
    }
    if (error.empty())
        error = "The server hosting this game requires an account. Sign in to your master server in the Online window.";
    return false;
}
}

bool GameJoinHandler::HandleRemoteJoin(evhttp_request *req) {
    evbuffer *in = evhttp_request_get_input_buffer(req);
    std::string raw(in != nullptr ? evbuffer_get_length(in) : 0, '\0');
    if (!raw.empty())
        evbuffer_copyout(in, raw.data(), raw.size());
    nlohmann::json body = nlohmann::json::parse(raw, nullptr, false);
    if (!body.is_object() || !body.contains("placeId") || !body["placeId"].is_number_integer())
        return false;
    const int64_t placeId = body["placeId"].get<int64_t>();
    const std::string attemptId = body.value("gameJoinAttemptId", std::string("00000000-0000-0000-0000-000000000000"));

    if (!ServerEmulator::IsRemoteId(placeId)) {
        // Joining a local game after a remote one: stop routing to the old host.
        if (!mRemoteJoins.empty()) {
            mRemoteJoins.clear();
            mEmu->ClearProxyLayers();
        }
        return false;
    }

    const std::optional<ServerEmulator::RemoteGame> remote = mEmu->FindRemoteGameByPlace(placeId);
    if (!remote.has_value()) {
        SendJoinStatus(req, attemptId, 22, "This game is no longer listed on the primary server.");
        return true;
    }

    const auto now = std::chrono::steady_clock::now();
    auto it = mRemoteJoins.find(placeId);
    if (it != mRemoteJoins.end() && it->second.Status == RemoteJoin::State::Ready
        && now - it->second.Started > std::chrono::minutes(10))
        it = mRemoteJoins.erase(it);

    if (it == mRemoteJoins.end()) {
        RemoteJoin join;
        join.Host = remote->EmulatorIp;
        join.Port = remote->EmulatorPort;
        join.Started = now;
        mRemoteJoins[placeId] = join;

        std::string masterUrl, masterToken;
        if (Account *account = mCore->GetMasterKeychain()->GetActiveAccount(); account != nullptr) {
            masterUrl = account->Url;
            masterToken = account->Token;
        }
        const std::string cachedHostToken = mCore->GetCachedRemoteHostToken(join.Host, join.Port);
        mCore->Out("GameJoinHandler", "Getting a session for {} on {}:{}", remote->Name, join.Host, join.Port);
        std::thread([this, core = mCore, placeId, host = join.Host, port = join.Port, masterUrl, masterToken, cachedHostToken] {
            std::string token, error;
            const bool ok = ResolveHostSession(core, host, port, masterUrl, masterToken, cachedHostToken, token, error);
            core->RunOnEventLoop([this, placeId, ok, token, error] {
                auto pending = mRemoteJoins.find(placeId);
                if (pending == mRemoteJoins.end())
                    return;
                pending->second.Status = ok ? RemoteJoin::State::Ready : RemoteJoin::State::Failed;
                pending->second.Token = token;
                pending->second.Error = error;
            });
        }).detach();
        SendJoinStatus(req, attemptId, 0, "Connecting to " + remote->EmulatorName + "...");
        return true;
    }

    RemoteJoin &join = it->second;
    switch (join.Status) {
    case RemoteJoin::State::Preparing:
        SendJoinStatus(req, attemptId, 0, "Connecting to " + remote->EmulatorName + "...");
        return true;
    case RemoteJoin::State::Failed:
        mCore->Out("GameJoinHandler", "Can't join {}: {}", remote->Name, join.Error);
        SendJoinStatus(req, attemptId, 22, join.Error);
        mRemoteJoins.erase(it);
        return true;
    case RemoteJoin::State::Ready:
        break;
    }

    const std::vector<std::pair<std::string, uint16_t>> layers = mEmu->GetProxyLayers();
    if (layers.size() != 1 || layers.front() != std::make_pair(join.Host, join.Port))
        mCore->EnterRemoteHost(join.Host, join.Port, join.Token, remote->OriginRootPlaceId);

    // The host knows the place by its own id.
    body["placeId"] = remote->OriginRootPlaceId;
    const std::string rewritten = body.dump();
    evbuffer_drain(in, evbuffer_get_length(in));
    evbuffer_add(in, rewritten.data(), rewritten.size());
    return false;
}

bool GameJoinHandler::StartServerForJoiner(evhttp_request *req, int64_t placeId, std::string &refusal) {
    Registry *reg = mCore->GetRegistry();
    auto readInt = [reg](const std::string &key, int64_t fallback) {
        if (std::optional<int64_t> wide = reg->GetKeyValue<int64_t>(key))
            return *wide;
        if (std::optional<int> narrow = reg->GetKeyValue<int>(key))
            return static_cast<int64_t>(*narrow);
        return fallback;
    };

    const std::optional<AuthUtil::SessionUser> user = mEmu->ResolveJoiningUser(req);
    const int64_t rank = user.has_value() ? user->rank : kUserRankGuest;
    if (!AuthUtil::HasPermission(reg, user.has_value() ? user->id : 0, rank, "remote_start_server")) {
        refusal = "You do not have permission to start a game server.";
        return false;
    }

    const int64_t running = static_cast<int64_t>(mEmu->GetRunningGameServers().size()) + mEmu->CountStartingGameServers();
    if (running >= readInt("emu.servers.max_running", 4)) {
        refusal = "This server emulator is already running as many game servers as it allows.";
        return false;
    }

    const char *peer = "";
    uint16_t peerPort = 0;
    if (evhttp_connection *conn = evhttp_request_get_connection(req))
        evhttp_connection_get_peer(conn, &peer, &peerPort);
    const std::string joiner = user.has_value() && !user->isGuest ? "user:" + std::to_string(user->id) : std::string("ip:") + peer;
    const auto now = std::chrono::steady_clock::now();
    if (auto last = mLastServerStart.find(joiner); last != mLastServerStart.end()
        && now - last->second < std::chrono::seconds(readInt("emu.servers.start_cooldown", 30))) {
        refusal = "You started a server too recently. Try again in a moment.";
        return false;
    }

    // The server runs the era the game asks for (see ServerEmulator::ChooseEraForPlace). Android
    // and the WASM WebClient only have 749 clients, so they always get a 749 server.
    evkeyvalq *inHeaders = evhttp_request_get_input_headers(req);
    const char *userAgent = evhttp_find_header(inHeaders, "User-Agent");
    const bool isWasmClient = evhttp_find_header(inHeaders, "X-NoobWarrior-Wasm") != nullptr;
    const bool needs749 = isWasmClient
        || (userAgent != nullptr && std::string_view(userAgent).find("Android") != std::string_view::npos);
    const int serverEra = needs749 ? 749 : mEmu->ChooseEraForPlace(placeId).value_or(574);
    if (!mEmu->EnsureGameServer(placeId, &refusal, serverEra, true))
        return false;
    mLastServerStart[joiner] = now;
    mCore->Out("GameJoinHandler", "Started a server for place {} for {}", placeId, joiner);
    return true;
}

void GameJoinHandler::OnRequest(evhttp_request *req, void *userdata) {
    // A launched Player has no cookie, and 0.574's SignalR client (which voice needs) won't
    // connect until a .ROBLOSECURITY cookie exists.
    const char *cookies = evhttp_find_header(evhttp_request_get_input_headers(req), "Cookie");
    if (cookies == nullptr || std::string_view(cookies).find(".ROBLOSECURITY=") == std::string_view::npos) {
        evhttp_add_header(evhttp_request_get_output_headers(req), "Set-Cookie",
            ".ROBLOSECURITY=noobwarrior-local-session; Domain=.roblox.com; Path=/; "
            "Max-Age=2592000; Secure; HttpOnly; SameSite=None");
    }

    if (HandleRemoteJoin(req))
        return;

    // When joining a remote host, the host's emulator authors the join script (only it knows the real
    // game server address/port/place). But the joining PLAYER's identity (name, id) lives only on
    // this client, so we overlay it onto the host's join script before handing it back. The player's
    // avatar is a separate, purely-local concern (see AvatarFetchHandler).
    auto mergeIdentity = [this](std::vector<unsigned char> body) -> std::vector<unsigned char> {
        try {
            nlohmann::json j = nlohmann::json::parse(body);
            // Never overwrite an identity the host already authenticated (a real ticket, not the "1"
            // placeholder). The host is authoritative there, whatever our local auth setting is.
            std::string ticket = j.contains("authenticationTicket") && j["authenticationTicket"].is_string()
                ? j["authenticationTicket"].get<std::string>() : "";
            bool hostAuthenticated = !ticket.empty() && ticket != "1";
            if (!hostAuthenticated && j.contains("joinScript") && j["joinScript"].is_object()) {
                ApplyLocalIdentity(j["joinScript"]);
                std::string merged = j.dump();
                return std::vector<unsigned char>(merged.begin(), merged.end());
            }
        } catch (const nlohmann::json::exception &e) {
            mCore->Out("GameJoinHandler", "Couldn't merge local identity into proxied join script: {}", e.what());
        }
        return body; // not JSON / no joinScript / host-authenticated -> forward untouched
    };

    // Under auth the remote host authors the authoritative identity and mints the ticket, so we must
    // forward its join script untouched. Only overlay our local identity when auth is off.
    Registry *reg = mEmu->GetCore()->GetRegistry();
    bool authEnabled = reg != nullptr && reg->GetKeyValue<bool>("emu.auth.enabled").value_or(false);

    if (authEnabled) {
        if (mEmu->TryProxyRequest(req, [this](evhttp_request *r) { HandleLocally(r); })) {
            mCore->Out("GameJoinHandler", "Proxying join-game to joined remote emulator (host-authenticated)");
            return;
        }
    } else if (mEmu->TryProxyRequest(req, [this](evhttp_request *r) { HandleLocally(r); }, mergeIdentity)) {
        mCore->Out("GameJoinHandler", "Proxying join-game to joined remote emulator (with local identity)");
        return;
    }
    HandleLocally(req);
}

void GameJoinHandler::HandleLocally(evhttp_request *req) {
    const char* uri = evhttp_request_get_uri(req);
    evhttp_connection* conn = evhttp_request_get_connection(req);

    const char* peer_address = "";
    uint16_t peer_port {};
    
    if (conn != NULL)
        evhttp_connection_get_peer(conn, &peer_address, &peer_port);

    mCore->Out("GameJoinHandler", "join-game requested: {}", uri ? uri : "");

    int64_t placeId = 0;
    std::string gameJoinAttemptId = "00000000-0000-0000-0000-000000000000";
    if (evbuffer *buf = evhttp_request_get_input_buffer(req)) {
        size_t len = evbuffer_get_length(buf);
        if (len > 0) {
            std::string body(len, '\0');
            evbuffer_copyout(buf, body.data(), len);
            try {
                nlohmann::json in = nlohmann::json::parse(body);
                if (in.contains("placeId") && in["placeId"].is_number_integer())
                    placeId = in["placeId"].get<int64_t>();
                if (in.contains("gameJoinAttemptId") && in["gameJoinAttemptId"].is_string())
                    gameJoinAttemptId = in["gameJoinAttemptId"].get<std::string>();
            } catch (const nlohmann::json::exception &e) {
                mCore->Out("GameJoinHandler", "Body wasn't JSON ({}), continuing with defaults", e.what());
            }
        }
    }
    
    std::string localAddr;
    if (evhttp_connection *evcon = evhttp_request_get_connection(req)) {
        if (bufferevent *bev = evhttp_connection_get_bufferevent(evcon)) {
            evutil_socket_t fd = bufferevent_getfd(bev);
            struct sockaddr_storage addr;
            socklen_t addr_len = sizeof(addr);
            char ip_str[INET6_ADDRSTRLEN];
            if (getsockname(fd, (struct sockaddr*)&addr, &addr_len) == 0) {
                if (addr.ss_family == AF_INET) {
                    struct sockaddr_in *sin = (struct sockaddr_in*)&addr;
                    if (evutil_inet_ntop(AF_INET, &sin->sin_addr, ip_str, INET6_ADDRSTRLEN))
                        localAddr = ip_str;
                } else if (addr.ss_family == AF_INET6) {
                    struct sockaddr_in6 *sin6 = (struct sockaddr_in6*)&addr;
                    if (evutil_inet_ntop(AF_INET6, &sin6->sin6_addr, ip_str, INET6_ADDRSTRLEN))
                        localAddr = ip_str;
                }
            }
        }
    }

    Registry *reg = mEmu->GetCore()->GetRegistry();
    bool authEnabled = reg != nullptr && reg->GetKeyValue<bool>("emu.auth.enabled").value_or(false);

    auto sendWaiting = [&]() {
        // Keep the authentication gate intact even while there is no server. Otherwise an
        // unauthenticated caller could distinguish "waiting" from "authentication required".
        if (authEnabled && !mEmu->ResolveJoiningUser(req)
            && !reg->GetKeyValue<bool>("emu.auth.allow_guests").value_or(false)) {
            mCore->Out("GameJoinHandler", "Refused join: authentication required and guests disabled");
            nlohmann::json denied = {
                {"jobId", gameJoinAttemptId},
                {"status", 22},
                {"joinScriptUrl", nullptr},
                {"authenticationUrl", "http://www.roblox.com/Login/Negotiate.ashx"},
                {"authenticationTicket", nullptr},
                {"message", "Authentication required to join this server"},
                {"joinScript", nullptr},
            };
            evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
            evbuffer *deny = evbuffer_new();
            std::string denyBody = denied.dump();
            evbuffer_add(deny, denyBody.data(), denyBody.size());
            evhttp_send_reply(req, 200, nullptr, deny);
            evbuffer_free(deny);
            return;
        }

        if (placeId > 0 && reg != nullptr && reg->GetKeyValue<bool>("emu.servers.on_demand").value_or(false)
            && !mEmu->IsGameServerStarting(placeId)) {
            std::string refusal;
            if (!StartServerForJoiner(req, placeId, refusal)) {
                mCore->Out("GameJoinHandler", "Not starting a server for place {}: {}", placeId, refusal);
                SendJoinStatus(req, gameJoinAttemptId, 22, refusal);
                return;
            }
        }

        mCore->Out("GameJoinHandler", "No ready game server for placeId={}; returning waiting status", placeId);
        nlohmann::json waiting = {
            {"jobId", gameJoinAttemptId},
            {"status", 0}, // Waiting: the client may poll again, but must not start a game DataModel.
            {"joinScriptUrl", nullptr},
            {"authenticationUrl", "http://www.roblox.com/Login/Negotiate.ashx"},
            {"authenticationTicket", nullptr},
            // Browsers show this while they wait (wasm_play.lhp); Roblox clients may not.
            {"message", mCore->IsPreparingServerPlace(placeId)
                ? "The server is preparing this place. A large place can take a minute or two..."
                : "Waiting for an available server..."},
            {"joinScript", nullptr},
        };
        evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
        evbuffer *reply = evbuffer_new();
        std::string body = waiting.dump();
        evbuffer_add(reply, body.data(), body.size());
        evhttp_send_reply(req, 200, nullptr, reply);
        evbuffer_free(reply);
    };

    auto servers = mEmu->GetRunningGameServers();
    if (servers.empty()) {
        sendWaiting();
        return;
    }

    std::string address = "127.0.0.1";
    uint16_t port = 53640;
    const RunningInstance* chosen = nullptr;
    const time_t now = std::time(nullptr);
    for (const auto &s : servers) {
        if (!s.Port.has_value() || *s.Port == 0)
            continue;
        // Studio opens its port seconds before the game runs. A player let in that early never gets
        // the default player scripts, so the camera and controls stay dead until they rejoin. Wait
        // for the first player report, unless it never comes (the overlay plugin is off).
        constexpr time_t kStudioStartupGrace = 45;
        if (s.StudioHosted && !s.PlayerIds.has_value() && now - s.FirstSeen < kStudioStartupGrace)
            continue;
        if (placeId == 0 || (s.PlaceId.has_value() && *s.PlaceId == placeId)) {
            chosen = &s;
            break;
        }
    }
    if (chosen == nullptr) {
        // Teleport authorization may have just launched this place. Never fall back to a server for
        // another place while the destination Studio process is still starting; status 0 makes the
        // place launcher retry until the matching process registers its Hello ping.
        sendWaiting();
        return;
    }
    if (!chosen->Ip.empty()) address = chosen->Ip;
    port = *chosen->Port;
    if (placeId == 0 && chosen->PlaceId.has_value()) placeId = chosen->PlaceId.value();
    if (!IsLoopbackOrEmpty(peer_address)) {
        std::string advertised = mEmu->ResolveAdvertisedAddress(localAddr);
        if (!advertised.empty()) address = advertised;
    }
    if (placeId == 0) placeId = 1818;
    const int64_t universeId = mEmu->GetCore()->GetEmuDbManager()
        ->GetUniverseIdForPlace(placeId).value_or(placeId);

    mCore->Out("GameJoinHandler", "Issuing joinScript -> {}:{} placeId={}", address, port, placeId);

    nlohmann::json joinScript = {
        {"ClientPort", 0},
        {"MachineAddress", address},
        {"ServerPort", port},
        {"ServerConnections", nlohmann::json::array({ {{"Address", address}, {"Port", port}} })},
        {"DirectServerReturn", true},
        {"PepperId", 0},
        {"TokenValue", ""},
        {"PingUrl", ""},
        {"PingInterval", 120},
        {"UserName", "Player"},
        {"DisplayName", "Player"},
        {"HasVerifiedBadge", false},
        {"SeleniumTestMode", false},
        {"UserId", 1},
        {"RobloxLocale", "en_us"},
        {"GameLocale", "en_us"},
        {"SuperSafeChat", false},
        {"FlexibleChatEnabled", false},
        {"CharacterAppearance", ""},
        {"ClientTicket", "1"},
        {"GameId", gameJoinAttemptId},
        {"PlaceId", placeId},
        {"BaseUrl", "http://www.roblox.com/"},
        {"ChatStyle", "ClassicAndBubble"},
        {"CreatorId", 1},
        {"CreatorTypeEnum", "User"},
        {"MembershipType", "None"},
        {"AccountAge", 1000},
        {"CookieStoreFirstTimePlayKey", "rbx_evt_ftp"},
        {"CookieStoreFiveMinutePlayKey", "rbx_evt_fmp"},
        {"CookieStoreEnabled", false},
        {"IsUnknownOrUnder13", false},
        {"GameChatType", "AllUsers"},
        {"SessionId", gameJoinAttemptId},
        {"AnalyticsSessionId", gameJoinAttemptId},
        {"DataCenterId", 0},
        {"UniverseId", universeId},
        {"FollowUserId", 0},
        {"characterAppearanceId", 1},
        {"CountryCode", "US"},
        {"RandomSeed1", ""},
        {"ClientPublicKeyData", "Test"},
        {"PrivateServerOwnerID", 0},
        {"PrivateServerID", ""},
    };

    // Browser WASM clients connect to Studio 0.749's RbxTransport WebTransport listener instead of RakNet UDP.
    evkeyvalq *reqHeaders = evhttp_request_get_input_headers(req);
    const char *wasmHdr = evhttp_find_header(reqHeaders, "X-NoobWarrior-Wasm");
    const char *uaHdr = evhttp_find_header(reqHeaders, "User-Agent");
    const bool isWasmJoin = wasmHdr != nullptr
        || (uaHdr != nullptr && std::string_view(uaHdr).find("Mozilla/") != std::string_view::npos
            && std::string_view(uaHdr).find("Roblox/") == std::string_view::npos);
    if (isWasmJoin) {
        const uint16_t wtPort = static_cast<uint16_t>(port + ServerEmulator::kRbxTransportPortOffset);
        const std::string certHash = mCore->GetWebTransportCertHashBase64();
        nlohmann::json netStackCfg = {
            {"port", wtPort},
        };
        if (!certHash.empty())
            netStackCfg["certHashes"] = nlohmann::json::array({ certHash });
        const std::string cfgJson = netStackCfg.dump();
        std::string cfgB64(((cfgJson.size() + 2) / 3) * 4 + 1, '\0');
        int b64Len = EVP_EncodeBlock(
            reinterpret_cast<unsigned char*>(cfgB64.data()),
            reinterpret_cast<const unsigned char*>(cfgJson.data()),
            static_cast<int>(cfgJson.size()));
        cfgB64.resize(b64Len > 0 ? static_cast<size_t>(b64Len) : 0);

        joinScript["NetStackPort"] = wtPort;
        joinScript["NetStackTokenValue"] = "";
        joinScript["NetStackConfig"] = cfgB64;
        joinScript["GameFqdn"] = address;
        joinScript["gameFqdn"] = address;
        joinScript["IsLocalDebugRcc"] = true;
        mCore->Out("GameJoinHandler", "Attached WASM WebTransport config -> {}:{} (certHash={})",
                   address, wtPort, certHash);
    }

    std::string ticket = "1"; // 1 is just a placeholder ticket if the auth system is off

    if (!authEnabled) {
        ApplyLocalIdentity(joinScript);
    } else {
        EmuDb *master = mEmu->GetCore()->GetEmuDbManager()->GetMasterDatabase();

        std::optional<AuthUtil::SessionUser> user = mEmu->ResolveJoiningUser(req);
        if (!user && reg->GetKeyValue<bool>("emu.auth.allow_guests").value_or(false))
            user = AuthUtil::MakeGuestUser();

        if (!user) {
            mCore->Out("GameJoinHandler", "Refused join: authentication required and guests disabled");
            nlohmann::json denied = {
                {"jobId", gameJoinAttemptId},
                {"status", 22}, // non-2: the client treats this as a failed join
                {"joinScriptUrl", nullptr},
                {"authenticationUrl", "http://www.roblox.com/Login/Negotiate.ashx"},
                {"authenticationTicket", nullptr},
                {"message", "Authentication required to join this server"},
                {"joinScript", nullptr},
            };
            evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
            evbuffer *deny = evbuffer_new();
            std::string denyBody = denied.dump();
            evbuffer_add(deny, denyBody.data(), denyBody.size());
            evhttp_send_reply(req, 200, nullptr, deny);
            evbuffer_free(deny);
            return;
        }

        StampIdentity(joinScript, user->id, user->name, user->displayName);
        // Guests and federated users have no local DB row, so they carry their identity inside the
        // ticket; a local account gets a real single-use ticket from the master DB.
        ticket = user->isGuest     ? AuthUtil::EncodeGuestTicket(*user)
               : user->isFederated ? AuthUtil::EncodeFederatedTicket(*user)
                                    : AuthUtil::MintAuthTicket(master, user->id, placeId);
        if (ticket.empty()) {
            evhttp_send_error(req, HTTP_INTERNAL, "Failed to mint authentication ticket");
            return;
        }
        if (!user->isGuest && !user->isFederated && user->id > 0 && placeId > 0
                && master != nullptr && master->AllowsRuntimeWrites()) {
            Statement rec = master->PrepareStatement(
                "INSERT INTO UserRecentGame (UserId, PlaceId, Name, EmulatorHost, EmulatorPort, LastPlayed) "
                "VALUES (?, ?, '', '', 0, unixepoch()) "
                "ON CONFLICT(UserId, PlaceId, EmulatorHost, EmulatorPort) DO UPDATE SET LastPlayed = unixepoch();");
            if (!rec.Fail()) {
                rec.Bind(1, user->id);
                rec.Bind(2, placeId);
                if (rec.Step() == SQLITE_DONE)
                    master->MarkDirty();
            }
        }
        mCore->Out("GameJoinHandler", "Join for \"{}\" (id {})", user->name, user->id);
    }

    joinScript["ClientTicket"] = ticket;

    nlohmann::json response = {
        {"jobId", gameJoinAttemptId},
        {"status", 2}, // 2 == Done/ready to join
        {"joinScriptUrl", nullptr},
        {"authenticationUrl", "http://www.roblox.com/Login/Negotiate.ashx"},
        {"authenticationTicket", ticket},
        {"message", "Joining server"},
        {"joinScript", joinScript},
    };

    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer* reply = evbuffer_new();
    std::string body = response.dump();
    evbuffer_add(reply, body.data(), body.size());
    evhttp_send_reply(req, 200, nullptr, reply);
    evbuffer_free(reply);
}

void GameJoinHandler::ApplyLocalIdentity(nlohmann::json &joinScript) {
    const AuthUtil::SessionUser player = AuthUtil::LocalPlayer(mEmu->GetCore());
    StampIdentity(joinScript, player.id, player.name, player.displayName);
}

void GameJoinHandler::StampIdentity(nlohmann::json &joinScript, int64_t userId, const std::string &name,
                                    const std::string &displayName) {
    joinScript["UserId"] = userId;
    joinScript["UserName"] = name;
    joinScript["DisplayName"] = displayName;
    // characterAppearanceId is the user id the engine fetches the avatar for; keep it consistent with
    // UserId so /v1/avatar-fetch?userId=<UserId> resolves to this same player.
    joinScript["characterAppearanceId"] = userId;
}
