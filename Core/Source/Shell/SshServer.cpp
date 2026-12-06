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
// File: SshServer.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: The SSH server. libevent owns the sockets and tells libssh when one is ready, and
//              libssh is only ever polled without waiting, so a slow client can't hold up the loop.
#include <NoobWarrior/Shell/SshServer.h>
#include <NoobWarrior/Shell/LineEditor.h>
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>

#include <event2/event.h>
#include <event2/listener.h>
#include <event2/util.h>

#include <libssh/libssh.h>
#include <libssh/server.h>
#include <libssh/callbacks.h>

#include <algorithm>
#include <format>
#include <mutex>
#include <optional>
#include <ostream>
#include <streambuf>

using namespace NoobWarrior;
using Clock = std::chrono::steady_clock;

namespace {
// Console output headed for an SSH channel. On a terminal, "\n" alone only moves down a line, so it
// becomes "\r\n" there.
class ChannelStreamBuf : public std::streambuf {
public:
    explicit ChannelStreamBuf(std::function<void(std::string_view)> send) : mSend(std::move(send)) {}

    bool TranslateNewlines { false };
protected:
    int_type overflow(int_type ch) override {
        if (traits_type::eq_int_type(ch, traits_type::eof()))
            return traits_type::not_eof(ch);
        Append(traits_type::to_char_type(ch));
        return ch;
    }

    std::streamsize xsputn(const char *text, std::streamsize count) override {
        for (std::streamsize i = 0; i < count; i++)
            Append(text[i]);
        return count;
    }

    int sync() override {
        if (!mBuffer.empty()) {
            std::string out = std::move(mBuffer);
            mBuffer.clear();
            mSend(out);
        }
        return 0;
    }
private:
    void Append(char c) {
        if (c == '\n' && TranslateNewlines && (mBuffer.empty() || mBuffer.back() != '\r'))
            mBuffer += '\r';
        mBuffer += c;
        if (mBuffer.size() >= 64 * 1024)
            sync();
    }

    std::function<void(std::string_view)> mSend;
    std::string mBuffer;
};

std::string AddressToString(const sockaddr *address) {
    char text[64] {};
    if (address->sa_family == AF_INET)
        evutil_inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in *>(address)->sin_addr, text, sizeof(text));
    else if (address->sa_family == AF_INET6)
        evutil_inet_ntop(AF_INET6, &reinterpret_cast<const sockaddr_in6 *>(address)->sin6_addr, text, sizeof(text));
    return text;
}
}

struct SshServer::Channel {
    Connection *Owner { nullptr };
    ssh_channel Handle { nullptr };
    ssh_channel_callbacks_struct Callbacks {};

    bool Pty { false };
    bool ShellRequested { false };
    std::optional<std::string> ExecCommand;
    bool Started { false };
    bool Finished { false };
    bool SentClose { false };
    bool RemoteClosed { false };
    bool InputEnded { false };
    Clock::time_point FinishedAt;

    // Output the client's window couldn't take yet.
    std::string Pending;
    // ssh_channel_write can take in a window adjustment from the client, whose callback flushes
    // again. Without this the inner flush resends bytes the outer one hasn't erased yet.
    bool Flushing { false };
    // Keys that came before the shell started, and unfinished lines when there's no terminal.
    std::string EarlyInput;
    std::string Input;

    std::unique_ptr<ChannelStreamBuf> OutBuf;
    std::unique_ptr<std::ostream> Out;
    std::unique_ptr<Console> Shell;
    std::unique_ptr<LineEditor> Editor;

    void Send(std::string_view text);
    void FlushPending();
    void Start();
    void Receive(std::string_view bytes);
    void EndInput();
    void Submit(const std::string &line);
    void Finish();
};

struct SshServer::Connection {
    SshServer *Server { nullptr };
    ssh_session Session { nullptr };
    ssh_event PollEvent { nullptr };
    event *ReadEvent { nullptr };
    event *Timer { nullptr };
    std::string Address;
    Clock::time_point ConnectedAt;
    bool KeyExchanged { false };
    bool Dropping { false };
    bool HadChannel { false };
    int AuthAttempts { 0 };
    std::optional<AuthUtil::SessionUser> User;
    ssh_server_callbacks_struct ServerCallbacks {};
    std::vector<std::unique_ptr<Channel>> Channels;

    ~Connection();
    void Pump();
    void Service();
    void Refuse(const std::string &message);
};

/////////////////////// Channel ///////////////////////

void SshServer::Channel::Send(std::string_view text) {
    if (SentClose || RemoteClosed || Owner->Dropping)
        return;
    Pending.append(text);
    FlushPending();
}

void SshServer::Channel::FlushPending() {
    if (Flushing)
        return;
    Flushing = true;
    while (!Pending.empty() && !SentClose && !RemoteClosed) {
        // Never more than the window, so libssh doesn't sit waiting for the client to make room.
        const uint32_t room = std::min<uint32_t>(ssh_channel_window_size(Handle), 32 * 1024);
        if (room == 0)
            break;
        const int written = ssh_channel_write(Handle, Pending.data(),
                                              static_cast<uint32_t>(std::min<size_t>(Pending.size(), room)));
        if (written == SSH_ERROR) {
            Owner->Dropping = true;
            Flushing = false;
            return;
        }
        if (written <= 0)
            break;
        Pending.erase(0, static_cast<size_t>(written));
    }
    Flushing = false;
    if (Pending.size() > kMaxPendingOutput) {
        Owner->Server->mCore->Out("SshServer", "Disconnecting {} because it stopped reading its output", Owner->Address);
        Owner->Dropping = true;
    }
}

void SshServer::Channel::Start() {
    Started = true;
    OutBuf->TranslateNewlines = Pty;
    Shell = std::make_unique<Console>(Owner->Server->mCore, Out.get(), nullptr);
    Shell->SetUser(*Owner->User);
    // Without a terminal it's a script being piped in, so it gets the same quiet mode as --no-shell.
    Shell->SetInteractive(Pty && !ExecCommand.has_value());

    if (Pty && !ExecCommand.has_value()) {
        Editor = std::make_unique<LineEditor>(LineEditor::Callbacks {
            [this](std::string_view text) { Send(text); },
            [this](const std::string &line) { Submit(line); },
            [this] {
                Shell->Interrupt();
                Out->flush();
            },
            [this] {
                Shell->EndOfInput();
                Out->flush();
                if (!Shell->IsRunning())
                    Finish();
            }
        });
    }

    Shell->Start();
    Out->flush();

    if (ExecCommand.has_value()) {
        Submit(*ExecCommand);
        Finish();
        return;
    }
    if (!EarlyInput.empty()) {
        std::string early = std::move(EarlyInput);
        EarlyInput.clear();
        Receive(early);
    }
    if (InputEnded)
        EndInput();
}

void SshServer::Channel::Receive(std::string_view bytes) {
    if (!Started) {
        if (EarlyInput.size() + bytes.size() <= LineEditor::kMaxLineLength * 4)
            EarlyInput.append(bytes);
        return;
    }
    if (Finished)
        return;
    if (Editor != nullptr) {
        Editor->Feed(bytes);
        return;
    }

    Input.append(bytes);
    size_t newline;
    while (!Finished && (newline = Input.find('\n')) != std::string::npos) {
        std::string line = Input.substr(0, newline);
        Input.erase(0, newline + 1);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        Submit(line);
    }
    if (Input.size() > LineEditor::kMaxLineLength)
        Input.clear();
}

void SshServer::Channel::EndInput() {
    if (!Started) {
        InputEnded = true;
        return;
    }
    if (Editor == nullptr && !Input.empty()) {
        std::string last = std::move(Input);
        Input.clear();
        Submit(last);
    }
    Finish();
}

void SshServer::Channel::Submit(const std::string &line) {
    if (Finished || Shell == nullptr)
        return;
    Shell->SubmitLine(line);
    Out->flush();
    if (!Shell->IsRunning())
        Finish();
}

void SshServer::Channel::Finish() {
    if (Finished)
        return;
    Finished = true;
    FinishedAt = Clock::now();
    if (Shell != nullptr)
        Shell->Stop();
}

/////////////////////// libssh callbacks ///////////////////////

namespace {
int OnChannelData(ssh_session, ssh_channel, void *data, uint32_t length, int isStderr, void *self) {
    if (!isStderr)
        static_cast<SshServer::Channel *>(self)->Receive(std::string_view(static_cast<const char *>(data), length));
    return static_cast<int>(length);
}

void OnChannelEof(ssh_session, ssh_channel, void *self) {
    static_cast<SshServer::Channel *>(self)->EndInput();
}

void OnChannelClose(ssh_session, ssh_channel, void *self) {
    auto *channel = static_cast<SshServer::Channel *>(self);
    channel->RemoteClosed = true;
    channel->Finish();
}

int OnPtyRequest(ssh_session, ssh_channel, const char *, int, int, int, int, void *self) {
    auto *channel = static_cast<SshServer::Channel *>(self);
    if (channel->Started)
        return SSH_ERROR;
    channel->Pty = true;
    return SSH_OK;
}

int OnPtyResize(ssh_session, ssh_channel, int, int, int, int, void *) {
    return SSH_OK;
}

int OnShellRequest(ssh_session, ssh_channel, void *self) {
    auto *channel = static_cast<SshServer::Channel *>(self);
    if (channel->ShellRequested || channel->ExecCommand.has_value())
        return SSH_ERROR;
    channel->ShellRequested = true;
    return SSH_OK;
}

int OnExecRequest(ssh_session, ssh_channel, const char *command, void *self) {
    auto *channel = static_cast<SshServer::Channel *>(self);
    if (channel->ShellRequested || channel->ExecCommand.has_value())
        return SSH_ERROR;
    channel->ExecCommand = command != nullptr ? command : "";
    return SSH_OK;
}

int OnWriteWontBlock(ssh_session, ssh_channel, uint32_t, void *self) {
    static_cast<SshServer::Channel *>(self)->FlushPending();
    return 0;
}

int OnAuthPassword(ssh_session, const char *user, const char *password, void *self) {
    auto *connection = static_cast<SshServer::Connection *>(self);
    return connection->Server->Authenticate(connection, user != nullptr ? user : "",
                                            password != nullptr ? password : "")
        ? SSH_AUTH_SUCCESS : SSH_AUTH_DENIED;
}

ssh_channel OnChannelOpen(ssh_session session, void *self) {
    auto *connection = static_cast<SshServer::Connection *>(self);
    if (!connection->User.has_value() || connection->Channels.size() >= SshServer::kMaxChannelsPerConnection)
        return nullptr;
    ssh_channel handle = ssh_channel_new(session);
    if (handle == nullptr)
        return nullptr;

    auto channel = std::make_unique<SshServer::Channel>();
    channel->Owner = connection;
    channel->Handle = handle;
    ssh_callbacks_init(&channel->Callbacks);
    channel->Callbacks.userdata = channel.get();
    channel->Callbacks.channel_data_function = OnChannelData;
    channel->Callbacks.channel_eof_function = OnChannelEof;
    channel->Callbacks.channel_close_function = OnChannelClose;
    channel->Callbacks.channel_pty_request_function = OnPtyRequest;
    channel->Callbacks.channel_pty_window_change_function = OnPtyResize;
    channel->Callbacks.channel_shell_request_function = OnShellRequest;
    channel->Callbacks.channel_exec_request_function = OnExecRequest;
    channel->Callbacks.channel_write_wontblock_function = OnWriteWontBlock;
    ssh_set_channel_callbacks(handle, &channel->Callbacks);

    SshServer::Channel *raw = channel.get();
    channel->OutBuf = std::make_unique<ChannelStreamBuf>([raw](std::string_view text) { raw->Send(text); });
    channel->Out = std::make_unique<std::ostream>(channel->OutBuf.get());
    connection->Channels.push_back(std::move(channel));
    connection->HadChannel = true;
    return handle;
}

void OnConnectionEvent(evutil_socket_t, short, void *self) {
    static_cast<SshServer::Connection *>(self)->Pump();
}

void OnListenerAccept(evconnlistener *, evutil_socket_t fd, sockaddr *address, int, void *self) {
    static_cast<SshServer *>(self)->Accept(static_cast<int64_t>(fd), AddressToString(address));
}
}

/////////////////////// Connection ///////////////////////

SshServer::Connection::~Connection() {
    if (ReadEvent != nullptr)
        event_free(ReadEvent);
    if (Timer != nullptr)
        event_free(Timer);
    for (auto &channel : Channels)
        ssh_remove_channel_callbacks(channel->Handle, &channel->Callbacks);
    Channels.clear();
    if (PollEvent != nullptr) {
        ssh_event_remove_session(PollEvent, Session);
        ssh_event_free(PollEvent);
    }
    if (Session != nullptr) {
        ssh_disconnect(Session);
        ssh_free(Session);
    }
}

void SshServer::Connection::Refuse(const std::string &message) {
    if (!message.empty()) {
        // Shown by the client above its password prompt, since the protocol has no other way to say why.
        ssh_string banner = ssh_string_from_char((message + "\r\n").c_str());
        if (banner != nullptr) {
            ssh_send_issue_banner(Session, banner);
            ssh_string_free(banner);
        }
    }
    // libssh can't send an empty list of sign-in methods, so this offers one that clients don't try
    // unless told to. They give up and disconnect themselves. Hanging up from this end instead would
    // throw away whatever they'd already sent, and Windows then resets the connection before the
    // refusal arrives.
    ssh_set_auth_methods(Session, SSH_AUTH_METHOD_HOSTBASED);
}

void SshServer::Connection::Pump() {
    if (!KeyExchanged) {
        const int rc = ssh_handle_key_exchange(Session);
        if (rc == SSH_OK) {
            KeyExchanged = true;
            PollEvent = ssh_event_new();
            if (PollEvent == nullptr || ssh_event_add_session(PollEvent, Session) != SSH_OK)
                Dropping = true;
        } else if (rc == SSH_ERROR) {
            Dropping = true;
        }
    }
    if (KeyExchanged && !Dropping && ssh_event_dopoll(PollEvent, 0) == SSH_ERROR)
        Dropping = true;
    if (!Dropping)
        Service();
    if (ssh_get_status(Session) & (SSH_CLOSED | SSH_CLOSED_ERROR))
        Dropping = true;
    if (!User.has_value() && Clock::now() - ConnectedAt > kLoginGraceTime)
        Dropping = true;
    if (Dropping)
        Server->Remove(this); // this is gone after here
}

void SshServer::Connection::Service() {
    for (auto &channel : Channels) {
        // Started here rather than in the request callbacks, so libssh has already queued its reply
        // to the request before any of the shell's output.
        if (!channel->Started && (channel->ShellRequested || channel->ExecCommand.has_value()))
            channel->Start();
        if (!channel->Pending.empty())
            channel->FlushPending();
        if (channel->Finished && !channel->SentClose && !channel->RemoteClosed) {
            channel->FlushPending();
            if (channel->Pending.empty() || Clock::now() - channel->FinishedAt > std::chrono::seconds(10)) {
                const int failed = channel->Shell != nullptr ? channel->Shell->GetFailedCount() : 0;
                ssh_channel_request_send_exit_status(channel->Handle, failed > 0 ? 1 : 0);
                ssh_channel_send_eof(channel->Handle);
                ssh_channel_close(channel->Handle);
                channel->SentClose = true;
            }
        }
    }

    for (auto it = Channels.begin(); it != Channels.end();) {
        Channel &channel = **it;
        if (!channel.RemoteClosed) {
            ++it;
            continue;
        }
        if (!channel.SentClose)
            ssh_channel_close(channel.Handle);
        ssh_remove_channel_callbacks(channel.Handle, &channel.Callbacks);
        ssh_channel_free(channel.Handle);
        it = Channels.erase(it);
    }

    if (HadChannel && Channels.empty())
        Dropping = true;
}

/////////////////////// SshServer ///////////////////////

SshServer::SshServer(Core *core) : mCore(core) {
    static std::once_flag initialized;
    std::call_once(initialized, [] {
        ssh_init();
        ssh_set_log_level(SSH_LOG_NOLOG);
    });
}

SshServer::~SshServer() {
    Stop();
}

std::filesystem::path SshServer::GetHostKeyPath() const {
    return mCore->GetUserDataDir() / "ssh" / "host_ed25519_key";
}

bool SshServer::LoadHostKey() {
    const std::filesystem::path path = GetHostKeyPath();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);

    ssh_key key = nullptr;
    if (std::filesystem::exists(path, ec)) {
        if (ssh_pki_import_privkey_file(path.string().c_str(), nullptr, nullptr, nullptr, &key) != SSH_OK) {
            mCore->Out("SshServer", "Couldn't read the host key at {}", path.string());
            return false;
        }
    } else {
        if (ssh_pki_generate_key(SSH_KEYTYPE_ED25519, nullptr, &key) != SSH_OK) {
            mCore->Out("SshServer", "Couldn't make a host key");
            return false;
        }
        if (ssh_pki_export_privkey_file(key, nullptr, nullptr, nullptr, path.string().c_str()) != SSH_OK) {
            mCore->Out("SshServer", "Couldn't save the host key to {}", path.string());
            ssh_key_free(key);
            return false;
        }
#ifndef _WIN32
        std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                                     std::filesystem::perm_options::replace, ec);
#endif
        mCore->Out("SshServer", "Made a new host key at {}", path.string());
    }

    unsigned char *hash = nullptr;
    size_t hashLength = 0;
    if (ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_SHA256, &hash, &hashLength) == SSH_OK) {
        if (char *fingerprint = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, hashLength)) {
            mFingerprint = fingerprint;
            ssh_string_free_char(fingerprint);
        }
        ssh_clean_pubkey_hash(&hash);
    }

    // The bind takes the key and frees it.
    if (ssh_bind_options_set(mBind, SSH_BIND_OPTIONS_IMPORT_KEY, key) != SSH_OK) {
        ssh_key_free(key);
        return false;
    }
    return true;
}

SshServer::Response SshServer::Start(const std::string &address, uint16_t port) {
    if (IsRunning())
        return Response::AlreadyRunning;

    mBind = ssh_bind_new();
    if (mBind == nullptr)
        return Response::HostKeyFailed;
    bool processConfig = false;
    ssh_bind_options_set(mBind, SSH_BIND_OPTIONS_PROCESS_CONFIG, &processConfig);
    int verbosity = SSH_LOG_NOLOG;
    ssh_bind_options_set(mBind, SSH_BIND_OPTIONS_LOG_VERBOSITY, &verbosity);
    ssh_bind_options_set(mBind, SSH_BIND_OPTIONS_BANNER, "noobWarrior");
    if (!LoadHostKey()) {
        ssh_bind_free(mBind);
        mBind = nullptr;
        return Response::HostKeyFailed;
    }

    const std::string host = address.empty() ? "0.0.0.0" : address;
    const std::string endpoint = host.find(':') != std::string::npos && host.front() != '['
        ? std::format("[{}]:{}", host, port) : std::format("{}:{}", host, port);
    sockaddr_storage storage {};
    int length = sizeof(storage);
    if (evutil_parse_sockaddr_port(endpoint.c_str(), reinterpret_cast<sockaddr *>(&storage), &length) != 0) {
        mCore->Out("SshServer", "\"{}\" isn't an address it can listen on", host);
        Stop();
        return Response::ListenFailed;
    }
    mListener = evconnlistener_new_bind(mCore->GetEventBase(), OnListenerAccept, this,
                                        LEV_OPT_CLOSE_ON_FREE | LEV_OPT_REUSEABLE | LEV_OPT_CLOSE_ON_EXEC, -1,
                                        reinterpret_cast<sockaddr *>(&storage), length);
    if (mListener == nullptr) {
        mCore->Out("SshServer", "Couldn't listen on {}. Is something else using the port?", endpoint);
        Stop();
        return Response::ListenFailed;
    }

    mPort = port;
    mCore->Out("SshServer", "Listening for SSH on {} (host key {})", endpoint, mFingerprint);
    return Response::Success;
}

void SshServer::Stop() {
    mConnections.clear();
    if (mListener != nullptr) {
        evconnlistener_free(mListener);
        mListener = nullptr;
    }
    if (mBind != nullptr) {
        ssh_bind_free(mBind);
        mBind = nullptr;
    }
    mPort = 0;
}

bool SshServer::IsRunning() const {
    return mListener != nullptr;
}

uint16_t SshServer::GetPort() const {
    return mPort;
}

size_t SshServer::GetConnectionCount() const {
    return mConnections.size();
}

const std::string &SshServer::GetHostKeyFingerprint() const {
    return mFingerprint;
}

void SshServer::Accept(int64_t fd, const std::string &address) {
    const auto socket = static_cast<evutil_socket_t>(fd);
    const size_t fromAddress = std::count_if(mConnections.begin(), mConnections.end(),
        [&](const std::unique_ptr<Connection> &c) { return c->Address == address; });
    if (mBind == nullptr || IsLockedOut(address) || mConnections.size() >= kMaxConnections ||
        fromAddress >= kMaxConnectionsPerAddress) {
        evutil_closesocket(socket);
        return;
    }

    ssh_session session = ssh_new();
    if (session == nullptr) {
        evutil_closesocket(socket);
        return;
    }
    if (ssh_bind_accept_fd(mBind, session, static_cast<socket_t>(socket)) != SSH_OK) {
        mCore->Out("SshServer", "Couldn't take the connection from {}: {}", address, ssh_get_error(mBind));
        // libssh only owns the socket once it was handed over.
        const bool owned = ssh_get_fd(session) == static_cast<socket_t>(socket);
        ssh_free(session);
        if (!owned)
            evutil_closesocket(socket);
        return;
    }
    ssh_set_blocking(session, 0);

    auto connection = std::make_unique<Connection>();
    Connection *raw = connection.get();
    raw->Server = this;
    raw->Session = session;
    raw->Address = address;
    raw->ConnectedAt = Clock::now();
    ssh_callbacks_init(&raw->ServerCallbacks);
    raw->ServerCallbacks.userdata = raw;
    raw->ServerCallbacks.auth_password_function = OnAuthPassword;
    raw->ServerCallbacks.channel_open_request_session_function = OnChannelOpen;
    ssh_set_server_callbacks(session, &raw->ServerCallbacks);
    ssh_set_auth_methods(session, SSH_AUTH_METHOD_PASSWORD);

    raw->ReadEvent = event_new(mCore->GetEventBase(), socket, EV_READ | EV_PERSIST, OnConnectionEvent, raw);
    // Catches anything libssh left half done, like output waiting on the client's window, and
    // enforces the login time limit.
    raw->Timer = event_new(mCore->GetEventBase(), -1, EV_PERSIST, OnConnectionEvent, raw);
    timeval interval { 0, 250 * 1000 };
    event_add(raw->ReadEvent, nullptr);
    event_add(raw->Timer, &interval);
    mConnections.push_back(std::move(connection));
    raw->Pump();
}

bool SshServer::Authenticate(Connection *connection, const std::string &name, const std::string &password) {
    if (IsLockedOut(connection->Address)) {
        connection->Refuse("Too many wrong passwords. Try again later.");
        return false;
    }

    EmuDb *db = mCore->GetEmuDbManager()->GetMasterDatabase();
    std::optional<AuthUtil::SessionUser> account = AuthUtil::CheckPassword(db, name, password);
    if (!account.has_value()) {
        RecordFailure(connection->Address);
        mCore->Out("SshServer", "Wrong name or password for \"{}\" from {}", name, connection->Address);
        if (++connection->AuthAttempts >= kMaxAuthAttempts)
            connection->Refuse("");
        return false;
    }
    if (std::optional<AuthUtil::UserBan> ban = AuthUtil::GetActiveBan(db, account->id)) {
        connection->Refuse(AuthUtil::BanMessage(*ban));
        mCore->Out("SshServer", "Refused \"{}\" from {} because the account is banned", account->name, connection->Address);
        return false;
    }
    if (!AuthUtil::HasPermission(mCore->GetRegistry(), *account, "shell")) {
        connection->Refuse("Your rank isn't high enough to use the shell.");
        mCore->Out("SshServer", "Refused \"{}\" from {} because their rank is too low", account->name, connection->Address);
        return false;
    }

    connection->User = account;
    mCore->Out("SshServer", "\"{}\" signed in from {}", account->name, connection->Address);
    return true;
}

bool SshServer::IsLockedOut(const std::string &address) {
    auto it = mFailures.find(address);
    if (it == mFailures.end())
        return false;
    if (Clock::now() - it->second.First > kLockoutWindow) {
        mFailures.erase(it);
        return false;
    }
    return it->second.Count >= kMaxFailuresPerAddress;
}

void SshServer::RecordFailure(const std::string &address) {
    Failures &failures = mFailures[address];
    if (failures.Count == 0 || Clock::now() - failures.First > kLockoutWindow) {
        failures.Count = 0;
        failures.First = Clock::now();
    }
    if (++failures.Count == kMaxFailuresPerAddress)
        mCore->Out("SshServer", "Locking out {} for a while after {} wrong passwords", address, failures.Count);
}

void SshServer::Remove(Connection *connection) {
    auto it = std::find_if(mConnections.begin(), mConnections.end(),
        [connection](const std::unique_ptr<Connection> &c) { return c.get() == connection; });
    if (it == mConnections.end())
        return;
    if ((*it)->User.has_value())
        mCore->Out("SshServer", "\"{}\" from {} disconnected", (*it)->User->name, (*it)->Address);
    mConnections.erase(it);
}
