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
// Description: Event-driven multiplexed TLS streams and per-peer UDP forwarding over WebRTC DataChannels.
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

    std::shared_ptr<Connection> mPeer;
    Channel mHttpChannel;
    Channel mGameChannel;

    // Cross-thread staging filled by libdatachannel callbacks and drained on the Core event loop.
    std::mutex mCallbackMutex;
    Channel mPendingHttpChannel;
    Channel mPendingGameChannel;
    std::deque<rtc::binary> mIncomingHttp;
    std::deque<rtc::binary> mIncomingGame;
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
         std::function<void()> onStateChanged)
        : mEmulator(emu),
          mCore(emu->GetCore()),
          mTargetHttpsPort(targetHttpsPort),
          mGameAddress(MakeLoopbackAddr(gamePort)),
          mOnStateChanged(std::move(onStateChanged)) {}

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

    void AttachChannelCallbacks(const Channel &channel, bool isHttp) {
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
        if (!mHttpChannel || !mHttpChannel->isOpen())
            return;
        const size_t payloadSize = input != nullptr ? std::min(kMaxFramePayload, evbuffer_get_length(input)) : 0;
        rtc::binary packet(5 + payloadSize);
        const uint32_t networkId = htonl(streamId);
        std::memcpy(packet.data(), &networkId, 4);
        packet[4] = static_cast<std::byte>(type);
        if (payloadSize > 0)
            evbuffer_remove(input, packet.data() + 5, payloadSize);
        try {
            mHttpChannel->send(std::move(packet));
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
        if (self.mShutdown || self.mFailed || !self.mHttpChannel || !self.mHttpChannel->isOpen())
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
        if (mShutdown || mFailed || !mGameChannel || !mGameChannel->isOpen())
            return;

        std::array<char, 65536> buffer;
        buffer[0] = 0; // PortIndex = 0 (active game server RakNet UDP port).
        for (int i = 0; i < 64; ++i) {
            sockaddr_in from {};
            ev_socklen_t fromLen = sizeof(from);
            const int bytesRead = recvfrom(mUdpSocket.Fd, buffer.data() + 1,
                                           static_cast<int>(buffer.size() - 1), 0,
                                           reinterpret_cast<sockaddr *>(&from), &fromLen);
            if (bytesRead <= 0)
                break;
            if (from.sin_addr.s_addr != htonl(INADDR_LOOPBACK))
                continue;
            if (mTargetHttpsPort == 0 && mGameAddress.sin_port == 0)
                mGameAddress = from;
            if (from.sin_port != mGameAddress.sin_port)
                continue;
            const size_t frameSize = static_cast<size_t>(bytesRead) + 1;
            if (mGameChannel->bufferedAmount() < kBufferLimit && frameSize <= mGameChannel->maxMessageSize()) {
                try {
                    mGameChannel->send(reinterpret_cast<const std::byte *>(buffer.data()), frameSize);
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
        if (it == mStreams.end() || !mHttpChannel || !mHttpChannel->isOpen())
            return;

        Stream &stream = it->second;
        evbuffer *input = bufferevent_get_input(stream.Buffer);
        while (!stream.Error && !stream.SentClose && evbuffer_get_length(input) > 0 &&
               mHttpChannel->bufferedAmount() < kBufferLimit) {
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

        // 1. Adopt incoming channels and drain cross-thread queues.
        std::deque<rtc::binary> incomingHttp;
        std::deque<rtc::binary> incomingGame;
        bool protocolError = false;
        std::string failure;
        {
            std::lock_guard lock(mCallbackMutex);
            if (mTargetHttpsPort != 0) {
                if (!mHttpChannel && mPendingHttpChannel)
                    mHttpChannel = mPendingHttpChannel;
                if (!mGameChannel && mPendingGameChannel)
                    mGameChannel = mPendingGameChannel;
            }
            incomingHttp.swap(mIncomingHttp);
            incomingGame.swap(mIncomingGame);
            protocolError = mProtocolError;
            failure = mCallbackFailure;
        }

        if (protocolError) {
            MarkFailed(failure);
            return;
        }

        const auto peerState = mPeer ? mPeer->state() : Connection::State::Closed;
        if (peerState == Connection::State::Failed || peerState == Connection::State::Closed) {
            MarkFailed("Peer disconnected");
            return;
        }

        if ((mHttpChannel && mHttpChannel->isClosed()) || (mGameChannel && mGameChannel->isClosed())) {
            MarkFailed("Tunnel channel closed");
            return;
        }

        const bool wasBound = mBridgesBound;
        if (mHttpChannel && mGameChannel && mHttpChannel->isOpen() && mGameChannel->isOpen())
            BindLoopbackBridges();

        // 2. Always drain incoming HTTP frames regardless of outbound buffer fullness (prevents deadlock).
        for (const auto &packet : incomingHttp) {
            HandleIncomingHttpFrame(packet);
            if (mFailed)
                return;
        }

        // 3. Flush any local TCP streams waiting for SCTP send buffer headroom.
        FlushAllStreamsToChannel();

        // 4. Forward incoming UDP datagrams to the local game server / Roblox client.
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
    : mImpl(std::make_shared<Impl>(emulator, targetHttpsPort, gamePort, std::move(onStateChanged))) {
    rtc::Configuration config;
    config.disableAutoNegotiation = true;
    config.maxMessageSize = 65536;
    if (relayOnly)
        config.iceTransportPolicy = rtc::TransportPolicy::Relay;

    for (const auto &item : iceServers) {
        if (!item.is_object() || !item.contains("urls") || !item["urls"].is_string())
            continue;
        const std::string url = item["urls"].get<std::string>();
        if (!url.starts_with("turn:") && !url.starts_with("stun:"))
            continue;
        rtc::IceServer server(url);
        server.username = item.value("username", std::string {});
        server.password = item.value("credential", std::string {});
        config.iceServers.push_back(std::move(server));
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
            self->AttachChannelCallbacks(channel, isHttp);
            self->ScheduleWakeup();
        });
    } else {
        impl.mHttpChannel = impl.mPeer->createDataChannel("emu-http");
        impl.AttachChannelCallbacks(impl.mHttpChannel, true);

        rtc::DataChannelInit udpInit;
        udpInit.reliability.unordered = true;
        udpInit.reliability.maxRetransmits = 0;
        impl.mGameChannel = impl.mPeer->createDataChannel("game-udp", udpInit);
        impl.AttachChannelCallbacks(impl.mGameChannel, false);

        rtc::LocalDescriptionInit description;
        if (relayOnly) {
            // Core's libjuice build recognizes this local prefix to force relay pairs on loopback tests.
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

TunnelBridge::~TunnelBridge() {
    if (mImpl)
        mImpl->Shutdown();
}

void TunnelBridge::SetRemoteDescription(const std::string &sdp) {
    auto &impl = *mImpl;
    impl.mPeer->setRemoteDescription(rtc::Description(sdp, impl.mTargetHttpsPort != 0 ? "offer" : "answer"));
    if (impl.mTargetHttpsPort != 0)
        impl.mPeer->setLocalDescription(rtc::Description::Type::Answer);
}

std::string TunnelBridge::LocalDescriptionIfReady() const {
    if (!mImpl->mPeer || mImpl->mPeer->gatheringState() != Connection::GatheringState::Complete)
        return {};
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
    auto &pc = *mImpl->mPeer;
    rtc::Candidate localCand;
    rtc::Candidate remoteCand;
    const bool relayed = pc.getSelectedCandidatePair(&localCand, &remoteCand) &&
                         (localCand.type() == rtc::Candidate::Type::Relayed ||
                          remoteCand.type() == rtc::Candidate::Type::Relayed);
    return TunnelPeerInfo {
        .JoinerIdentity = mImpl->mIdentity,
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
