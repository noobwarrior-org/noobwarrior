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
// File: AssetHandler.h
// Started by: Hattozo
// Started on: 6/19/2025
// Description:
#pragma once
#include <NoobWarrior/HttpServer/Base/Handler.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <chrono>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace NoobWarrior {
class ServerEmulator;
class TrafficRecorder;

// AssetHandler serves asset requests. If an asset isn't in the local database, it's fetched from
// Roblox. That fetch is slow, so instead of blocking the single HTTP thread it's handed to a pool
// of worker threads; the reply is sent once the fetch finishes.
//
// Threading rule of thumb: the worker threads ONLY do the network fetch. Everything that touches
// the HTTP request, the connection, or the database happens on the event-loop thread.
class AssetHandler : public Handler {
public:
    AssetHandler(ServerEmulator *srv, EmuDbManager *dbm);
    ~AssetHandler() override;
    void OnRequest(evhttp_request *req, void *userdata) override;

    // ServerEmulator calls these (on the event-loop thread) when the HTTP server stops/starts.
    // PauseProxy MUST run before the server's evhttp is freed: it makes any in-flight fetch give up
    // quietly instead of replying to a connection that's about to be destroyed. The worker threads
    // themselves keep running across restarts; they're only stopped when the handler is destroyed.
    void PauseProxy();
    void ResumeProxy();
private:
    // One asset being fetched from Roblox. The client's request stays open until the fetch finishes
    // and OnFetchComplete replies. Shared between the event-loop thread and one worker thread.
    struct ProxyFetch {
        evhttp_request*    Request    {nullptr};
        evhttp_connection* Connection {nullptr};
        TrafficRecorder*   Recorder   {nullptr};
        std::atomic<bool>  ClientConnected {true}; // set false if the client hangs up mid-fetch

        int64_t         Id      {0};
        int             Version {0};
        std::string     Url;
        std::string     Cookie;
        std::string     Accept;               // engine's Accept header, forwarded for content negotiation
        SqlDb::Response MissResult {};        // reply code to use if the fetch fails
        bool            SaveToGrabDb {false};
        std::string     GrabDbPath;
        // A joined federated player's worn items live on their home master, so that is tried first.
        // It runs on the worker rather than in OnRequest because it is an HTTP call, and every
        // server in this process shares one event loop: blocking it deadlocks against a master
        // hosted in the same program.
        bool            TryFederated {false};
        bool            TryRoblox    {true};
        // Where the body actually came from. A federated body lives in a foreign master's id
        // space: saving it into the grab db (or logging it as "from Roblox") would attach the
        // wrong identity to it. Written by the worker before the completion hop; the event-loop
        // hand-off orders the read.
        bool            FromFederated {false};
        // Requests for the same thing that arrived while this one was in flight. They get its result
        // instead of a fetch of their own. Event-loop thread only.
        std::string     Key;
        std::vector<std::shared_ptr<ProxyFetch>> Followers;
    };

    void StartProxyPool();
    void StopProxyPool();
    void RunProxyWorker();                                       // worker threads

    // A modern engine resolves an asset URL to a location before downloading it, so the first hit on a
    // character/asset-delivery URL is answered with a redirect back here and the bytes are served on
    // the second. Returns true when it replied and OnRequest is done.
    bool RedirectToSelfForResolution(evhttp_request *req, const char *uri, evkeyvalq *query);

    // Everything below runs on the event-loop thread.
    // upstreamQuery carries the engine's content-representation parameters through to assetdelivery;
    // without them it answers with a texture pack descriptor instead of the requested texture.
    void BeginProxyFetch(evhttp_request *req, int64_t id, int version, SqlDb::Response missResult,
                         const std::string &upstreamQuery, bool tryFederated,
                         bool tryRoblox, const std::string &accept);
    // Called on the event loop once a worker's network fetch finishes. The cpr result is decoded
    // into plain fields by the worker so this header doesn't depend on the HTTP client.
    void OnFetchComplete(std::shared_ptr<ProxyFetch> fetch, bool ok, long httpStatus, std::vector<unsigned char> data);
    void ReplyWithAsset(evhttp_request *req, SqlDb::Response res,
                        const std::vector<unsigned char> &data, const std::string &hash);
    // Stamps "Roblox-Place-Id: <id>" onto a successful reply so the receiver can tell which game the
    // asset was served for. No-op when nothing is loaded, and only useful on 2xx replies:
    // evhttp_send_error wipes the output headers before it sends its own page.
    void AddPlaceIdHeader(evhttp_request *req);
    void SaveGrabbedAsset(const std::string &dbFilePath, int64_t id, int version,
                          const std::vector<unsigned char> &data, evhttp_request *req = nullptr);
    static void OnClientDisconnect(evhttp_connection *conn, void *arg);

    ServerEmulator *mServerEmulator;
    EmuDbManager *mEmuDbManager;

    //////////////// Proxy thread pool ////////////////
    std::vector<std::thread>                mProxyThreads;
    std::mutex                              mProxyMutex;   // guards mProxyQueue
    std::condition_variable                 mProxyCv;
    std::deque<std::shared_ptr<ProxyFetch>> mProxyQueue;
    std::atomic<bool>                       mPoolRunning {false}; // worker threads alive?
    std::atomic<bool>                       mProxyActive {true};  // false while the server is stopped

    // Fetches currently in flight. Kept so PauseProxy can reach them before the server shuts down.
    // Only ever touched on the event-loop thread.
    std::unordered_set<std::shared_ptr<ProxyFetch>> mActiveFetches;

    // An engine that waits too long asks again, and every retry used to queue another fetch of the same
    // asset, which made the wait longer still. A request now joins a fetch already in flight, and a
    // finished one is kept a few minutes for the retries that follow. Event-loop thread only.
    struct RecentBody {
        std::vector<unsigned char> Data;
        std::chrono::steady_clock::time_point Expires;
    };
    std::unordered_map<std::string, std::shared_ptr<ProxyFetch>> mFetchesByKey;
    std::unordered_map<std::string, RecentBody> mRecentBodies;
    std::deque<std::string> mRecentOrder;
    size_t mRecentBytes {0};
    void RememberBody(const std::string &key, const std::vector<unsigned char> &data);

    static constexpr auto   kRecentBodyLifetime = std::chrono::minutes(10);
    static constexpr size_t kRecentBodiesMaxBytes = 128 * 1024 * 1024;

    static constexpr size_t kProxyThreadCount = 8;
    static constexpr int    kProxyMaxAttempts = 3; // 1 try + 2 retries on transient failures
};
}
