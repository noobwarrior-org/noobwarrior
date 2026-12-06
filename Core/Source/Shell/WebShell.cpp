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
// File: WebShell.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: The shell in the control panel, over libevent's WebSockets.
#include <NoobWarrior/Shell/WebShell.h>
#include <NoobWarrior/Shell/LineEditor.h>
#include <NoobWarrior/Shell/TerminalStream.h>
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/NoobWarrior.h>

#include <event2/bufferevent.h>
#include <event2/buffer.h>
#include <event2/http.h>
#include <event2/ws.h>

#include <algorithm>
#include <cctype>
#include <ostream>

using namespace NoobWarrior;
using Clock = std::chrono::steady_clock;

struct WebShell::Session {
    WebShell *Owner { nullptr };
    evws_connection *Socket { nullptr };
    std::string Address;
    std::string Name;
    bool Closing { false };
    // Set while a message is being handled. A command can stop the HTTP server the socket belongs
    // to, which frees the socket and calls OnClose in the middle of it, and the session has to
    // outlive that.
    bool Busy { false };
    bool Gone { false };

    std::unique_ptr<TerminalStreamBuf> OutBuf;
    std::unique_ptr<std::ostream> Out;
    std::unique_ptr<Console> Shell;
    std::unique_ptr<LineEditor> Editor;

    void Send(std::string_view text);
    void Finish();
};

void WebShell::Session::Send(std::string_view text) {
    if (Closing || Socket == nullptr || text.empty())
        return;
    evbuffer *queued = bufferevent_get_output(evws_connection_get_bufferevent(Socket));
    if (evbuffer_get_length(queued) > kMaxQueuedOutput) {
        Finish();
        return;
    }
    // Binary, because a text frame has to be whole UTF-8 and a flush can land mid-character. The
    // page decodes it as a stream.
    evws_send_binary(Socket, text.data(), text.size());
}

void WebShell::Session::Finish() {
    if (Closing)
        return;
    if (Shell != nullptr) {
        Out->flush();
        Shell->Stop();
    }
    Closing = true;
    // libevent frees the socket once the close frame is out, and OnClose removes the session then.
    if (Socket != nullptr)
        evws_close(Socket, WS_CR_NORMAL);
}

namespace {
void OnMessage(evws_connection *, int, const unsigned char *data, size_t length, void *self) {
    auto *session = static_cast<WebShell::Session *>(self);
    if (session->Closing || session->Gone || length > WebShell::kMaxMessage)
        return;
    session->Busy = true;
    session->Editor->Feed(std::string_view(reinterpret_cast<const char *>(data), length));
    session->Busy = false;
    if (session->Gone) {
        session->Owner->Remove(session);
        return;
    }
    if (!session->Shell->IsRunning())
        session->Finish();
}

void OnClose(evws_connection *, void *self) {
    auto *session = static_cast<WebShell::Session *>(self);
    session->Socket = nullptr;
    session->Gone = true;
    if (!session->Busy)
        session->Owner->Remove(session);
}

std::string NormalizeHost(std::string host) {
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return std::tolower(c); });
    for (const char *port : { ":80", ":443" })
        if (host.ends_with(port))
            host.resize(host.size() - std::char_traits<char>::length(port));
    return host;
}

// A browser sends cookies with a WebSocket handshake from any site, so a page elsewhere could
// otherwise open a shell as whoever visits it. The ticket already stops that; this makes sure.
bool OriginMatchesHost(evhttp_request *req) {
    evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *origin = evhttp_find_header(headers, "Origin");
    if (origin == nullptr)
        return true; // not a browser
    const char *host = evhttp_find_header(headers, "Host");
    if (host == nullptr)
        return false;
    std::string originHost = origin;
    if (size_t scheme = originHost.find("://"); scheme != std::string::npos)
        originHost.erase(0, scheme + 3);
    return NormalizeHost(originHost) == NormalizeHost(host);
}
}

WebShell::WebShell(Core *core) : mCore(core) {}

WebShell::~WebShell() {
    for (auto &session : mSessions) {
        if (session->Socket != nullptr) {
            evws_connection_set_closecb(session->Socket, nullptr, nullptr);
            evws_connection_free(session->Socket);
            session->Socket = nullptr;
        }
    }
    mSessions.clear();
}

void WebShell::ForgetExpiredTickets() {
    const auto now = Clock::now();
    std::erase_if(mTickets, [now](const auto &entry) { return entry.second.Expires < now; });
}

std::string WebShell::MintTicket(const AuthUtil::SessionUser &user) {
    ForgetExpiredTickets();
    std::string ticket = AuthUtil::RandomHex(24);
    if (ticket.empty())
        return "";
    mTickets[ticket] = { user, Clock::now() + kTicketLifetime };
    return ticket;
}

WebShell::OpenResult WebShell::Open(evhttp_request *req, const std::string &ticket) {
    ForgetExpiredTickets();
    auto it = mTickets.find(ticket);
    if (ticket.empty() || it == mTickets.end())
        return OpenResult::BadTicket;
    if (!OriginMatchesHost(req))
        return OpenResult::WrongOrigin;
    if (mSessions.size() >= kMaxSessions)
        return OpenResult::TooManySessions;
    const AuthUtil::SessionUser user = it->second.User;
    mTickets.erase(it);

    // The request and its connection are freed by the upgrade, so read the address first.
    std::string address;
    if (evhttp_connection *connection = evhttp_request_get_connection(req)) {
        const char *peer = nullptr;
        uint16_t port = 0;
        evhttp_connection_get_peer(connection, &peer, &port);
        if (peer != nullptr)
            address = peer;
    }

    auto session = std::make_unique<Session>();
    Session *raw = session.get();
    raw->Owner = this;
    raw->Address = address;
    raw->Name = user.name;
    raw->Socket = evws_new_session(req, OnMessage, raw, 0);
    if (raw->Socket == nullptr)
        return OpenResult::NotWebSocket;
    evws_connection_set_closecb(raw->Socket, OnClose, raw);

    raw->OutBuf = std::make_unique<TerminalStreamBuf>([raw](std::string_view text) { raw->Send(text); });
    raw->OutBuf->TranslateNewlines = true;
    raw->Out = std::make_unique<std::ostream>(raw->OutBuf.get());
    raw->Shell = std::make_unique<Console>(mCore, raw->Out.get(), nullptr);
    raw->Shell->SetUser(user);
    raw->Editor = std::make_unique<LineEditor>(LineEditor::Callbacks {
        [raw](std::string_view text) { raw->Send(text); },
        [raw](const std::string &line) {
            raw->Shell->SubmitLine(line);
            raw->Out->flush();
        },
        [raw] {
            raw->Shell->Interrupt();
            raw->Out->flush();
        },
        [raw] {
            raw->Shell->EndOfInput();
            raw->Out->flush();
        }
    });
    mSessions.push_back(std::move(session));

    raw->Shell->Start();
    raw->Out->flush();
    mCore->Out("WebShell", "\"{}\" opened the shell from {}", user.name, address);
    return OpenResult::Opened;
}

void WebShell::Remove(Session *session) {
    auto it = std::find_if(mSessions.begin(), mSessions.end(),
        [session](const std::unique_ptr<Session> &s) { return s.get() == session; });
    if (it == mSessions.end())
        return;
    mCore->Out("WebShell", "\"{}\" from {} closed the shell", (*it)->Name, (*it)->Address);
    mSessions.erase(it);
}

size_t WebShell::GetSessionCount() const {
    return mSessions.size();
}
