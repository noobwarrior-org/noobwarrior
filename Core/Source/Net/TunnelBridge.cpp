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
// File: TunnelBridge.cpp
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Event-driven multiplexed TLS streams and per-peer UDP forwarding over ICE or WebSocket relay.
#include "TunnelBridge.h"

#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>

#include <event2/buffer.h>
#include <event2/bufferevent.h>
#include <event2/event.h>
#include <event2/listener.h>
#include <nlohmann/json.hpp>
#include <rtc/rtc.hpp>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

using namespace NoobWarrior;

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Channel = std::shared_ptr<rtc::DataChannel>;
using Connection = rtc::PeerConnection;

constexpr size_t kMaxFramePayload = 16384;
constexpr size_t kBufferLimit = 2 * 1024 * 1024;
constexpr size_t kMaxStreamsPerPeer = 32;
constexpr size_t kMaxQueuedUdpPackets = 512;
constexpr auto kStreamIdleTimeout = 60s;

// 1-byte outer tag used when multiplexing emu-http and game-udp over a single WebSocket relay.
constexpr std::byte kWsTagReady { 0x00 };
constexpr std::byte kWsTagHttp { 0x01 };
constexpr std::byte kWsTagGame { 0x02 };

enum class FrameType : uint8_t {
    Open = 1,
    Data = 2,
    Close = 3,
    Reset = 4,
};

sockaddr_in MakeLoopbackAddr(uint16_t port) {
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return address;
}

uint16_t GetSocketLocalPort(evutil_socket_t fd) {
    sockaddr_in address {};
    ev_socklen_t len = sizeof(address);
    if (getsockname(fd, reinterpret_cast<sockaddr *>(&address), &len) != 0)
        return 0;
    return ntohs(address.sin_port);
}

void ShutdownSocketWrite(evutil_socket_t fd) {
    if (fd == -1)
        return;
#ifdef _WIN32
    shutdown(fd, SD_SEND);
#else
    shutdown(fd, SHUT_WR);
#endif
}

struct OwnedSocket {
    evutil_socket_t Fd { -1 };

    ~OwnedSocket() {
        Reset();
    }

    void Reset() {
        if (Fd != -1) {
            evutil_closesocket(Fd);
            Fd = -1;
        }
    }

    bool BindLoopback(int socketType) {
        Reset();
        Fd = socket(AF_INET, socketType, 0);
        if (Fd == -1)
            return false;
        if (evutil_make_socket_nonblocking(Fd) != 0) {
            Reset();
            return false;
        }
        sockaddr_in addr = MakeLoopbackAddr(0);
        if (bind(Fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
            Reset();
            return false;
        }
        return true;
    }
};
} // namespace

struct TunnelBridge::Impl : std::enable_shared_from_this<Impl> {
    struct Stream {
        Impl *Owner { nullptr };
        ServerEmulator *Emulator { nullptr };
        uint32_t Id { 0 };
        uint16_t TunneledSourcePort { 0 };
        bufferevent *Buffer { nullptr };
        Clock::time_point LastActivity { Clock::now() };
        bool LocalEof { false };
        bool SentClose { false };
        bool RemoteClosed { false };
        bool ShutdownWriteDone { false };
        bool Error { false };

        ~Stream() {
            if (Buffer != nullptr)
                bufferevent_free(Buffer);
            if (TunneledSourcePort != 0 && Emulator != nullptr)
                Emulator->UnregisterTunneledPeerPort(TunneledSourcePort);
        }

        static void OnRead(bufferevent *, void *ctx) {
            auto *stream = static_cast<Stream *>(ctx);
            stream->Owner->FlushStreamToChannel(stream->Id);
        }

        static void OnWrite(bufferevent *, void *ctx) {
            auto *stream = static_cast<Stream *>(ctx);
            stream->Owner->CheckStreamDrainComplete(stream->Id);
        }

        static void OnEvent(bufferevent *, short flags, void *ctx) {
            auto *stream = static_cast<Stream *>(ctx);
            if (flags & BEV_EVENT_EOF)
                stream->LocalEof = true;
            if (flags & (BEV_EVENT_TIMEOUT | BEV_EVENT_ERROR))
                stream->Error = true;
            stream->Owner->FlushStreamToChannel(stream->Id);
        }

        bool Start(Impl *owner, ServerEmulator *emu, uint32_t id, OwnedSocket &sock, uint16_t targetPort) {
            Owner = owner;
            Emulator = emu;
            Id = id;

            if (targetPort != 0) {
                TunneledSourcePort = GetSocketLocalPort(sock.Fd);
                if (TunneledSourcePort == 0)
                    return false;
                emu->RegisterTunneledPeerPort(TunneledSourcePort);
            }

            Buffer = bufferevent_socket_new(emu->GetCore()->GetEventBase(), sock.Fd, BEV_OPT_CLOSE_ON_FREE);
            if (Buffer == nullptr)
                return false;
            sock.Fd = -1; // Ownership transferred to bufferevent.

            bufferevent_setcb(Buffer, OnRead, OnWrite, OnEvent, this);
            bufferevent_setwatermark(Buffer, EV_READ, 0, kBufferLimit);
            bufferevent_enable(Buffer, EV_READ | EV_WRITE);

            if (targetPort != 0) {
                sockaddr_in dest = MakeLoopbackAddr(targetPort);
                if (bufferevent_socket_connect(Buffer, reinterpret_cast<sockaddr *>(&dest), sizeof(dest)) != 0)
                    return false;
            }
            return true;
        }
    };

    ServerEmulator *mEmulator { nullptr };
    Core *mCore { nullptr };
    uint16_t mTargetHttpsPort { 0 };
    sockaddr_in mGameAddress {};
    std::function<void()> mOnStateChanged;
    std::string mIdentity;

    // ICE/WebRTC transport state
    std::shared_ptr<Connection> mPeer;
    Channel mHttpChannel;
    Channel mGameChannel;

    // WebSocket relay transport state
    bool mWsMode { false };
    std::shared_ptr<rtc::WebSocket> mWebSocket;
    bool mWsPaired { false };
    bool mWsClosed { false };
    std::atomic<size_t> mWsBytesIn { 0 };
    std::atomic<size_t> mWsBytesOut { 0 };

    // Cross-thread staging filled by libdatachannel callbacks and drained on the Core event loop.
    std::mutex mCallbackMutex;
    Channel mPendingHttpChannel;
    Channel mPendingGameChannel;
    std::deque<rtc::binary> mIncomingHttp;
    std::deque<rtc::binary> mIncomingGame;
    bool mPendingWsPaired { false };
    bool mPendingWsClosed { false };
    bool mProtocolError { false };
    std::string mCallbackFailure;

    std::atomic<bool> mWakeupPending { false };
    bool mShutdown { false };
    bool mBridgesBound { false };
    bool mFailed { false };
    std::string mFailureReason;

    evconnlistener *mListener { nullptr };
    OwnedSocket mUdpSocket;
    event *mUdpReadEvent { nullptr };
    uint16_t mLocalTcpPort { 0 };
    uint16_t mLocalUdpPort { 0 };

    uint32_t mNextStreamId { 0 };
    std::unordered_map<uint32_t, Stream> mStreams;

    Impl(ServerEmulator *emu, uint16_t targetHttpsPort, uint16_t gamePort,
         std::function<void()> onStateChanged, bool wsMode)
        : mEmulator(emu),
          mCore(emu->GetCore()),
          mTargetHttpsPort(targetHttpsPort),
          mGameAddress(MakeLoopbackAddr(gamePort)),
          mOnStateChanged(std::move(onStateChanged)),
          mWsMode(wsMode) {}

    ~Impl() {
        Shutdown();
    }

    void Shutdown() {
        if (mShutdown)
            return;
        mShutdown = true;
        mOnStateChanged = {};

        if (mListener != nullptr) {
            evconnlistener_free(mListener);
            mListener = nullptr;
        }
        if (mUdpReadEvent != nullptr) {
            event_free(mUdpReadEvent);
            mUdpReadEvent = nullptr;
        }
        mUdpSocket.Reset();
        mStreams.clear();

        if (mWebSocket) {
            mWebSocket->resetCallbacks();
            mWebSocket->close();
            mWebSocket.reset();
        }
        if (mHttpChannel) {
            mHttpChannel->resetCallbacks();
            mHttpChannel->close();
            mHttpChannel.reset();
        }
        if (mGameChannel) {
            mGameChannel->resetCallbacks();
            mGameChannel->close();
            mGameChannel.reset();
        }
        if (mPeer) {
            mPeer->resetCallbacks();
            mPeer->close();
            mPeer.reset();
        }
    }

    void ScheduleWakeup() {
        if (mShutdown)
            return;
        bool expected = false;
        if (!mWakeupPending.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
            return;
        mCore->RunOnEventLoop([weak = weak_from_this()]() {
            if (auto self = weak.lock()) {
                self->mWakeupPending.store(false, std::memory_order_release);
                self->OnWakeup();
            }
        });
    }

    bool IsTransportOpen() const {
        if (mWsMode)
            return mWebSocket && mWebSocket->isOpen() && mWsPaired;
        return mHttpChannel && mGameChannel && mHttpChannel->isOpen() && mGameChannel->isOpen();
    }

    size_t HttpBufferedAmount() const {
        if (mWsMode)
            return mWebSocket ? mWebSocket->bufferedAmount() : kBufferLimit;
        return mHttpChannel ? mHttpChannel->bufferedAmount() : kBufferLimit;
    }

    size_t GameBufferedAmount() const {
        if (mWsMode)
            return mWebSocket ? mWebSocket->bufferedAmount() : kBufferLimit;
        return mGameChannel ? mGameChannel->bufferedAmount() : kBufferLimit;
    }

    size_t MaxGameMessageSize() const {
        if (mWsMode)
            return mWebSocket ? mWebSocket->maxMessageSize() : 0;
        return mGameChannel ? mGameChannel->maxMessageSize() : 0;
    }

    void AttachDataChannelCallbacks(const Channel &channel, bool isHttp) {
        if (isHttp)
            channel->setBufferedAmountLowThreshold(kBufferLimit / 2);

        channel->onOpen([weak = weak_from_this()]() {
            if (auto self = weak.lock())
                self->ScheduleWakeup();
        });
        channel->onClosed([weak = weak_from_this()]() {
            if (auto self = weak.lock())
                self->ScheduleWakeup();
        });
        channel->onBufferedAmountLow([weak = weak_from_this()]() {
            if (auto self = weak.lock())
                self->ScheduleWakeup();
        });
        channel->onMessage(
            [weak = weak_from_this(), isHttp](rtc::binary data) {
                auto self = weak.lock();
                if (!self)
                    return;
                {
                    std::lock_guard lock(self->mCallbackMutex);
                    if (isHttp) {
                        self->mIncomingHttp.push_back(std::move(data));
                    } else {
                        if (self->mIncomingGame.size() >= kMaxQueuedUdpPackets)
                            self->mIncomingGame.pop_front();
                        self->mIncomingGame.push_back(std::move(data));
                    }
                }
                self->ScheduleWakeup();
            },
            [weak = weak_from_this()](rtc::string) {
                auto self = weak.lock();
                if (!self)
                    return;
                {
                    std::lock_guard lock(self->mCallbackMutex);
                    self->mProtocolError = true;
                    self->mCallbackFailure = "Unexpected text frame on binary tunnel channel";
                }
                self->ScheduleWakeup();
            });
    }

    void AttachWebSocketCallbacks(const std::shared_ptr<rtc::WebSocket> &ws) {
        ws->setBufferedAmountLowThreshold(kBufferLimit / 2);

        ws->onOpen([weak = weak_from_this()]() {
            if (auto self = weak.lock())
                self->ScheduleWakeup();
        });
        ws->onClosed([weak = weak_from_this()]() {
            if (auto self = weak.lock()) {
                {
                    std::lock_guard lock(self->mCallbackMutex);
                    self->mPendingWsClosed = true;
                }
                self->ScheduleWakeup();
            }
        });
        ws->onError([weak = weak_from_this()](std::string err) {
            if (auto self = weak.lock()) {
                {
                    std::lock_guard lock(self->mCallbackMutex);
                    self->mProtocolError = true;
                    self->mCallbackFailure = err.empty() ? "WebSocket relay error" : std::move(err);
                }
                self->ScheduleWakeup();
            }
        });
        ws->onBufferedAmountLow([weak = weak_from_this()]() {
            if (auto self = weak.lock())
                self->ScheduleWakeup();
        });
        ws->onMessage(
            [weak = weak_from_this()](rtc::binary data) {
                auto self = weak.lock();
                if (!self || data.empty())
                    return;
                self->mWsBytesIn.fetch_add(data.size(), std::memory_order_relaxed);
                {
                    std::lock_guard lock(self->mCallbackMutex);
                    const std::byte tag = data[0];
                    if (tag == kWsTagReady) {
                        self->mPendingWsPaired = true;
                    } else if (tag == kWsTagHttp && data.size() > 1) {
                        rtc::binary inner(data.begin() + 1, data.end());
                        self->mIncomingHttp.push_back(std::move(inner));
                    } else if (tag == kWsTagGame && data.size() > 1) {
                        if (self->mIncomingGame.size() >= kMaxQueuedUdpPackets)
                            self->mIncomingGame.pop_front();
                        rtc::binary inner(data.begin() + 1, data.end());
                        self->mIncomingGame.push_back(std::move(inner));
                    }
                }
                self->ScheduleWakeup();
            },
            [weak = weak_from_this()](rtc::string) {
                auto self = weak.lock();
                if (!self)
                    return;
                {
                    std::lock_guard lock(self->mCallbackMutex);
                    self->mProtocolError = true;
                    self->mCallbackFailure = "Unexpected text frame on WebSocket relay";
                }
                self->ScheduleWakeup();
            });
    }

    void MarkFailed(std::string reason) {
        if (mFailed)
            return;
        mFailed = true;
        mFailureReason = std::move(reason);
        NotifyStateChanged();
    }

    void NotifyStateChanged() {
        if (!mShutdown && mOnStateChanged)
            mOnStateChanged();
    }

    void SendHttpFrame(uint32_t streamId, FrameType type, evbuffer *input = nullptr) {
        if (!IsTransportOpen())
            return;
        const size_t payloadSize = input != nullptr ? std::min(kMaxFramePayload, evbuffer_get_length(input)) : 0;
        const size_t prefix = mWsMode ? 1 : 0;
        rtc::binary packet(prefix + 5 + payloadSize);
        if (mWsMode)
            packet[0] = kWsTagHttp;

        const uint32_t networkId = htonl(streamId);
        std::memcpy(packet.data() + prefix, &networkId, 4);
        packet[prefix + 4] = static_cast<std::byte>(type);
        if (payloadSize > 0)
            evbuffer_remove(input, packet.data() + prefix + 5, payloadSize);

        try {
            if (mWsMode) {
                mWsBytesOut.fetch_add(packet.size(), std::memory_order_relaxed);
                mWebSocket->send(std::move(packet));
            } else {
                mHttpChannel->send(std::move(packet));
            }
        } catch (const std::exception &e) {
            MarkFailed(e.what());
        }
    }

    void BindLoopbackBridges() {
        if (mBridgesBound)
            return;
        if (!mUdpSocket.BindLoopback(SOCK_DGRAM)) {
            MarkFailed("Could not bind loopback UDP bridge socket");
            return;
        }
        mLocalUdpPort = GetSocketLocalPort(mUdpSocket.Fd);

        mUdpReadEvent = event_new(
            mCore->GetEventBase(), mUdpSocket.Fd, EV_READ | EV_PERSIST,
            [](evutil_socket_t, short, void *ctx) { static_cast<Impl *>(ctx)->OnUdpReadable(); },
            this);
        if (mUdpReadEvent == nullptr || event_add(mUdpReadEvent, nullptr) != 0) {
            MarkFailed("Could not attach UDP reader event");
            return;
        }

        if (mTargetHttpsPort == 0) {
            sockaddr_in listenAddr = MakeLoopbackAddr(0);
            mListener = evconnlistener_new_bind(
                mCore->GetEventBase(), OnTcpAccept, this, LEV_OPT_CLOSE_ON_FREE, 32,
                reinterpret_cast<sockaddr *>(&listenAddr), sizeof(listenAddr));
            if (mListener == nullptr) {
                MarkFailed("Could not bind loopback TCP bridge listener");
                return;
            }
            mLocalTcpPort = GetSocketLocalPort(evconnlistener_get_fd(mListener));
        }
        mBridgesBound = true;
    }

    static void OnTcpAccept(evconnlistener *, evutil_socket_t fd, sockaddr *, int, void *ctx) {
        auto &self = *static_cast<Impl *>(ctx);
        OwnedSocket accepted {fd};
        if (self.mShutdown || self.mFailed || !self.IsTransportOpen())
            return;
        if (self.mStreams.size() >= kMaxStreamsPerPeer)
            return;

        const uint32_t streamId = ++self.mNextStreamId;
        if (!self.mStreams[streamId].Start(&self, self.mEmulator, streamId, accepted, 0)) {
            self.mStreams.erase(streamId);
            return;
        }
        self.SendHttpFrame(streamId, FrameType::Open);
    }

    void OnUdpReadable() {
        if (mShutdown || mFailed || !IsTransportOpen())
            return;

        const size_t prefix = mWsMode ? 1 : 0;
        std::array<char, 65536> buffer;
        if (mWsMode)
            buffer[0] = static_cast<char>(kWsTagGame);
        buffer[prefix] = 0; // PortIndex = 0 (active game server RakNet UDP port).

        for (int i = 0; i < 64; ++i) {
            sockaddr_in from {};
            ev_socklen_t fromLen = sizeof(from);
            const int bytesRead = recvfrom(mUdpSocket.Fd, buffer.data() + prefix + 1,
                                           static_cast<int>(buffer.size() - prefix - 1), 0,
                                           reinterpret_cast<sockaddr *>(&from), &fromLen);
            if (bytesRead <= 0)
                break;
            if (from.sin_addr.s_addr != htonl(INADDR_LOOPBACK))
                continue;
            if (mTargetHttpsPort == 0 && mGameAddress.sin_port == 0)
                mGameAddress = from;
            if (from.sin_port != mGameAddress.sin_port)
                continue;
            const size_t frameSize = prefix + 1 + static_cast<size_t>(bytesRead);
            if (GameBufferedAmount() < kBufferLimit && frameSize <= MaxGameMessageSize()) {
                try {
                    if (mWsMode) {
                        mWsBytesOut.fetch_add(frameSize, std::memory_order_relaxed);
                        mWebSocket->send(reinterpret_cast<const std::byte *>(buffer.data()), frameSize);
                    } else {
                        mGameChannel->send(reinterpret_cast<const std::byte *>(buffer.data()), frameSize);
                    }
                } catch (const std::exception &e) {
                    MarkFailed(e.what());
                    return;
                }
            }
        }
    }

    void HandleIncomingHttpFrame(const rtc::binary &packet) {
        if (packet.size() < 5 || packet.size() > 5 + kMaxFramePayload) {
            MarkFailed("Invalid tunnel frame size");
            return;
        }
        uint32_t streamId = 0;
        std::memcpy(&streamId, packet.data(), 4);
        streamId = ntohl(streamId);
        const auto type = static_cast<FrameType>(packet[4]);

        auto it = mStreams.find(streamId);
        if (type == FrameType::Open) {
            if (mTargetHttpsPort == 0 || it != mStreams.end() || mStreams.size() >= kMaxStreamsPerPeer) {
                SendHttpFrame(streamId, FrameType::Reset);
                return;
            }
            OwnedSocket sock;
            if (!sock.BindLoopback(SOCK_STREAM) ||
                !mStreams[streamId].Start(this, mEmulator, streamId, sock, mTargetHttpsPort)) {
                mStreams.erase(streamId);
                SendHttpFrame(streamId, FrameType::Reset);
            }
            return;
        }

        if (it == mStreams.end())
            return;

        Stream &stream = it->second;
        stream.LastActivity = Clock::now();

        if (type == FrameType::Reset) {
            mStreams.erase(it);
            return;
        }
        if (type == FrameType::Close) {
            stream.RemoteClosed = true;
            CheckStreamDrainComplete(streamId);
            return;
        }
        if (type != FrameType::Data || stream.RemoteClosed) {
            stream.Error = true;
            FlushStreamToChannel(streamId);
            return;
        }

        const size_t payloadBytes = packet.size() - 5;
        evbuffer *output = bufferevent_get_output(stream.Buffer);
        if (evbuffer_get_length(output) + payloadBytes > kBufferLimit ||
            bufferevent_write(stream.Buffer, packet.data() + 5, payloadBytes) != 0) {
            stream.Error = true;
            FlushStreamToChannel(streamId);
        }
    }

    void FlushStreamToChannel(uint32_t streamId) {
        auto it = mStreams.find(streamId);
        if (it == mStreams.end() || !IsTransportOpen())
            return;

        Stream &stream = it->second;
        evbuffer *input = bufferevent_get_input(stream.Buffer);
        while (!stream.Error && !stream.SentClose && evbuffer_get_length(input) > 0 &&
               HttpBufferedAmount() < kBufferLimit) {
            SendHttpFrame(streamId, FrameType::Data, input);
            stream.LastActivity = Clock::now();
        }

        if (stream.Error) {
            SendHttpFrame(streamId, FrameType::Reset);
            mStreams.erase(it);
            return;
        }

        if (stream.LocalEof && !stream.SentClose && evbuffer_get_length(input) == 0) {
            SendHttpFrame(streamId, FrameType::Close);
            stream.SentClose = true;
            bufferevent_disable(stream.Buffer, EV_READ);
        }

        CheckStreamDrainComplete(streamId);
    }

    void CheckStreamDrainComplete(uint32_t streamId) {
        auto it = mStreams.find(streamId);
        if (it == mStreams.end())
            return;

        Stream &stream = it->second;
        if (!stream.RemoteClosed)
            return;

        evbuffer *output = bufferevent_get_output(stream.Buffer);
        if (evbuffer_get_length(output) > 0)
            return;

        if (!stream.ShutdownWriteDone) {
            ShutdownSocketWrite(bufferevent_getfd(stream.Buffer));
            stream.ShutdownWriteDone = true;
        }

        // Only tear down the stream once both directions have cleanly reached EOF.
        if (stream.SentClose)
            mStreams.erase(it);
    }

    void FlushAllStreamsToChannel() {
        std::vector<uint32_t> ids;
        ids.reserve(mStreams.size());
        for (const auto &[id, stream] : mStreams)
            ids.push_back(id);
        for (uint32_t id : ids)
            FlushStreamToChannel(id);
    }

    void SweepIdleStreams() {
        if (mShutdown || mFailed)
            return;
        const auto now = Clock::now();
        for (auto it = mStreams.begin(); it != mStreams.end();) {
            if (now - it->second.LastActivity > kStreamIdleTimeout) {
                SendHttpFrame(it->first, FrameType::Reset);
                it = mStreams.erase(it);
            } else {
                ++it;
            }
        }
    }

    void OnWakeup() {
        if (mShutdown || mFailed)
            return;

        std::deque<rtc::binary> incomingHttp;
        std::deque<rtc::binary> incomingGame;
        bool protocolError = false;
        std::string failure;
        {
            std::lock_guard lock(mCallbackMutex);
            if (!mWsMode && mTargetHttpsPort != 0) {
                if (!mHttpChannel && mPendingHttpChannel)
                    mHttpChannel = mPendingHttpChannel;
                if (!mGameChannel && mPendingGameChannel)
                    mGameChannel = mPendingGameChannel;
            }
            if (mPendingWsPaired)
                mWsPaired = true;
            if (mPendingWsClosed)
                mWsClosed = true;
            incomingHttp.swap(mIncomingHttp);
            incomingGame.swap(mIncomingGame);
            protocolError = mProtocolError;
            failure = mCallbackFailure;
        }

        if (protocolError) {
            MarkFailed(failure);
            return;
        }

        if (mWsMode) {
            if (mWsClosed || (mWebSocket && mWebSocket->isClosed())) {
                MarkFailed("WebSocket relay disconnected");
                return;
            }
        } else {
            const auto peerState = mPeer ? mPeer->state() : Connection::State::Closed;
            if (peerState == Connection::State::Failed || peerState == Connection::State::Closed) {
                MarkFailed("Peer disconnected");
                return;
            }
            if ((mHttpChannel && mHttpChannel->isClosed()) || (mGameChannel && mGameChannel->isClosed())) {
                MarkFailed("Tunnel channel closed");
                return;
            }
        }

        const bool wasBound = mBridgesBound;
        if (IsTransportOpen())
            BindLoopbackBridges();

        // Always drain incoming HTTP frames regardless of outbound buffer fullness (prevents deadlock).
        for (const auto &packet : incomingHttp) {
            HandleIncomingHttpFrame(packet);
            if (mFailed)
                return;
        }

        FlushAllStreamsToChannel();

        if (mBridgesBound && mGameAddress.sin_port != 0) {
            for (const auto &packet : incomingGame) {
                if (packet.size() < 2 || packet.size() > 65508 || packet[0] != std::byte {})
                    continue;
                sendto(mUdpSocket.Fd, reinterpret_cast<const char *>(packet.data() + 1),
                       static_cast<int>(packet.size() - 1), 0,
                       reinterpret_cast<sockaddr *>(&mGameAddress), sizeof(mGameAddress));
            }
        }

        if (!wasBound || !mBridgesBound)
            NotifyStateChanged();
    }
};

TunnelBridge::TunnelBridge(ServerEmulator *emulator, const nlohmann::json &iceServers,
                           uint16_t targetHttpsPort, uint16_t gamePort,
                           bool relayOnly, std::function<void()> onStateChanged)
    : mImpl(std::make_shared<Impl>(emulator, targetHttpsPort, gamePort, std::move(onStateChanged), false)) {
    rtc::Configuration config;
    config.disableAutoNegotiation = true;
    config.maxMessageSize = 65536;
    if (relayOnly)
        config.iceTransportPolicy = rtc::TransportPolicy::Relay;

    auto addIceUrl = [&](const std::string &url, const nlohmann::json &item) {
        if (!url.starts_with("turn:") && !url.starts_with("turns:") && !url.starts_with("stun:"))
            return;
        rtc::IceServer server(url);
        server.username = item.value("username", std::string {});
        server.password = item.value("credential", std::string {});
        config.iceServers.push_back(std::move(server));
    };

    for (const auto &item : iceServers) {
        if (!item.is_object() || !item.contains("urls"))
            continue;
        if (item["urls"].is_string()) {
            addIceUrl(item["urls"].get<std::string>(), item);
        } else if (item["urls"].is_array()) {
            for (const auto &entry : item["urls"]) {
                if (entry.is_string())
                    addIceUrl(entry.get<std::string>(), item);
            }
        }
    }

    auto &impl = *mImpl;
    impl.mPeer = std::make_shared<Connection>(config);

    impl.mPeer->onStateChange([weak = std::weak_ptr<Impl>(mImpl)](Connection::State) {
        if (auto self = weak.lock())
            self->ScheduleWakeup();
    });
    impl.mPeer->onGatheringStateChange([weak = std::weak_ptr<Impl>(mImpl)](Connection::GatheringState) {
        if (auto self = weak.lock())
            self->ScheduleWakeup();
    });

    if (targetHttpsPort != 0) {
        impl.mPeer->onDataChannel([weak = std::weak_ptr<Impl>(mImpl)](Channel channel) {
            auto self = weak.lock();
            if (!self) {
                channel->close();
                return;
            }
            const std::string label = channel->label();
            bool accepted = false;
            bool isHttp = false;
            {
                std::lock_guard lock(self->mCallbackMutex);
                if (label == "emu-http" && !self->mPendingHttpChannel) {
                    self->mPendingHttpChannel = channel;
                    accepted = true;
                    isHttp = true;
                } else if (label == "game-udp" && !self->mPendingGameChannel) {
                    self->mPendingGameChannel = channel;
                    accepted = true;
                }
            }
            if (!accepted) {
                channel->close();
                return;
            }
            self->AttachDataChannelCallbacks(channel, isHttp);
            self->ScheduleWakeup();
        });
    } else {
        impl.mHttpChannel = impl.mPeer->createDataChannel("emu-http");
        impl.AttachDataChannelCallbacks(impl.mHttpChannel, true);

        rtc::DataChannelInit udpInit;
        udpInit.reliability.unordered = true;
        udpInit.reliability.maxRetransmits = 0;
        impl.mGameChannel = impl.mPeer->createDataChannel("game-udp", udpInit);
        impl.AttachDataChannelCallbacks(impl.mGameChannel, false);

        rtc::LocalDescriptionInit description;
        if (relayOnly) {
            const std::string fragment = AuthUtil::RandomHex(12);
            const std::string password = AuthUtil::RandomHex(24);
            if (fragment.empty() || password.empty())
                throw std::runtime_error("Could not generate ICE credentials");
            description.iceUfrag = "nwRelayOnly" + fragment;
            description.icePwd = password;
        }
        impl.mPeer->setLocalDescription(rtc::Description::Type::Offer, description);
    }
}

TunnelBridge::TunnelBridge(ServerEmulator *emulator, const std::string &wsRelayUrl,
                           uint16_t targetHttpsPort, uint16_t gamePort,
                           std::function<void()> onStateChanged)
    : mImpl(std::make_shared<Impl>(emulator, targetHttpsPort, gamePort, std::move(onStateChanged), true)) {
    rtc::WebSocket::Configuration wsConfig;
    wsConfig.disableTlsVerification = true;
    wsConfig.connectionTimeout = 10s;
    // Keep WebSockets alive through Cloudflare Tunnel (~100s idle timeout) and reverse proxies.
    wsConfig.pingInterval = 25s;
    wsConfig.maxOutstandingPings = 3;
    wsConfig.maxMessageSize = 65536 + 16;

    auto &impl = *mImpl;
    impl.mWebSocket = std::make_shared<rtc::WebSocket>(wsConfig);
    impl.AttachWebSocketCallbacks(impl.mWebSocket);
    impl.mWebSocket->open(wsRelayUrl);
}

TunnelBridge::~TunnelBridge() {
    if (mImpl)
        mImpl->Shutdown();
}

void TunnelBridge::SetRemoteDescription(const std::string &sdp) {
    auto &impl = *mImpl;
    if (impl.mWsMode || !impl.mPeer)
        return;
    impl.mPeer->setRemoteDescription(rtc::Description(sdp, impl.mTargetHttpsPort != 0 ? "offer" : "answer"));
    if (impl.mTargetHttpsPort != 0)
        impl.mPeer->setLocalDescription(rtc::Description::Type::Answer);
}

std::string TunnelBridge::LocalDescriptionIfReady() const {
    if (mImpl->mWsMode || !mImpl->mPeer ||
        mImpl->mPeer->gatheringState() != Connection::GatheringState::Complete) {
        return {};
    }
    auto desc = mImpl->mPeer->localDescription();
    return desc.has_value() ? std::string(*desc) : std::string {};
}

bool TunnelBridge::IsOpen() const {
    return mImpl->mBridgesBound && !mImpl->mFailed;
}

bool TunnelBridge::IsFailed() const {
    return mImpl->mFailed;
}

std::string TunnelBridge::FailureReason() const {
    return mImpl->mFailureReason;
}

uint16_t TunnelBridge::LocalTcpPort() const {
    return mImpl->mLocalTcpPort;
}

uint16_t TunnelBridge::LocalUdpPort() const {
    return mImpl->mLocalUdpPort;
}

void TunnelBridge::SweepIdleStreams() {
    mImpl->SweepIdleStreams();
}

TunnelPeerInfo TunnelBridge::GetInfo() const {
    if (mImpl->mWsMode) {
        return TunnelPeerInfo {
            .JoinerIdentity = mImpl->mIdentity,
            .Transport = TunnelTransport::WebSocket,
            .Relayed = true,
            .RttMs = 0,
            .BytesIn = mImpl->mWsBytesIn.load(std::memory_order_relaxed),
            .BytesOut = mImpl->mWsBytesOut.load(std::memory_order_relaxed),
        };
    }

    auto &pc = *mImpl->mPeer;
    rtc::Candidate localCand;
    rtc::Candidate remoteCand;
    const bool relayed = pc.getSelectedCandidatePair(&localCand, &remoteCand) &&
                         (localCand.type() == rtc::Candidate::Type::Relayed ||
                          remoteCand.type() == rtc::Candidate::Type::Relayed);
    return TunnelPeerInfo {
        .JoinerIdentity = mImpl->mIdentity,
        .Transport = relayed ? TunnelTransport::Turn : TunnelTransport::P2P,
        .Relayed = relayed,
        .RttMs = static_cast<int>(pc.rtt().value_or(0ms).count()),
        .BytesIn = pc.bytesReceived(),
        .BytesOut = pc.bytesSent(),
    };
}

void TunnelBridge::SetIdentity(std::string identity) {
    mImpl->mIdentity = std::move(identity);
}

const std::string &TunnelBridge::GetIdentity() const {
    return mImpl->mIdentity;
}
