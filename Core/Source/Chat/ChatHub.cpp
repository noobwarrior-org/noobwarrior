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
// File: ChatHub.cpp
// Started by: Hattozo
// Started on: 12/12/2026
// Description: Live chat sockets. See ChatHub.h.
#include <NoobWarrior/Chat/ChatHub.h>
#include <NoobWarrior/NoobWarrior.h>

#include <event2/buffer.h>
#include <event2/bufferevent.h>
#include <event2/http.h>
#include <event2/ws.h>

#include <algorithm>
#include <cctype>

using namespace NoobWarrior;

struct ChatHub::Socket {
    ChatHub *Owner { nullptr };
    evws_connection *Connection { nullptr };
    std::string Key;
};

namespace {
void OnMessage(evws_connection *, int, const unsigned char *, size_t, void *) {}

void OnClose(evws_connection *, void *self) {
    auto *socket = static_cast<ChatHub::Socket *>(self);
    socket->Connection = nullptr;
    socket->Owner->Remove(socket);
}

std::string NormalizeHost(std::string host) {
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return std::tolower(c); });
    for (const char *port : { ":80", ":443" })
        if (host.ends_with(port))
            host.resize(host.size() - std::char_traits<char>::length(port));
    return host;
}

// Browsers send cookies with a WebSocket handshake from any site, so only this site's pages may open one.
bool OriginMatchesHost(evhttp_request *req) {
    evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *origin = evhttp_find_header(headers, "Origin");
    if (origin == nullptr)
        return true;
    const char *host = evhttp_find_header(headers, "Host");
    if (host == nullptr)
        return false;
    std::string originHost = origin;
    if (size_t scheme = originHost.find("://"); scheme != std::string::npos)
        originHost.erase(0, scheme + 3);
    return NormalizeHost(originHost) == NormalizeHost(host);
}
}

ChatHub::ChatHub(Core *core) : mCore(core) {}

ChatHub::~ChatHub() {
    for (auto &[_, list] : mSockets) {
        for (auto &socket : list) {
            if (socket->Connection != nullptr) {
                evws_connection_set_closecb(socket->Connection, nullptr, nullptr);
                evws_connection_free(socket->Connection);
                socket->Connection = nullptr;
            }
        }
    }
    mSockets.clear();
}

ChatHub::OpenResult ChatHub::Open(evhttp_request *req, const std::string &key) {
    if (!OriginMatchesHost(req))
        return OpenResult::WrongOrigin;
    auto &list = mSockets[key];
    if (mTotal >= kMaxSockets || list.size() >= kMaxPerKey)
        return OpenResult::TooMany;

    auto socket = std::make_unique<Socket>();
    Socket *raw = socket.get();
    raw->Owner = this;
    raw->Key = key;
    raw->Connection = evws_new_session(req, OnMessage, raw, 0);
    if (raw->Connection == nullptr)
        return OpenResult::NotWebSocket;
    evws_connection_set_closecb(raw->Connection, OnClose, raw);
    list.push_back(std::move(socket));
    mTotal++;
    return OpenResult::Opened;
}

void ChatHub::Remove(Socket *socket) {
    auto found = mSockets.find(socket->Key);
    if (found == mSockets.end())
        return;
    auto &list = found->second;
    auto it = std::find_if(list.begin(), list.end(), [socket](const auto &s) { return s.get() == socket; });
    if (it == list.end())
        return;
    list.erase(it);
    mTotal--;
    if (list.empty())
        mSockets.erase(found);
}

size_t ChatHub::Push(const std::string &key, const std::string &text) {
    for (const Listener &listener : mListeners)
        listener(key, text);
    auto found = mSockets.find(key);
    if (found == mSockets.end())
        return 0;
    size_t sent = 0;
    std::vector<evws_connection *> stalled;
    for (auto &socket : found->second) {
        if (socket->Connection == nullptr)
            continue;
        evbuffer *queued = bufferevent_get_output(evws_connection_get_bufferevent(socket->Connection));
        if (evbuffer_get_length(queued) > kMaxQueuedOutput) {
            // A browser that stopped reading gets dropped; it reconnects and refetches.
            stalled.push_back(socket->Connection);
            continue;
        }
        evws_send_text(socket->Connection, text.c_str());
        sent++;
    }
    for (evws_connection *connection : stalled)
        evws_close(connection, WS_CR_NORMAL);
    return sent;
}

size_t ChatHub::Count(const std::string &key) const {
    auto found = mSockets.find(key);
    return found == mSockets.end() ? 0 : found->second.size();
}

void ChatHub::Close(const std::string &key) {
    auto found = mSockets.find(key);
    if (found == mSockets.end())
        return;
    std::vector<evws_connection *> open;
    for (auto &socket : found->second)
        if (socket->Connection != nullptr)
            open.push_back(socket->Connection);
    for (evws_connection *connection : open)
        evws_close(connection, WS_CR_NORMAL);
}

void ChatHub::AddListener(Listener listener) {
    mListeners.push_back(std::move(listener));
}
