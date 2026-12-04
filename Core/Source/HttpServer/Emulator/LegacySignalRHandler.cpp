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
// File: LegacySignalRHandler.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Classic ASP.NET SignalR transport for 2023-era UserNotificationHub clients.
#include <NoobWarrior/HttpServer/Emulator/LegacySignalRHandler.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <event2/buffer.h>
#include <event2/bufferevent.h>
#include <event2/event.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>
#include <event2/ws.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>

using namespace NoobWarrior;

namespace {
constexpr double kKeepAliveTimeoutSeconds = 20.0;
constexpr timeval kKeepAliveInterval {6, 0};

std::string QueryValue(evhttp_request *req, const char *name) {
    const evhttp_uri *uri = evhttp_request_get_evhttp_uri(req);
    const char *query = uri ? evhttp_uri_get_query(uri) : nullptr;
    if (!query)
        return {};
    evkeyvalq parameters {};
    if (evhttp_parse_query_str(query, &parameters) != 0)
        return {};
    ScopedHeaders cleanup(&parameters);
    const char *value = evhttp_find_header(&parameters, name);
    return value ? value : "";
}

std::string RequestPath(evhttp_request *req) {
    const evhttp_uri *uri = evhttp_request_get_evhttp_uri(req);
    const char *path = uri ? evhttp_uri_get_path(uri) : nullptr;
    std::string result = path ? path : "";
    while (result.size() > 1 && result.back() == '/')
        result.pop_back();
    return result;
}

void SendJson(evhttp_request *req, const nlohmann::json &body) {
    const std::string text = body.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json; charset=UTF-8");
    evbuffer *reply = evbuffer_new();
    evbuffer_add(reply, text.data(), text.size());
    evhttp_send_reply(req, HTTP_OK, nullptr, reply);
    evbuffer_free(reply);
}
}

struct LegacySignalRHandler::Connection {
    LegacySignalRHandler *Owner {nullptr};
    evws_connection *WebSocket {nullptr};
    event *KeepAlive {nullptr};
    int64_t UserId {0};
    std::string Token;
    uint64_t Sequence {0};
};

namespace NoobWarrior {
struct LegacySignalRCallbacks {
    static void OnMessage(evws_connection *webSocket, int, const unsigned char *data, size_t length, void *arg) {
        auto *connection = static_cast<LegacySignalRHandler::Connection *>(arg);
        const nlohmann::json message = nlohmann::json::parse(data, data + length, nullptr, false);
        if (message.is_discarded() || !message.is_object())
            return;

        const auto id = message.find("I");
        if (id == message.end())
            return;
        connection->Owner->mCore->Out("LegacySignalR", "Client invoked {}.{}",
                                      message.value("H", std::string("?")), message.value("M", std::string("?")));
        const std::string reply = nlohmann::json {{"I", id->is_string() ? id->get<std::string>() : id->dump()}}.dump();
        evws_send_text(webSocket, reply.c_str());
    }

    static void OnClose(evws_connection *, void *arg) {
        auto *connection = static_cast<LegacySignalRHandler::Connection *>(arg);
        connection->Owner->Remove(connection);
    }

    static void OnKeepAlive(evutil_socket_t, short, void *arg) {
        auto *connection = static_cast<LegacySignalRHandler::Connection *>(arg);
        evws_send_text(connection->WebSocket, "{}");
    }
};
}

LegacySignalRHandler::LegacySignalRHandler(ServerEmulator *emulator) : mEmulator(emulator) {}

LegacySignalRHandler::~LegacySignalRHandler() {
    for (Connection *connection : mConnections) {
        if (connection->KeepAlive) {
            event_del(connection->KeepAlive);
            event_free(connection->KeepAlive);
        }
        delete connection;
    }
}

void LegacySignalRHandler::OnRequest(evhttp_request *req, void *) {
    const std::string path = RequestPath(req);
    const size_t slash = path.find_last_of('/');
    const std::string action = slash == std::string::npos ? path : path.substr(slash + 1);
    const std::string basePath = slash == std::string::npos ? std::string() : path.substr(0, slash);

    if (action == "negotiate")
        Negotiate(req, basePath);
    else if (action == "connect" || action == "reconnect")
        Connect(req);
    else if (action == "start")
        Start(req);
    else if (action == "abort")
        Abort(req);
    else if (action == "ping")
        SendJson(req, {{"Response", "pong"}});
    else
        evhttp_send_error(req, HTTP_NOTFOUND, "Unsupported SignalR transport request");
}

void LegacySignalRHandler::Negotiate(evhttp_request *req, const std::string &basePath) {
    const std::string protocol = QueryValue(req, "clientProtocol");
    const std::string token = AuthUtil::RandomHex(16);
    SendJson(req, {
        {"Url", basePath},
        {"ConnectionToken", token},
        {"ConnectionId", token},
        {"KeepAliveTimeout", kKeepAliveTimeoutSeconds},
        {"DisconnectTimeout", 30.0},
        {"ConnectionTimeout", 110.0},
        {"TryWebSockets", true},
        {"ProtocolVersion", protocol.empty() ? "1.5" : protocol},
        {"TransportConnectTimeout", 5.0},
        {"LongPollDelay", 0.0},
    });
}

void LegacySignalRHandler::Connect(evhttp_request *req) {
    if (QueryValue(req, "transport") != "webSockets") {
        evhttp_send_error(req, HTTP_BADREQUEST, "Only the WebSockets transport is supported");
        return;
    }

    Registry *registry = mCore->GetRegistry();
    int64_t userId = registry->GetKeyValue<int64_t>("user.id").value_or(1);
    if (registry->GetKeyValue<bool>("emu.auth.enabled").value_or(false)) {
        if (std::optional<AuthUtil::SessionUser> user = mEmulator->ResolveJoiningUser(req))
            userId = user->id;
    }

    auto *connection = new Connection();
    connection->Owner = this;
    connection->UserId = userId;
    connection->Token = QueryValue(req, "connectionToken");
    connection->WebSocket = evws_new_session(req, &LegacySignalRCallbacks::OnMessage, connection, 0);
    if (!connection->WebSocket) {
        delete connection;
        mCore->Out("LegacySignalR", "Failed to upgrade the connect request to a WebSocket");
        return;
    }
    evws_connection_set_closecb(connection->WebSocket, &LegacySignalRCallbacks::OnClose, connection);

    bufferevent *bufferEvent = evws_connection_get_bufferevent(connection->WebSocket);
    connection->KeepAlive = event_new(bufferevent_get_base(bufferEvent), -1, EV_PERSIST,
                                      &LegacySignalRCallbacks::OnKeepAlive, connection);
    if (connection->KeepAlive)
        event_add(connection->KeepAlive, &kKeepAliveInterval);
    mConnections.push_back(connection);

    const std::string init = nlohmann::json {
        {"C", "s-0," + std::to_string(mNextMessageId++)}, {"S", 1}, {"M", nlohmann::json::array()}}.dump();
    evws_send_text(connection->WebSocket, init.c_str());
    mCore->Out("LegacySignalR", "Client connected (userId {}, {} open)", userId, mConnections.size());
}

// Roblox clients only report SignalR as connected, which 0.574 voice waits for, after the
// hub's subscriptionStatus("Subscribed", ...). It must follow the /start reply, which
// travels on another connection, hence the short delay.
void LegacySignalRHandler::Start(evhttp_request *req) {
    SendJson(req, {{"Response", "started"}});

    struct Pending {
        LegacySignalRHandler *Handler;
        std::string Token;
    };
    auto *pending = new Pending {this, QueryValue(req, "connectionToken")};
    constexpr timeval kDelay {0, 300000};
    bufferevent *bufferEvent = nullptr;
    for (Connection *connection : mConnections) {
        if (connection->Token == pending->Token)
            bufferEvent = evws_connection_get_bufferevent(connection->WebSocket);
    }
    if (bufferEvent == nullptr) {
        delete pending;
        return;
    }
    event_base_once(bufferevent_get_base(bufferEvent), -1, EV_TIMEOUT, [](evutil_socket_t, short, void *arg) {
        std::unique_ptr<Pending> pending(static_cast<Pending *>(arg));
        for (Connection *connection : pending->Handler->mConnections) {
            if (connection->Token != pending->Token)
                continue;
            const nlohmann::json detail {{"SequenceNumber", connection->Sequence}, {"NamespaceSequenceNumbers", nlohmann::json::object()}};
            const nlohmann::json frame {
                {"C", "s-0," + std::to_string(pending->Handler->mNextMessageId++)},
                {"M", nlohmann::json::array({{
                    {"H", "UserNotificationHub"},
                    {"M", "subscriptionStatus"},
                    {"A", nlohmann::json::array({"Subscribed", detail.dump()})},
                }})},
            };
            evws_send_text(connection->WebSocket, frame.dump().c_str());
            pending->Handler->mCore->Out("LegacySignalR", "Sent subscriptionStatus Subscribed (userId {})", connection->UserId);
        }
    }, pending, &kDelay);
}

void LegacySignalRHandler::Abort(evhttp_request *req) {
    const std::string token = QueryValue(req, "connectionToken");
    for (Connection *connection : mConnections) {
        if (!token.empty() && connection->Token == token) {
            evws_close(connection->WebSocket, 1000);
            break;
        }
    }
    evhttp_send_reply(req, HTTP_OK, nullptr, nullptr);
}

void LegacySignalRHandler::Remove(Connection *connection) {
    std::erase(mConnections, connection);
    if (connection->KeepAlive) {
        event_del(connection->KeepAlive);
        event_free(connection->KeepAlive);
    }
    mCore->Out("LegacySignalR", "Client disconnected (userId {}, {} open)", connection->UserId, mConnections.size());
    delete connection;
}

void LegacySignalRHandler::Notify(std::optional<int64_t> userId, const std::string &type, const std::string &detail) {
    mCore->RunOnEventLoop([this, userId, type, detail] { NotifyOnEventLoop(userId, type, detail); });
}

void LegacySignalRHandler::NotifyOnEventLoop(std::optional<int64_t> userId, const std::string &type,
                                             const std::string &detail) {
    size_t delivered = 0;
    for (Connection *connection : mConnections) {
        if (userId && connection->UserId != *userId)
            continue;
        const nlohmann::json frame {
            {"C", "s-0," + std::to_string(mNextMessageId++)},
            {"M", nlohmann::json::array({{
                {"H", "UserNotificationHub"},
                {"M", "notification"},
                {"A", nlohmann::json::array({type, detail, ++connection->Sequence})},
            }})},
        };
        evws_send_text(connection->WebSocket, frame.dump().c_str());
        ++delivered;
    }
    mCore->Out("LegacySignalR", "Delivered {} notification to {} connection(s)", type, delivered);
}
