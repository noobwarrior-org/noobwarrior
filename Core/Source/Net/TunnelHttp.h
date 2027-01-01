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
// File: TunnelHttp.h
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Reusable non-blocking HTTP signaling queue for peer tunnel host and client.
#pragma once

#include <cpr/cpr.h>
#include <NoobWarrior/NoobWarrior.h>

#include <nlohmann/json.hpp>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace NoobWarrior {
// Runs master signaling HTTP requests on a single reusable background worker and marshals replies
// back onto the Core event-loop thread. Cancelling aborts in-flight cpr calls promptly so
// shutdown never hangs waiting for a timed-out HTTP request.
class TunnelHttpQueue {
public:
    using ReplyCallback = std::function<void(nlohmann::json)>;

    explicit TunnelHttpQueue(Core *core)
        : mCore(core),
          mWorker(&TunnelHttpQueue::Run, this) {}

    ~TunnelHttpQueue() {
        Shutdown();
    }

    void CancelInFlight() {
        {
            std::lock_guard lock(mMutex);
            mQueue.clear();
            ++mGeneration;
        }
        mCancelActive.store(true, std::memory_order_relaxed);
    }

    void Enqueue(std::string url, std::string sessionToken, nlohmann::json body, ReplyCallback callback) {
        {
            std::lock_guard lock(mMutex);
            if (mStopping)
                return;
            mCancelActive.store(false, std::memory_order_relaxed);
            mQueue.push_back(Job {
                .Url = std::move(url),
                .Token = std::move(sessionToken),
                .Body = std::move(body),
                .Callback = std::move(callback),
                .Generation = mGeneration,
            });
        }
        mCv.notify_one();
    }

    // Best-effort fire-and-forget POST (used for rooms/close during StopRoom so shutdown never blocks).
    static void PostDetached(std::string url, std::string sessionToken, nlohmann::json body) {
        std::thread([url = std::move(url), token = std::move(sessionToken), body = std::move(body)]() {
            cpr::Header headers {{"Content-Type", "application/json"}};
            if (!token.empty())
                headers["Cookie"] = ".ROBLOSECURITY=" + token;

            cpr::Session session;
            session.SetUrl(cpr::Url {url});
            session.SetHeader(headers);
            session.SetTimeout(cpr::Timeout {1500});
            session.SetConnectTimeout(cpr::ConnectTimeout {1000});
            session.SetRedirect(cpr::Redirect {false});
            session.SetVerifySsl(cpr::VerifySsl {false});
            session.SetBody(cpr::Body {body.dump()});
            session.Post();
        }).detach();
    }

    static std::string FormatHttpError(int statusCode) {
        switch (statusCode) {
        case 401:
            return "Sign in to this master server first.";
        case 403:
            return "Access denied. Check the invite code or friendship.";
        case 404:
            return "This room has closed or the invite is invalid.";
        case 429:
            return "Too many room requests. Please wait a moment and try again.";
        default:
            return std::format("Room request failed (HTTP {}).", statusCode);
        }
    }

    static std::string StripTrailingSlashes(std::string url) {
        while (!url.empty() && url.back() == '/')
            url.pop_back();
        return url;
    }

private:
    struct Job {
        std::string Url;
        std::string Token;
        nlohmann::json Body;
        ReplyCallback Callback;
        uint64_t Generation { 0 };
    };

    void Shutdown() {
        {
            std::lock_guard lock(mMutex);
            if (mStopping)
                return;
            mStopping = true;
            mQueue.clear();
            ++mGeneration;
        }
        mCancelActive.store(true, std::memory_order_relaxed);
        mCv.notify_all();
        if (mWorker.joinable())
            mWorker.join();
    }

    void Run() {
        while (true) {
            Job job;
            {
                std::unique_lock lock(mMutex);
                mCv.wait(lock, [this]() { return mStopping || !mQueue.empty(); });
                if (mStopping)
                    return;
                job = std::move(mQueue.front());
                mQueue.pop_front();
                mCancelActive.store(false, std::memory_order_relaxed);
            }

            cpr::Header headers {{"Content-Type", "application/json"}};
            if (!job.Token.empty())
                headers["Cookie"] = ".ROBLOSECURITY=" + job.Token;

            cpr::Session session;
            session.SetUrl(cpr::Url {job.Url});
            session.SetHeader(headers);
            session.SetTimeout(cpr::Timeout {5000});
            session.SetConnectTimeout(cpr::ConnectTimeout {3000});
            session.SetRedirect(cpr::Redirect {false});
            // Match MasterHttp/EmulatorProxy so self-hosted masters using the default cert work.
            session.SetVerifySsl(cpr::VerifySsl {false});
            session.SetProgressCallback(cpr::ProgressCallback(
                [this](cpr::cpr_off_t, cpr::cpr_off_t, cpr::cpr_off_t, cpr::cpr_off_t, intptr_t) {
                    return !mCancelActive.load(std::memory_order_relaxed);
                }));

            cpr::Response response;
            if (job.Body.is_null()) {
                response = session.Get();
            } else {
                session.SetBody(cpr::Body {job.Body.dump()});
                response = session.Post();
            }

            bool cancelled = false;
            {
                std::lock_guard lock(mMutex);
                cancelled = mStopping || job.Generation != mGeneration;
            }
            if (cancelled || !job.Callback)
                continue;

            nlohmann::json payload;
            if (response.status_code != 200) {
                payload = nlohmann::json {{"Failure", response.status_code}};
            } else {
                payload = nlohmann::json::parse(response.text, nullptr, false);
                if (!payload.is_object())
                    payload = nlohmann::json {{"Failure", 502}};
            }

            mCore->RunOnEventLoop([cb = std::move(job.Callback), payload = std::move(payload)]() mutable {
                cb(std::move(payload));
            });
        }
    }

    Core *mCore { nullptr };
    std::mutex mMutex;
    std::condition_variable mCv;
    std::deque<Job> mQueue;
    uint64_t mGeneration { 0 };
    bool mStopping { false };
    std::atomic<bool> mCancelActive { false };
    std::thread mWorker;
};
} // namespace NoobWarrior
