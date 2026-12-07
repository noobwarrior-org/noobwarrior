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
// File: RenderService.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: The renderer as a Core service. Renders run on one worker thread that owns the
//              backend (and so the GL context). Asset bytes come from the databases, which belong
//              to the event loop, so every fetch the worker makes is handed to whichever thread is
//              servicing that job: the event loop for async jobs, or the caller for blocking ones
//              (which keeps answering fetches while it waits, so it never deadlocks itself).
#pragma once
#include <NoobWarrior/Render/Renderer.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace NoobWarrior {
class Core;
class EmuDb;

namespace Render {
// Answers asset lookups on the thread servicing a job.
using AssetLookup = std::function<std::optional<Bytes>(int64_t id)>;
// A render job: runs on the worker with the worker's backend and an asset source.
using RenderJob = std::function<RenderResult(Backend &, AssetSource &)>;

class RenderService {
public:
    explicit RenderService(Core *core);
    ~RenderService();

    // Blocking: runs the job on the worker and services its asset fetches on this thread.
    RenderResult Run(const RenderJob &job, AssetLookup lookup = {});
    // Async: fetches are serviced on the event loop and done() is called there.
    void RunAsync(RenderJob job, std::function<void(RenderResult)> done, AssetLookup lookup = {});

    // Mounted databases, first match wins. Must be called on the event loop.
    AssetLookup MountedLookup();
    // One database first, then the mounted ones.
    AssetLookup LookupPreferring(EmuDb *db);

    // Cached by appearance, view and size, so repeat thumbnail requests cost nothing.
    void RenderAvatarAsync(const AvatarDescription &avatar, AvatarView view, int size,
                           std::function<void(RenderResult)> done);
    void RenderAvatarSceneAsync(const AvatarDescription &avatar, std::function<void(std::string)> done);
    std::string RenderAvatarSceneNow(const AvatarDescription &avatar);
    void RenderAssetAsync(int64_t id, int width, int height, std::function<void(RenderResult)> done,
                          AssetLookup lookup = {});
    // Blocking, sharing RenderAvatarAsync's cache.
    RenderResult RenderAvatarNow(const AvatarDescription &avatar, AvatarView view, const RenderOptions &options);

    // Renders a thumbnail for an asset in db and stores it (and a wide one for a place) when the
    // asset is a kind that has a 3D look. Async; the database is re-checked before writing.
    void QueueAutoThumbnail(EmuDb *db, int64_t assetId, bool force = false);

    RenderOptions DefaultOptions(int width, int height) const;
    std::string BackendDescription();
    std::filesystem::path GetContentDir() const { return mContentDir; }
    // Drops cached renders, e.g. after a user saves their avatar.
    void ClearCache();

private:
    struct Channel;
    class ChannelSource;
    struct WorkerResources;
    struct ProxyConfig {
        bool Enabled {false};
        std::string Cookie;
    };

    Core *mCore;
    std::thread::id mLoopThread;
    std::filesystem::path mContentDir;
    BackendType mPreferredBackend {BackendType::Auto};
    std::shared_ptr<bool> mAlive;

    std::mutex mMutex;
    std::condition_variable mCv;
    std::deque<std::function<void()>> mJobs;
    bool mStopping {false};
    std::thread mWorker;
    std::unique_ptr<Backend> mBackend; // worker-thread only
    std::unique_ptr<WorkerResources> mWorkerResources; // worker-thread only
    std::string mBackendDescription;

    std::mutex mAsyncMutex;
    std::vector<std::weak_ptr<Channel>> mAsyncChannels;

    std::mutex mCacheMutex;
    std::list<std::pair<std::string, Image>> mCache;
    std::unordered_map<std::string, std::list<std::pair<std::string, Image>>::iterator> mCacheIndex;
    std::list<std::pair<std::string, std::string>> mSceneCache;
    std::unordered_map<std::string, std::list<std::pair<std::string, std::string>>::iterator> mSceneCacheIndex;
    std::atomic<uint64_t> mResourceGen {0};
    std::mutex mInvalidatedMutex;
    std::vector<int64_t> mInvalidatedAssets;

    void WorkerMain();
    void Enqueue(std::function<void()> fn);
    Backend &WorkerBackend();
    WorkerResources &GetWorkerResources();
    void SyncWorkerCache();
    void InvalidateAsset(int64_t id);
    std::optional<Image> CacheGet(const std::string &key);
    void CachePut(const std::string &key, const Image &image);
    std::optional<std::string> SceneCacheGet(const std::string &key);
    void SceneCachePut(const std::string &key, const std::string &json);
    std::filesystem::path FindContentDir() const;
};

// Whether assets of this type get a rendered thumbnail automatically (places, models, packages,
// meshes, accessories, gear, heads).
bool IsRenderableAssetType(int assetType);
}
}
