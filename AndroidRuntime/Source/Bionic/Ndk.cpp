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
// File: Ndk.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Android NDK platform APIs: asset manager over the extracted APK
//              assets, configuration, and media format keys.
#include "Bionic.h"
#include "../Graphics/Etc1.h"
#include "../Graphics/Vulkan.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstring>
#include <fstream>
#include <atomic>
#include <mutex>
#include <vector>

using namespace NoobWarrior::Android;

namespace {

constexpr const char *kAssetRoot = "/data/app/com.roblox.client/assets/";

struct Asset {
    std::string androidPath;
    std::vector<uint8_t> data;
};

int sAssetManager;

struct Configuration {
    char language[2] = {'e', 'n'};
    char country[2] = {'U', 'S'};
};

const char *kMediaKeys[] = {"bitrate", "channel-count", "color-format", "frame-rate", "height",
                            "i-frame-interval", "mime", "sample-rate", "stride", "width"};
const char *sKeyBitRate = kMediaKeys[0], *sKeyChannelCount = kMediaKeys[1], *sKeyColorFormat = kMediaKeys[2],
           *sKeyFrameRate = kMediaKeys[3], *sKeyHeight = kMediaKeys[4], *sKeyIFrameInterval = kMediaKeys[5],
           *sKeyMime = kMediaKeys[6], *sKeySampleRate = kMediaKeys[7], *sKeyStride = kMediaKeys[8],
           *sKeyWidth = kMediaKeys[9];

}

BIONIC_DATA(AMEDIAFORMAT_KEY_BIT_RATE, sKeyBitRate);
BIONIC_DATA(AMEDIAFORMAT_KEY_CHANNEL_COUNT, sKeyChannelCount);
BIONIC_DATA(AMEDIAFORMAT_KEY_COLOR_FORMAT, sKeyColorFormat);
BIONIC_DATA(AMEDIAFORMAT_KEY_FRAME_RATE, sKeyFrameRate);
BIONIC_DATA(AMEDIAFORMAT_KEY_HEIGHT, sKeyHeight);
BIONIC_DATA(AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, sKeyIFrameInterval);
BIONIC_DATA(AMEDIAFORMAT_KEY_MIME, sKeyMime);
BIONIC_DATA(AMEDIAFORMAT_KEY_SAMPLE_RATE, sKeySampleRate);
BIONIC_DATA(AMEDIAFORMAT_KEY_STRIDE, sKeyStride);
BIONIC_DATA(AMEDIAFORMAT_KEY_WIDTH, sKeyWidth);

BIONIC_FN(void *, AAssetManager_fromJava, void *, void *) { return &sAssetManager; }

// A device build serves several logical asset roots that all resolve to one
// place; the APK keeps them as sibling directories and the engine asks under
// whichever root a given file lived in historically. Fonts live under content/
// but are requested as android/, the app's UI model lives under ExtraContent/
// but is requested as android/, and so on, so a miss retries under the siblings.
std::vector<std::string> AssetCandidates(const std::string &name) {
    static const char *kRoots[] = {"android/", "ExtraContent/", "content/"};
    std::vector<std::string> candidates{name};
    for (const char *root : kRoots) {
        const size_t length = strlen(root);
        if (name.compare(0, length, root) != 0)
            continue;
        const std::string rest = name.substr(length);
        for (const char *other : kRoots)
            if (other != root)
                candidates.push_back(other + rest);
        break;
    }
    return candidates;
}

BIONIC_FN(Asset *, AAssetManager_open, void *, const char *name, int) {
    for (const std::string &candidate : AssetCandidates(name ? name : "")) {
        std::string path = std::string(kAssetRoot) + candidate;
        std::ifstream in(MapAndroidPath(path.c_str()), std::ios::binary | std::ios::ate);
        if (!in)
            continue;
        std::vector<uint8_t> data((size_t)in.tellg());
        in.seekg(0);
        in.read((char *)data.data(), (std::streamsize)data.size());
        auto *asset = new Asset{path, std::move(data)};
        if (candidate.rfind("android/textures/sky/", 0) == 0 && OpenVulkan() && TranscodeEtc1KtxToBc1(asset->data))
            Log("[asset] %s converted from ETC1 to BC1 for Vulkan", candidate.c_str());
        return asset;
    }
    Log("[asset] missing %s", name ? name : "");
    return nullptr;
}
BIONIC_FN(void, AAsset_close, Asset *a) { delete a; }
BIONIC_FN(const void *, AAsset_getBuffer, Asset *a) { return a ? a->data.data() : nullptr; }
BIONIC_FN(long long, AAsset_getLength, Asset *a) { return a ? (long long)a->data.size() : 0; }

extern "C" SYSV int bionic___open_2(const char *path, int flags);
BIONIC_FN(int, AAsset_openFileDescriptor, Asset *a, long long *start, long long *length) {
    if (!a)
        return -1;
    *start = 0;
    *length = (long long)a->data.size();
    return bionic___open_2(a->androidPath.c_str(), 0);
}

BIONIC_FN(Configuration *, AConfiguration_new) { return new Configuration; }
BIONIC_FN(void, AConfiguration_delete, Configuration *c) { delete c; }
BIONIC_FN(void, AConfiguration_fromAssetManager, Configuration *, void *) {}
BIONIC_FN(void, AConfiguration_getLanguage, Configuration *c, char *out) { memcpy(out, c->language, 2); }
BIONIC_FN(void, AConfiguration_getCountry, Configuration *c, char *out) { memcpy(out, c->country, 2); }
BIONIC_FN(int32_t, AConfiguration_getNavHidden, Configuration *) { return 0; }
BIONIC_FN(int32_t, AConfiguration_getScreenSize, Configuration *) { return 3; }
BIONIC_FN(int32_t, AConfiguration_getScreenWidthDp, Configuration *) { return 1280; }
BIONIC_FN(int32_t, AConfiguration_getScreenHeightDp, Configuration *) { return 720; }

namespace {

struct LooperEntry {
    int fd, ident, events;
    SYSV int (*callback)(int, int, void *);
    void *data;
};

struct Looper {
    std::mutex m;
    std::vector<LooperEntry> entries;
};

thread_local Looper *tLooper = nullptr;
Looper *sMainLooper = nullptr;
std::atomic<uint32_t> sAppThreadPolling{0};

constexpr int kPollCallback = -2, kPollTimeout = -3, kEventInput = 1;

}

BIONIC_FN(Looper *, ALooper_forThread) { return tLooper; }
BIONIC_FN(Looper *, ALooper_prepare, int) {
    if (!tLooper)
        tLooper = new Looper;
    return tLooper;
}
BIONIC_FN(void, ALooper_acquire, Looper *) {}
BIONIC_FN(void, ALooper_release, Looper *) {}
BIONIC_FN(int, ALooper_addFd, Looper *l, int fd, int ident, int events, SYSV int (*cb)(int, int, void *), void *data) {
    if (!l)
        return -1;
    std::lock_guard lock(l->m);
    for (LooperEntry &e : l->entries)
        if (e.fd == fd) {
            e = {fd, ident, events, cb, data};
            return 1;
        }
    l->entries.push_back({fd, ident, events, cb, data});
    return 1;
}
BIONIC_FN(int, ALooper_removeFd, Looper *l, int fd) {
    if (!l)
        return -1;
    std::lock_guard lock(l->m);
    for (auto it = l->entries.begin(); it != l->entries.end(); ++it)
        if (it->fd == fd) {
            l->entries.erase(it);
            return 1;
        }
    return 0;
}
BIONIC_FN(int, ALooper_pollOnce, int timeoutMs, int *outFd, int *outEvents, void **outData) {
    Looper *l = tLooper;
    if (!l) {
        Log("[looper] pollOnce on a thread without a looper");
        return -4;
    }
    if (l != sMainLooper && !sAppThreadPolling.exchange(1))
        WakeByAddressAll(&sAppThreadPolling);
    if (l != sMainLooper) {
        static std::atomic<long> zeroPolls{0}, blockingPolls{0};
        long n = timeoutMs == 0 ? ++zeroPolls : ++blockingPolls;
        if ((timeoutMs == 0 && n == 1) || (timeoutMs != 0 && n <= 5))
            Log("[looper] app thread poll timeout=%d (zero=%ld blocking=%ld)", timeoutMs, zeroPolls.load(), blockingPolls.load());
    }
    ULONGLONG deadline = timeoutMs < 0 ? ~0ull : GetTickCount64() + (ULONGLONG)timeoutMs;
    for (;;) {
        uint32_t seen = FdActivitySeq();
        std::vector<LooperEntry> entries;
        {
            std::lock_guard lock(l->m);
            entries = l->entries;
        }
        for (const LooperEntry &e : entries) {
            if (!(e.events & kEventInput) || !FdReadable(e.fd))
                continue;
            if (e.callback) {
                if (e.callback(e.fd, kEventInput, e.data) == 0)
                    bionic_ALooper_removeFd(l, e.fd);
                return kPollCallback;
            }
            if (outFd) *outFd = e.fd;
            if (outEvents) *outEvents = kEventInput;
            if (outData) *outData = e.data;
            return e.ident;
        }
        if (timeoutMs == 0)
            return kPollTimeout;
        ULONGLONG now = GetTickCount64();
        if (now >= deadline)
            return kPollTimeout;
        WaitFdActivity(seen, deadline == ~0ull ? INFINITE : (DWORD)(deadline - now));
    }
}

namespace NoobWarrior::Android {

void PrepareMainLooper() { sMainLooper = bionic_ALooper_prepare(0); }

bool WaitForAppThreadLooper(unsigned long timeoutMs) {
    ULONGLONG deadline = GetTickCount64() + timeoutMs;
    uint32_t zero = 0;
    while (!sAppThreadPolling.load()) {
        ULONGLONG now = GetTickCount64();
        if (now >= deadline)
            return false;
        WaitOnAddress(&sAppThreadPolling, &zero, sizeof(zero), (DWORD)(deadline - now));
    }
    return true;
}

void RunMainLooper() {
    for (;;)
        bionic_ALooper_pollOnce(-1, nullptr, nullptr, nullptr);
}

}
