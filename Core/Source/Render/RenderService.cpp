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
// File: RenderService.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Worker thread, fetch channels, the render cache and automatic thumbnails.
#include <cpr/cpr.h>
#include <curl/curl.h>

#include <NoobWarrior/Render/RenderService.h>

#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/Keychain/RbxKeychain.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Paths.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/Roblox/FileFormat/RobloxFile.h>

#include "../algorithm/gzip.h"

#include <chrono>
#include <format>
#include <fstream>
#include <future>
#include <iterator>

using namespace NoobWarrior;
using namespace NoobWarrior::Render;

namespace {
constexpr size_t kCacheEntries = 96;
constexpr size_t kWorkerMeshCacheEntries = 256;
constexpr size_t kWorkerImageCacheEntries = 256;
constexpr size_t kWorkerModelCacheEntries = 128;
constexpr auto kFetchTimeout = std::chrono::seconds(20);

template <typename K, typename V>
struct LruCache {
    size_t Limit;
    std::list<std::pair<K, V>> Items;
    std::unordered_map<K, typename std::list<std::pair<K, V>>::iterator> Index;

    explicit LruCache(size_t limit) : Limit(limit) {}

    V Get(const K &key) {
        auto it = Index.find(key);
        if (it == Index.end())
            return {};
        Items.splice(Items.begin(), Items, it->second);
        return it->second->second;
    }

    void Put(const K &key, const V &value) {
        if (!value)
            return;
        if (auto it = Index.find(key); it != Index.end()) {
            it->second->second = value;
            Items.splice(Items.begin(), Items, it->second);
            return;
        }
        Items.emplace_front(key, value);
        Index[key] = Items.begin();
        while (Items.size() > Limit) {
            Index.erase(Items.back().first);
            Items.pop_back();
        }
    }

    void Erase(const K &key) {
        if (auto it = Index.find(key); it != Index.end()) {
            Items.erase(it->second);
            Index.erase(it);
        }
    }

    void Clear() {
        Items.clear();
        Index.clear();
    }
};

std::optional<Bytes> ReadWholeFile(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
        return std::nullopt;
    const auto sz = in.tellg();
    if (sz <= 0)
        return Bytes {};
    in.seekg(0, std::ios::beg);
    Bytes out(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char *>(out.data()), sz))
        return std::nullopt;
    return out;
}
}

struct RenderService::WorkerResources {
    uint64_t Generation {0};
    LruCache<std::string, MeshPtr> Meshes {kWorkerMeshCacheEntries};
    LruCache<std::string, ImagePtr> Images {kWorkerImageCacheEntries};
    LruCache<int64_t, std::shared_ptr<Roblox::RobloxFile>> Models {kWorkerModelCacheEntries};
    std::unordered_map<std::string, std::optional<Bytes>> EngineFiles;
    std::unordered_map<std::string, ImagePtr> EngineImages;
    std::unordered_map<int64_t, std::optional<Bytes>> ProxyAssets;
    std::string ProxyCookie;
    std::unique_ptr<cpr::Session> ProxySession;

    std::optional<Bytes> FetchFromRoblox(int64_t id, const std::string &cookie) {
        if (cookie != ProxyCookie) {
            ProxyAssets.clear();
            ProxyCookie = cookie;
        }
        if (auto it = ProxyAssets.find(id); it != ProxyAssets.end())
            return it->second;
        if (!ProxySession) {
            ProxySession = std::make_unique<cpr::Session>();
            ProxySession->SetUserAgent(cpr::UserAgent {"Roblox/WinINet"});
            ProxySession->SetTimeout(cpr::Timeout {10000});
            ProxySession->SetConnectTimeout(cpr::ConnectTimeout {6000});
            curl_easy_setopt(ProxySession->GetCurlHolder()->handle, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
        }
        ProxySession->SetUrl(cpr::Url {"https://assetdelivery.roblox.com/v1/asset/?id=" + std::to_string(id)});
        cpr::Header headers;
        if (!cookie.empty())
            headers["Cookie"] = cookie;
        ProxySession->SetHeader(headers);
        cpr::Response resp = ProxySession->Get();
        std::optional<Bytes> result;
        const bool ok = resp.error.code == cpr::ErrorCode::OK;
        if (ok && resp.status_code == 200 && !resp.text.empty()) {
            Bytes data(resp.text.begin(), resp.text.end());
            GunzipIfNeeded(data);
            result = std::move(data);
        }
        if (ok && (resp.status_code == 200 || (resp.status_code >= 400 && resp.status_code < 500 && resp.status_code != 429))) {
            if (ProxyAssets.size() >= 512)
                ProxyAssets.clear();
            ProxyAssets[id] = result;
        }
        return result;
    }

    void ClearAssets() {
        Meshes.Clear();
        Images.Clear();
        Models.Clear();
        ProxyAssets.clear();
    }

    void EraseAsset(int64_t id) {
        Models.Erase(id);
        ProxyAssets.erase(id);
        const std::string idStr = std::to_string(id);
        auto matchesId = [&](const std::string &url) {
            const ContentRef ref = ParseContentUrl(url);
            return ref.Type == ContentRef::Kind::Asset && ref.Id == id;
        };
        for (auto it = Meshes.Items.begin(); it != Meshes.Items.end();) {
            if (matchesId(it->first)) {
                Meshes.Index.erase(it->first);
                it = Meshes.Items.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = Images.Items.begin(); it != Images.Items.end();) {
            if (matchesId(it->first)) {
                Images.Index.erase(it->first);
                it = Images.Items.erase(it);
            } else {
                ++it;
            }
        }
    }
};

bool NoobWarrior::Render::IsRenderableAssetType(int t) {
    switch (t) {
    case 4:  // Mesh
    case 8:  // Hat
    case 9:  // Place
    case 10: // Model
    case 17: // Head
    case 19: // Gear
    case 32: // Package
    case 40: // MeshPart
        return true;
    default:
        // Hair through Waist accessories, eyebrows/eyelashes, and the layered clothing types.
        return (t >= 41 && t <= 47) || t == 57 || t == 58 || (t >= 64 && t <= 72) || t == 76 || t == 77;
    }
}

// Fetch requests from the worker, answered by whichever thread services the job.
struct RenderService::Channel {
    std::mutex Mutex;
    std::condition_variable Cv;
    std::deque<std::function<void()>> Requests;
    bool Done {false};
    AssetLookup Lookup;

    void Drain() {
        std::deque<std::function<void()>> pending;
        {
            std::lock_guard lock(Mutex);
            pending.swap(Requests);
        }
        for (auto &fn : pending)
            fn();
    }
};

class RenderService::ChannelSource : public AssetSource {
public:
    ChannelSource(RenderService *service, std::shared_ptr<Channel> channel, bool async, bool cacheAssets, ProxyConfig proxy)
        : mService(service), mChannel(std::move(channel)), mAsync(async), mCacheAssets(cacheAssets), mProxy(std::move(proxy)) {}

    void PrefetchAssets(const std::vector<int64_t> &ids) override {
        std::vector<int64_t> need;
        need.reserve(ids.size());
        WorkerResources &res = mService->GetWorkerResources();
        for (int64_t id : ids) {
            if (id <= 0 || mPrefetched.contains(id))
                continue;
            if (mCacheAssets && res.Models.Get(id))
                continue;
            need.push_back(id);
        }
        if (need.empty())
            return;

        using BatchResult = std::vector<std::pair<int64_t, std::optional<Bytes>>>;
        auto promise = std::make_shared<std::promise<BatchResult>>();
        std::future<BatchResult> future = promise->get_future();
        std::shared_ptr<Channel> channel = mChannel;
        {
            std::lock_guard lock(channel->Mutex);
            channel->Requests.push_back([promise, channel, need = std::move(need)] {
                BatchResult out;
                out.reserve(need.size());
                for (int64_t id : need)
                    out.emplace_back(id, channel->Lookup ? channel->Lookup(id) : std::nullopt);
                promise->set_value(std::move(out));
            });
        }
        channel->Cv.notify_all();
        if (mAsync) {
            {
                std::lock_guard lock(mService->mAsyncMutex);
                mService->mAsyncChannels.push_back(channel);
            }
            mService->mCore->RunOnEventLoop([channel] { channel->Drain(); });
        }
        if (future.wait_for(kFetchTimeout) != std::future_status::ready)
            return;
        for (auto &[id, bytes] : future.get())
            mPrefetched[id] = std::move(bytes);
    }

    std::optional<Bytes> FetchAsset(int64_t id) override {
        std::optional<Bytes> result;
        if (auto it = mPrefetched.find(id); it != mPrefetched.end()) {
            result = it->second;
        } else {
            auto promise = std::make_shared<std::promise<std::optional<Bytes>>>();
            std::future<std::optional<Bytes>> future = promise->get_future();
            std::shared_ptr<Channel> channel = mChannel;
            {
                std::lock_guard lock(channel->Mutex);
                channel->Requests.push_back([promise, channel, id] {
                    std::optional<Bytes> r;
                    if (channel->Lookup)
                        r = channel->Lookup(id);
                    promise->set_value(std::move(r));
                });
            }
            channel->Cv.notify_all();
            if (mAsync) {
                {
                    std::lock_guard lock(mService->mAsyncMutex);
                    mService->mAsyncChannels.push_back(channel);
                }
                mService->mCore->RunOnEventLoop([channel] { channel->Drain(); });
            }
            if (future.wait_for(kFetchTimeout) == std::future_status::ready)
                result = future.get();
        }
        if ((!result || result->empty()) && mProxy.Enabled && id > 0)
            result = mService->GetWorkerResources().FetchFromRoblox(id, mProxy.Cookie);
        return result;
    }

    std::optional<Bytes> FetchEngineContent(const std::string &path) override {
        const std::filesystem::path dir = mService->mContentDir;
        if (dir.empty() || path.find("..") != std::string::npos)
            return std::nullopt;
        WorkerResources &res = mService->GetWorkerResources();
        if (auto it = res.EngineFiles.find(path); it != res.EngineFiles.end())
            return it->second;
        std::optional<Bytes> bytes = path.starts_with("PlatformContent/")
                                         ? ReadWholeFile(dir.parent_path() / path)
                                         : ReadWholeFile(dir / path);
        return res.EngineFiles[path] = std::move(bytes);
    }

    MeshPtr GetCachedMesh(const std::string &url) override {
        if (!mCacheAssets)
            return nullptr;
        return mService->GetWorkerResources().Meshes.Get(url);
    }

    void PutCachedMesh(const std::string &url, const MeshPtr &mesh) override {
        if (mCacheAssets)
            mService->GetWorkerResources().Meshes.Put(url, mesh);
    }

    ImagePtr GetCachedImage(const std::string &url) override {
        WorkerResources &res = mService->GetWorkerResources();
        if (url.starts_with("rbxasset://")) {
            auto it = res.EngineImages.find(url);
            return it == res.EngineImages.end() ? nullptr : it->second;
        }
        if (!mCacheAssets)
            return nullptr;
        return res.Images.Get(url);
    }

    void PutCachedImage(const std::string &url, const ImagePtr &image) override {
        if (!image)
            return;
        WorkerResources &res = mService->GetWorkerResources();
        if (url.starts_with("rbxasset://")) {
            res.EngineImages[url] = image;
            return;
        }
        if (mCacheAssets)
            res.Images.Put(url, image);
    }

    std::shared_ptr<Roblox::RobloxFile> GetCachedModel(int64_t id) override {
        if (!mCacheAssets)
            return nullptr;
        return mService->GetWorkerResources().Models.Get(id);
    }

    void PutCachedModel(int64_t id, const std::shared_ptr<Roblox::RobloxFile> &model) override {
        if (mCacheAssets)
            mService->GetWorkerResources().Models.Put(id, model);
    }

private:
    RenderService *mService;
    std::shared_ptr<Channel> mChannel;
    bool mAsync;
    bool mCacheAssets;
    ProxyConfig mProxy;
    std::unordered_map<int64_t, std::optional<Bytes>> mPrefetched;
};

RenderService::RenderService(Core *core)
    : mCore(core), mLoopThread(std::this_thread::get_id()), mAlive(std::make_shared<bool>(true)) {
    if (Registry *reg = core->GetRegistry()) {
        if (auto dir = reg->GetKeyValue<std::string>("render.content_dir"); dir && !dir->empty())
            mContentDir = *dir;
        mPreferredBackend = ParseBackendType(reg->GetKeyValue<std::string>("render.backend").value_or("auto"));
    }
    if (mContentDir.empty())
        mContentDir = FindContentDir();
    if (!mContentDir.empty())
        Out("Render", "Using engine content from \"{}\"", mContentDir.string());

    mWorker = std::thread([this] { WorkerMain(); });

    std::weak_ptr<bool> alive = mAlive;
    EmuDb::SetAssetDataAttachedHook([this, alive](EmuDb *db, int64_t id) {
        if (alive.expired())
            return;
        InvalidateAsset(id);
        // Background writers (the asset enricher, backups) fetch Roblox's own thumbnails, and
        // their connections are not ours to use later.
        if (std::this_thread::get_id() != mLoopThread)
            return;
        Registry *reg = mCore->GetRegistry();
        if (reg && !reg->GetKeyValue<bool>("render.auto_thumbnails").value_or(true))
            return;
        QueueAutoThumbnail(db, id);
    });
    EmuDb::SetThumbnailRenderer([this, alive](EmuDb *db, int64_t id) -> SqlDb::Response {
        if (alive.expired())
            return SqlDb::Response::Failed;
        const RenderOptions opts = DefaultOptions(420, 420);
        RenderResult r = Run([id, opts](Backend &b, AssetSource &s) { return RenderAsset(b, id, s, opts); },
                             LookupPreferring(db));
        if (!r.Ok) {
            Out("Render", "Thumbnail for asset {} failed: {}", id, r.Error);
            return SqlDb::Response::Failed;
        }
        const SqlDb::Response res = db->AttachThumbnailDataToAsset(id, r.Picture.EncodePng());
        Statement stmt = db->PrepareStatement("SELECT Type FROM Asset WHERE Id = ?;");
        if (res != SqlDb::Response::Success || stmt.Fail())
            return res;
        stmt.Bind(1, id);
        if (stmt.Step() != SQLITE_ROW || stmt.GetIntFromColumnIndex(0) != 9)
            return res;
        RenderOptions wide = DefaultOptions(768, 432);
        wide.Camera = CameraMode::Saved;
        RenderResult w = Run([id, wide](Backend &b, AssetSource &s) -> RenderResult {
                                 ResourceCache resources(s);
                                 Scene scene;
                                 RenderResult out;
                                 auto bytes = resources.FetchAsset(id);
                                 if (!bytes || !BuildFileScene(*bytes, resources, scene, &out.Error))
                                     return out;
                                 return RenderScene(b, scene, wide);
                             },
                             LookupPreferring(db));
        if (w.Ok)
            db->AddPlaceholderThumbnailToPlace(id, w.Picture.EncodePng());
        else
            Out("Render", "Wide thumbnail for place {} failed: {}", id, w.Error);
        return res;
    });
}

RenderService::~RenderService() {
    EmuDb::SetAssetDataAttachedHook(nullptr);
    EmuDb::SetThumbnailRenderer(nullptr);
    mAlive.reset();
    {
        std::lock_guard lock(mMutex);
        mStopping = true;
    }
    mCv.notify_all();
    if (mWorker.joinable())
        mWorker.join();
}

std::filesystem::path RenderService::FindContentDir() const {
    // The newest installed engine with a content folder supplies rbxasset:// files (face.png) and
    // the surface atlas (PlatformContent/pc/textures/studs.dds).
    std::error_code ec;
    const std::filesystem::path engines = mCore->GetUserDataDir() / NW_PATH_ENGINES;
    std::filesystem::path best;
    std::filesystem::file_time_type bestTime {};
    for (const auto &entry : std::filesystem::directory_iterator(engines, ec)) {
        if (!entry.is_directory(ec))
            continue;
        for (const char *name : {"content", "Content"}) {
            const std::filesystem::path dir = entry.path() / name;
            if (!std::filesystem::exists(dir / "textures" / "face.png", ec))
                continue;
            const auto time = entry.last_write_time(ec);
            if (best.empty() || time > bestTime) {
                best = dir;
                bestTime = time;
            }
            break;
        }
    }
    return best;
}

void RenderService::WorkerMain() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock lock(mMutex);
            mCv.wait(lock, [this] { return mStopping || !mJobs.empty(); });
            if (mStopping)
                break;
            job = std::move(mJobs.front());
            mJobs.pop_front();
        }
        job();
    }
    // The GL context and decoded caches belong to this thread, so tear them down here.
    mWorkerResources.reset();
    mBackend.reset();
}

RenderService::WorkerResources &RenderService::GetWorkerResources() {
    if (!mWorkerResources)
        mWorkerResources = std::make_unique<WorkerResources>();
    return *mWorkerResources;
}

void RenderService::SyncWorkerCache() {
    WorkerResources &res = GetWorkerResources();
    const uint64_t gen = mResourceGen.load(std::memory_order_acquire);
    if (res.Generation != gen) {
        res.ClearAssets();
        res.Generation = gen;
    }
    std::vector<int64_t> stale;
    {
        std::lock_guard lock(mInvalidatedMutex);
        stale.swap(mInvalidatedAssets);
    }
    for (int64_t id : stale)
        res.EraseAsset(id);
}

void RenderService::InvalidateAsset(int64_t id) {
    std::lock_guard lock(mInvalidatedMutex);
    mInvalidatedAssets.push_back(id);
}

void RenderService::Enqueue(std::function<void()> fn) {
    {
        std::lock_guard lock(mMutex);
        mJobs.push_back(std::move(fn));
    }
    mCv.notify_all();
}

Backend &RenderService::WorkerBackend() {
    if (!mBackend) {
        const BackendType type = mPreferredBackend;
        std::string error;
        mBackend = CreateBackend(type, &error);
        if (!mBackend) {
            Out("Render", "Could not start the {} renderer ({}); using software", BackendTypeName(type), error);
            mBackend = CreateSoftwareBackend();
        }
        Out("Render", "Renderer: {}", mBackend->Describe());
        std::lock_guard lock(mMutex);
        mBackendDescription = mBackend->Describe();
    }
    return *mBackend;
}

std::string RenderService::BackendDescription() {
    std::lock_guard lock(mMutex);
    return mBackendDescription.empty() ? std::string("not started") : mBackendDescription;
}

RenderOptions RenderService::DefaultOptions(int width, int height) const {
    RenderOptions opts;
    opts.Width = width;
    opts.Height = height;
    if (Registry *reg = mCore->GetRegistry()) {
        // A value edited into registry.luau can come back as any numeric width.
        if (auto v = reg->GetKeyValue<int64_t>("render.supersample"))
            opts.Supersample = static_cast<int>(*v);
        else if (auto i = reg->GetKeyValue<int>("render.supersample"))
            opts.Supersample = *i;
        else if (auto d = reg->GetKeyValue<double>("render.supersample"))
            opts.Supersample = static_cast<int>(*d);
    }
    return opts;
}

RenderResult RenderService::Run(const RenderJob &job, AssetLookup lookup) {
    const bool cacheAssets = !lookup;
    const bool onLoop = std::this_thread::get_id() == mLoopThread;
    ProxyConfig proxy;
    if (onLoop) {
        if (Registry *reg = mCore->GetRegistry())
            proxy.Enabled = reg->GetKeyValue<bool>("emu.enable_roblox_proxy").value_or(true);
        if (proxy.Enabled && mCore->GetRbxKeychain())
            if (Account *acc = mCore->GetRbxKeychain()->GetActiveAccount(); acc && !acc->Token.empty())
                proxy.Cookie = ".ROBLOSECURITY=" + acc->Token + ";";
    }
    auto channel = std::make_shared<Channel>();
    channel->Lookup = lookup ? std::move(lookup) : (onLoop ? MountedLookup() : AssetLookup());
    auto result = std::make_shared<RenderResult>();
    Enqueue([this, channel, result, job, cacheAssets, proxy = std::move(proxy)] {
        SyncWorkerCache();
        ChannelSource source(this, channel, false, cacheAssets, proxy);
        *result = job(WorkerBackend(), source);
        {
            std::lock_guard lock(channel->Mutex);
            channel->Done = true;
        }
        channel->Cv.notify_all();
    });
    // Answer the worker's fetches here until it finishes. On the event loop, an async job queued
    // ahead of this one is waiting on fetches the blocked loop cannot run, so serve those too.
    for (;;) {
        std::unique_lock lock(channel->Mutex);
        channel->Cv.wait_for(lock, std::chrono::milliseconds(5), [&] { return channel->Done || !channel->Requests.empty(); });
        const bool done = channel->Done;
        lock.unlock();
        channel->Drain();
        if (onLoop) {
            std::vector<std::weak_ptr<Channel>> others;
            {
                std::lock_guard asyncLock(mAsyncMutex);
                others.swap(mAsyncChannels);
            }
            for (auto &weak : others)
                if (auto other = weak.lock())
                    other->Drain();
        }
        if (done)
            break;
    }
    return *result;
}

void RenderService::RunAsync(RenderJob job, std::function<void(RenderResult)> done, AssetLookup lookup) {
    const bool cacheAssets = !lookup;
    ProxyConfig proxy;
    if (Registry *reg = mCore->GetRegistry())
        proxy.Enabled = reg->GetKeyValue<bool>("emu.enable_roblox_proxy").value_or(true);
    if (proxy.Enabled && mCore->GetRbxKeychain())
        if (Account *acc = mCore->GetRbxKeychain()->GetActiveAccount(); acc && !acc->Token.empty())
            proxy.Cookie = ".ROBLOSECURITY=" + acc->Token + ";";
    auto channel = std::make_shared<Channel>();
    channel->Lookup = lookup ? std::move(lookup) : MountedLookup();
    std::weak_ptr<bool> alive = mAlive;
    Enqueue([this, channel, job = std::move(job), done = std::move(done), alive, cacheAssets, proxy = std::move(proxy)] {
        SyncWorkerCache();
        ChannelSource source(this, channel, true, cacheAssets, proxy);
        auto result = std::make_shared<RenderResult>(job(WorkerBackend(), source));
        mCore->RunOnEventLoop([done, result, alive] {
            if (!alive.expired() && done)
                done(std::move(*result));
        });
    });
}

AssetLookup RenderService::MountedLookup() {
    Core *core = mCore;
    return [core](int64_t id) -> std::optional<Bytes> {
        EmuDbManager *dbm = core->GetEmuDbManager();
        if (!dbm)
            return std::nullopt;
        Bytes data;
        for (EmuDb *db : dbm->GetMountedDatabases()) {
            if (db && db->RetrieveDecodedAssetData(id, 0, &data) == SqlDb::Response::Success && !data.empty())
                return data;
        }
        if (EmuDb *temp = dbm->GetTemporaryDatabase()) {
            if (temp->RetrieveDecodedAssetData(id, 0, &data) == SqlDb::Response::Success && !data.empty())
                return data;
        }
        return std::nullopt;
    };
}

AssetLookup RenderService::LookupPreferring(EmuDb *db) {
    std::weak_ptr<void> token = db ? db->GetLifetimeToken() : std::weak_ptr<void>();
    AssetLookup mounted = MountedLookup();
    return [db, token, mounted](int64_t id) -> std::optional<Bytes> {
        if (db && !token.expired()) {
            Bytes data;
            if (db->RetrieveDecodedAssetData(id, 0, &data) == SqlDb::Response::Success && !data.empty())
                return data;
        }
        return mounted(id);
    };
}

std::optional<Image> RenderService::CacheGet(const std::string &key) {
    std::lock_guard lock(mCacheMutex);
    auto it = mCacheIndex.find(key);
    if (it == mCacheIndex.end())
        return std::nullopt;
    mCache.splice(mCache.begin(), mCache, it->second);
    return it->second->second;
}

void RenderService::CachePut(const std::string &key, const Image &image) {
    std::lock_guard lock(mCacheMutex);
    if (auto it = mCacheIndex.find(key); it != mCacheIndex.end()) {
        it->second->second = image;
        mCache.splice(mCache.begin(), mCache, it->second);
        return;
    }
    mCache.emplace_front(key, image);
    mCacheIndex[key] = mCache.begin();
    while (mCache.size() > kCacheEntries) {
        mCacheIndex.erase(mCache.back().first);
        mCache.pop_back();
    }
}

void RenderService::ClearCache() {
    {
        std::lock_guard lock(mCacheMutex);
        mCache.clear();
        mCacheIndex.clear();
        mSceneCache.clear();
        mSceneCacheIndex.clear();
    }
    mResourceGen.fetch_add(1, std::memory_order_release);
}

std::optional<std::string> RenderService::SceneCacheGet(const std::string &key) {
    std::lock_guard lock(mCacheMutex);
    auto it = mSceneCacheIndex.find(key);
    if (it == mSceneCacheIndex.end())
        return std::nullopt;
    mSceneCache.splice(mSceneCache.begin(), mSceneCache, it->second);
    return it->second->second;
}

void RenderService::SceneCachePut(const std::string &key, const std::string &json) {
    std::lock_guard lock(mCacheMutex);
    if (auto it = mSceneCacheIndex.find(key); it != mSceneCacheIndex.end()) {
        it->second->second = json;
        mSceneCache.splice(mSceneCache.begin(), mSceneCache, it->second);
        return;
    }
    mSceneCache.emplace_front(key, json);
    mSceneCacheIndex[key] = mSceneCache.begin();
    while (mSceneCache.size() > 16) {
        mSceneCacheIndex.erase(mSceneCache.back().first);
        mSceneCache.pop_back();
    }
}

void RenderService::RenderAvatarSceneAsync(const AvatarDescription &avatar, std::function<void(std::string)> done) {
    const std::string key = avatar.CacheKey();
    if (auto hit = SceneCacheGet(key)) {
        done(std::move(*hit));
        return;
    }
    auto outJson = std::make_shared<std::string>();
    RunAsync(
        [avatar, outJson](Backend &, AssetSource &s) {
            RenderResult r;
            *outJson = SerializeAvatarSceneJson(avatar, s, &r.Error);
            r.Ok = !outJson->empty();
            return r;
        },
        [this, key, outJson, done = std::move(done)](RenderResult r) {
            if (r.Ok && !outJson->empty())
                SceneCachePut(key, *outJson);
            done(r.Ok ? std::move(*outJson) : std::string());
        });
}

std::string RenderService::RenderAvatarSceneNow(const AvatarDescription &avatar) {
    const std::string key = avatar.CacheKey();
    if (auto hit = SceneCacheGet(key))
        return *hit;
    auto outJson = std::make_shared<std::string>();
    RenderResult r = Run([avatar, outJson](Backend &, AssetSource &s) {
        RenderResult res;
        *outJson = SerializeAvatarSceneJson(avatar, s, &res.Error);
        res.Ok = !outJson->empty();
        return res;
    });
    if (r.Ok && !outJson->empty())
        SceneCachePut(key, *outJson);
    return r.Ok ? std::move(*outJson) : std::string();
}

void RenderService::RenderAvatarAsync(const AvatarDescription &avatar, AvatarView view, int size,
                                      std::function<void(RenderResult)> done) {
    const std::string key = std::format("avatar|{}|{}|{}", avatar.CacheKey(), view == AvatarView::Headshot ? "head" : "full", size);
    if (auto hit = CacheGet(key)) {
        RenderResult r;
        r.Ok = true;
        r.Picture = std::move(*hit);
        done(std::move(r));
        return;
    }
    const RenderOptions opts = DefaultOptions(size, size);
    RunAsync([avatar, view, opts](Backend &b, AssetSource &s) { return RenderAvatar(b, avatar, view, s, opts); },
             [this, key, done = std::move(done)](RenderResult r) {
                 if (r.Ok)
                     CachePut(key, r.Picture);
                 done(std::move(r));
             });
}

RenderResult RenderService::RenderAvatarNow(const AvatarDescription &avatar, AvatarView view, const RenderOptions &options) {
    const bool cacheable = !options.CameraOverride;
    const std::string key = std::format("avatar|{}|{}|{}x{}|{}|{}", avatar.CacheKey(), view == AvatarView::Headshot ? "head" : "full",
                                        options.Width, options.Height, options.Supersample,
                                        options.TransparentBackground ? (*options.TransparentBackground ? "t" : "o") : "-");
    if (cacheable)
        if (auto hit = CacheGet(key)) {
            RenderResult r;
            r.Ok = true;
            r.Picture = std::move(*hit);
            return r;
        }
    RenderResult r = Run([avatar, view, options](Backend &b, AssetSource &s) { return RenderAvatar(b, avatar, view, s, options); });
    if (r.Ok && cacheable)
        CachePut(key, r.Picture);
    return r;
}

void RenderService::RenderAssetAsync(int64_t id, int width, int height, std::function<void(RenderResult)> done,
                                     AssetLookup lookup) {
    const std::string key = std::format("asset|{}|{}x{}", id, width, height);
    if (!lookup)
        if (auto hit = CacheGet(key)) {
            RenderResult r;
            r.Ok = true;
            r.Picture = std::move(*hit);
            done(std::move(r));
            return;
        }
    const bool cacheable = !lookup;
    const RenderOptions opts = DefaultOptions(width, height);
    RunAsync([id, opts](Backend &b, AssetSource &s) { return RenderAsset(b, id, s, opts); },
             [this, key, cacheable, done = std::move(done)](RenderResult r) {
                 if (r.Ok && cacheable)
                     CachePut(key, r.Picture);
                 done(std::move(r));
             },
             std::move(lookup));
}

void RenderService::QueueAutoThumbnail(EmuDb *db, int64_t assetId, bool force) {
    if (db == nullptr)
        return;
    std::weak_ptr<void> token = db->GetLifetimeToken();
    // Deferred, so the write that triggered this (and anything batched after it) finishes first.
    mCore->RunOnEventLoop([this, db, token, assetId, force, alive = std::weak_ptr<bool>(mAlive)] {
        if (alive.expired() || token.expired() || db->Fail() || !db->AllowsRuntimeWrites())
            return;
        Statement stmt = db->PrepareStatement("SELECT Type FROM Asset WHERE Id = ?;");
        if (stmt.Fail())
            return;
        stmt.Bind(1, assetId);
        if (stmt.Step() != SQLITE_ROW)
            return;
        const int type = stmt.GetIntFromColumnIndex(0);
        if (!IsRenderableAssetType(type) || (!force && db->HasThumbnail(assetId)))
            return;

        const bool place = type == 9;
        AssetLookup lookup = LookupPreferring(db);
        auto store = [this, db, token, assetId](RenderResult r, bool wide) {
            if (token.expired() || db->Fail())
                return;
            if (!r.Ok) {
                Out("Render", "Automatic thumbnail for asset {} failed: {}", assetId, r.Error);
                return;
            }
            const Bytes png = r.Picture.EncodePng();
            const SqlDb::Response res = wide ? db->AddPlaceholderThumbnailToPlace(assetId, png)
                                             : db->AttachThumbnailDataToAsset(assetId, png);
            if (res == SqlDb::Response::Success)
                Out("Render", "Rendered {} thumbnail for asset {}", wide ? "a wide" : "a", assetId);
        };
        RenderAssetAsync(assetId, 420, 420, [store](RenderResult r) { store(std::move(r), false); }, lookup);
        if (place) {
            // The carousel image looks through the place's own saved camera, like a screenshot.
            RenderOptions opts = DefaultOptions(768, 432);
            opts.Camera = CameraMode::Saved;
            RunAsync([assetId, opts](Backend &b, AssetSource &s) -> RenderResult {
                         ResourceCache resources(s);
                         Scene scene;
                         RenderResult r;
                         auto bytes = resources.FetchAsset(assetId);
                         if (!bytes || !BuildFileScene(*bytes, resources, scene, &r.Error))
                             return r;
                         return RenderScene(b, scene, opts);
                     },
                     [store](RenderResult r) { store(std::move(r), true); }, lookup);
        }
    });
}
