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
// File: Audio.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Implements org.fmod.FMOD and org.fmod.AudioDevice. FMOD plays and
//              records through AAudio (Bionic/AAudio.cpp); AudioDevice is its
//              AudioTrack fallback. AudioDevice is a blocking writer, so each
//              write queues PCM on an SDL audio stream and waits while more
//              than the device's buffer is still pending, which paces FMOD's
//              mixer thread the way AudioTrack.write would.
#include "Audio.h"
#include "Jni.h"
#include "Runtime.h"

#include <SDL3/SDL.h>

#include <mutex>

namespace NoobWarrior::Android {

namespace {

constexpr int kSampleRate = 48000;
constexpr int kBlockSize = 512;

std::mutex sMutex;
SDL_AudioStream *sStream = nullptr;
int sMaxQueued = 0;

bool OpenDevice(int channels, int rate, int samples, int buffers) {
    std::lock_guard lock(sMutex);
    if (sStream)
        SDL_DestroyAudioStream(sStream);
    sStream = nullptr;
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        Log("[audio] SDL audio init failed: %s", SDL_GetError());
        return false;
    }
    SDL_AudioSpec spec{SDL_AUDIO_S16LE, channels, rate};
    sStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!sStream) {
        Log("[audio] SDL_OpenAudioDeviceStream failed: %s", SDL_GetError());
        return false;
    }
    SDL_AudioSpec device;
    int deviceFrames = 0;
    if (!SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(sStream), &device, &deviceFrames) || device.freq <= 0)
        deviceFrames = 0;
    else
        deviceFrames = (int)((int64_t)deviceFrames * rate / device.freq);
    sMaxQueued = (samples * buffers + deviceFrames) * channels * 2;
    SDL_ResumeAudioStreamDevice(sStream);
    Log("[audio] output %d ch %d Hz, %d x %d frames on %s", channels, rate, buffers, samples,
        SDL_GetCurrentAudioDriver());
    return true;
}

}

void RegisterAudioMethods() {
    const char *fmod = "org/fmod/FMOD";
    auto boolean = [](bool v) { return [v](JObject *, const std::vector<JValue> &) { return JValue::Int(v); }; };
    RegisterJavaMethod(fmod, "checkInit", "()Z", boolean(true));
    RegisterJavaMethod(fmod, "supportsAAudio", "()Z", boolean(true));
    RegisterJavaMethod(fmod, "supportsLowLatency", "()Z", boolean(false));
    RegisterJavaMethod(fmod, "lowLatencyFlag", "()Z", boolean(false));
    RegisterJavaMethod(fmod, "proAudioFlag", "()Z", boolean(false));
    RegisterJavaMethod(fmod, "isBluetoothOn", "()Z", boolean(false));
    RegisterJavaMethod(fmod, "getOutputSampleRate", "()I",
                       [](JObject *, const std::vector<JValue> &) { return JValue::Int(kSampleRate); });
    RegisterJavaMethod(fmod, "getOutputBlockSize", "()I",
                       [](JObject *, const std::vector<JValue> &) { return JValue::Int(kBlockSize); });

    // Voice chat's WebRTC aborts the client unless the constructor reports audio parameters.
    const char *webrtc = "org/webrtc/voiceengine/WebRtcAudioManager";
    RegisterJavaMethod(webrtc, "<init>", "(J)V", [webrtc](JObject *, const std::vector<JValue> &a) {
        using CacheFn = SYSV void (*)(void *, JObject *, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t,
                                      int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);
        auto cache = (CacheFn)FindNativeMethod(webrtc, "nativeCacheAudioParameters");
        if (cache && !a.empty())
            cache(CurrentJniEnv(), FindJavaClass(webrtc), kSampleRate, 1, 1, 0, 0, 0, 0, 0, 0, 0, kSampleRate / 50,
                  kSampleRate / 50, a[0].i);
        return JValue{};
    });
    RegisterJavaMethod(webrtc, "init", "()Z", boolean(true));

    const char *device = "org/fmod/AudioDevice";
    RegisterJavaMethod(device, "init", "(IIII)Z", [](JObject *, const std::vector<JValue> &a) {
        if (a.size() < 4)
            return JValue::Int(0);
        return JValue::Int(OpenDevice((int)a[0].i, (int)a[1].i, (int)a[2].i, (int)a[3].i));
    });
    RegisterJavaMethod(device, "write", "([BI)V", [](JObject *, const std::vector<JValue> &a) {
        if (a.size() < 2 || !a[0].l)
            return JValue{};
        const std::vector<uint8_t> &pcm = a[0].l->bytes;
        int length = (int)std::min<int64_t>(a[1].i, (int64_t)pcm.size());
        SDL_AudioStream *stream;
        int maxQueued;
        {
            std::lock_guard lock(sMutex);
            stream = sStream;
            maxQueued = sMaxQueued;
        }
        if (!stream || length <= 0)
            return JValue{};
        SDL_PutAudioStreamData(stream, pcm.data(), length);
        while (SDL_GetAudioStreamQueued(stream) > maxQueued)
            SDL_Delay(1);
        return JValue{};
    });
    RegisterJavaMethod(device, "close", "()V", [](JObject *, const std::vector<JValue> &) {
        std::lock_guard lock(sMutex);
        if (sStream)
            SDL_DestroyAudioStream(sStream);
        sStream = nullptr;
        Log("[audio] output closed");
        return JValue{};
    });
}

}
