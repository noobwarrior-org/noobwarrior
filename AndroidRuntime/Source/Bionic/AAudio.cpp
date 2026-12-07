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
// File: AAudio.cpp
// Started by: Hattozo
// Started on: 12/3/2026
// Description: The NDK's AAudio API on SDL3 audio streams, for playback and the
//              microphone. FMOD records only through AAudio or OpenSL ES.
#include "Bionic.h"
#include "../Runtime.h"

#include <SDL3/SDL.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <vector>

using namespace NoobWarrior::Android;

namespace {

constexpr int32_t kOk = 0, kErrorIllegalArgument = -898, kErrorInternal = -896, kErrorInvalidState = -895,
                  kErrorUnavailable = -889, kErrorTimeout = -885;
constexpr int32_t kDirectionOutput = 0, kDirectionInput = 1;
constexpr int32_t kFormatI16 = 1, kFormatFloat = 2;
constexpr int32_t kStateOpen = 2, kStateStarting = 3, kStateStarted = 4, kStatePausing = 5, kStatePaused = 6,
                  kStateFlushed = 8, kStateStopping = 9, kStateStopped = 10, kStateClosed = 12;
constexpr int32_t kCallbackContinue = 0;
constexpr int32_t kPerformanceNone = 10;
constexpr int32_t kSampleRate = 48000;
constexpr int32_t kFramesPerBurst = 480;

struct AAudioStream;
using DataCallback = SYSV int32_t (*)(AAudioStream *, void *, void *, int32_t);
using ErrorCallback = SYSV void (*)(AAudioStream *, void *, int32_t);

struct Builder {
    int32_t direction = kDirectionOutput, sampleRate = 0, channels = 0, format = 0;
    int32_t performanceMode = kPerformanceNone, capacity = 0, framesPerCallback = 0;
    DataCallback dataCallback = nullptr;
    void *dataUser = nullptr;
    ErrorCallback errorCallback = nullptr;
    void *errorUser = nullptr;
};

struct AAudioStream {
    Builder config;
    SDL_AudioStream *sdl = nullptr;
    std::atomic<int32_t> state{kStateOpen};
    std::atomic<bool> pumping{false};
    void *pump = nullptr;
    std::atomic<uint32_t> pumpThreadId{0};
    std::mutex controlMutex;
    int32_t bufferSize = kFramesPerBurst * 2;
    int32_t deviceFrames = 0;
    std::atomic<int64_t> frames{0};

    int32_t FrameBytes() const { return config.channels * (config.format == kFormatFloat ? 4 : 2); }
    int32_t QueueLimitBytes() const { return (bufferSize + deviceFrames) * FrameBytes(); }
};

bool EnsureAudio() {
    if (SDL_WasInit(SDL_INIT_AUDIO) || SDL_InitSubSystem(SDL_INIT_AUDIO))
        return true;
    Log("[aaudio] SDL audio init failed: %s", SDL_GetError());
    return false;
}

SYSV void *PumpThread(void *arg) {
    auto *s = (AAudioStream *)arg;
    s->pumpThreadId = SDL_GetCurrentThreadID();
    const int32_t burst = s->config.framesPerCallback > 0 ? s->config.framesPerCallback : kFramesPerBurst;
    std::vector<uint8_t> buffer((size_t)burst * s->FrameBytes());
    const bool output = s->config.direction == kDirectionOutput;
    while (s->pumping) {
        const int bytes = (int)buffer.size();
        bool ready = output ? SDL_GetAudioStreamQueued(s->sdl) < s->QueueLimitBytes()
                            : SDL_GetAudioStreamAvailable(s->sdl) >= bytes;
        if (!ready) {
            SDL_Delay(1);
            continue;
        }
        if (!output)
            SDL_GetAudioStreamData(s->sdl, buffer.data(), bytes);
        else
            memset(buffer.data(), 0, buffer.size());
        if (s->config.dataCallback(s, s->config.dataUser, buffer.data(), burst) != kCallbackContinue) {
            s->pumping = false;
            s->state = kStateStopped;
            break;
        }
        if (output)
            SDL_PutAudioStreamData(s->sdl, buffer.data(), bytes);
        s->frames += burst;
    }
    s->pumpThreadId = 0;
    return nullptr;
}

void StopPump(AAudioStream *s) {
    s->pumping = false;
    // A data callback may stop its own stream; that thread can't wait for itself.
    if (s->pump && s->pumpThreadId != SDL_GetCurrentThreadID())
        WaitElfThread(s->pump);
    s->pump = nullptr;
}

int32_t Pause(AAudioStream *s, int32_t settled) {
    std::lock_guard lock(s->controlMutex);
    StopPump(s);
    if (s->sdl)
        SDL_PauseAudioStreamDevice(s->sdl);
    s->state = settled;
    return kOk;
}

} // namespace

BIONIC_FN(int32_t, AAudio_createStreamBuilder, Builder **out) {
    *out = new Builder;
    return kOk;
}
BIONIC_FN(int32_t, AAudioStreamBuilder_delete, Builder *b) {
    delete b;
    return kOk;
}
BIONIC_FN(void, AAudioStreamBuilder_setDirection, Builder *b, int32_t v) { b->direction = v; }
BIONIC_FN(void, AAudioStreamBuilder_setSampleRate, Builder *b, int32_t v) { b->sampleRate = v; }
BIONIC_FN(void, AAudioStreamBuilder_setChannelCount, Builder *b, int32_t v) { b->channels = v; }
BIONIC_FN(void, AAudioStreamBuilder_setSamplesPerFrame, Builder *b, int32_t v) { b->channels = v; }
BIONIC_FN(void, AAudioStreamBuilder_setFormat, Builder *b, int32_t v) { b->format = v; }
BIONIC_FN(void, AAudioStreamBuilder_setPerformanceMode, Builder *b, int32_t v) { b->performanceMode = v; }
BIONIC_FN(void, AAudioStreamBuilder_setBufferCapacityInFrames, Builder *b, int32_t v) { b->capacity = v; }
BIONIC_FN(void, AAudioStreamBuilder_setFramesPerDataCallback, Builder *b, int32_t v) { b->framesPerCallback = v; }
BIONIC_FN(void, AAudioStreamBuilder_setDataCallback, Builder *b, DataCallback cb, void *user) {
    b->dataCallback = cb;
    b->dataUser = user;
}
BIONIC_FN(void, AAudioStreamBuilder_setErrorCallback, Builder *b, ErrorCallback cb, void *user) {
    b->errorCallback = cb;
    b->errorUser = user;
}
BIONIC_FN(void, AAudioStreamBuilder_setSharingMode, Builder *, int32_t) {}
BIONIC_FN(void, AAudioStreamBuilder_setDeviceId, Builder *, int32_t) {}
BIONIC_FN(void, AAudioStreamBuilder_setUsage, Builder *, int32_t) {}
BIONIC_FN(void, AAudioStreamBuilder_setContentType, Builder *, int32_t) {}
BIONIC_FN(void, AAudioStreamBuilder_setInputPreset, Builder *, int32_t) {}
BIONIC_FN(void, AAudioStreamBuilder_setSessionId, Builder *, int32_t) {}
BIONIC_FN(void, AAudioStreamBuilder_setAllowedCapturePolicy, Builder *, int32_t) {}
BIONIC_FN(void, AAudioStreamBuilder_setPrivacySensitive, Builder *, bool) {}

BIONIC_FN(int32_t, AAudioStreamBuilder_openStream, Builder *b, AAudioStream **out) {
    *out = nullptr;
    if (!b || (b->direction != kDirectionOutput && b->direction != kDirectionInput))
        return kErrorIllegalArgument;
    if (!EnsureAudio())
        return kErrorUnavailable;
    auto *s = new AAudioStream;
    s->config = *b;
    const bool input = b->direction == kDirectionInput;
    s->config.sampleRate = b->sampleRate > 0 ? b->sampleRate : kSampleRate;
    s->config.channels = b->channels > 0 ? b->channels : (input ? 1 : 2);
    s->config.format = b->format == kFormatFloat ? kFormatFloat : kFormatI16;
    SDL_AudioSpec spec{s->config.format == kFormatFloat ? SDL_AUDIO_F32LE : SDL_AUDIO_S16LE, s->config.channels,
                       s->config.sampleRate};
    s->sdl = SDL_OpenAudioDeviceStream(input ? SDL_AUDIO_DEVICE_DEFAULT_RECORDING : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                       &spec, nullptr, nullptr);
    if (!s->sdl) {
        Log("[aaudio] opening the %s failed: %s", input ? "microphone" : "speaker", SDL_GetError());
        delete s;
        return kErrorUnavailable;
    }
    SDL_AudioSpec device;
    int deviceFrames = 0;
    if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(s->sdl), &device, &deviceFrames) && device.freq > 0)
        s->deviceFrames = (int32_t)((int64_t)deviceFrames * s->config.sampleRate / device.freq);
    Log("[aaudio] opened %s: %d Hz, %d ch, %s, %s, device period %d frames", input ? "microphone" : "playback",
        s->config.sampleRate, s->config.channels, s->config.format == kFormatFloat ? "float" : "s16",
        b->dataCallback ? "callback" : "blocking", s->deviceFrames);
    *out = s;
    return kOk;
}

BIONIC_FN(int32_t, AAudioStream_requestStart, AAudioStream *s) {
    std::lock_guard lock(s->controlMutex);
    if (s->state == kStateStarted)
        return kOk;
    s->state = kStateStarting;
    SDL_ResumeAudioStreamDevice(s->sdl);
    s->state = kStateStarted;
    if (s->config.dataCallback && !s->pump) {
        s->pumping = true;
        s->pump = StartElfThread(&PumpThread, s, 256 << 10);
    }
    return kOk;
}
BIONIC_FN(int32_t, AAudioStream_requestPause, AAudioStream *s) {
    s->state = kStatePausing;
    return Pause(s, kStatePaused);
}
BIONIC_FN(int32_t, AAudioStream_requestStop, AAudioStream *s) {
    s->state = kStateStopping;
    return Pause(s, kStateStopped);
}
BIONIC_FN(int32_t, AAudioStream_requestFlush, AAudioStream *s) {
    if (s->state != kStatePaused)
        return kErrorInvalidState;
    SDL_ClearAudioStream(s->sdl);
    s->state = kStateFlushed;
    return kOk;
}
BIONIC_FN(int32_t, AAudioStream_close, AAudioStream *s) {
    if (!s)
        return kErrorIllegalArgument;
    Pause(s, kStateClosed);
    SDL_DestroyAudioStream(s->sdl);
    delete s;
    return kOk;
}
BIONIC_FN(int32_t, AAudioStream_release, AAudioStream *s) {
    Pause(s, kStateStopped);
    return kOk;
}
BIONIC_FN(int32_t, AAudioStream_getState, AAudioStream *s) { return s->state; }
BIONIC_FN(int32_t, AAudioStream_waitForStateChange, AAudioStream *s, int32_t current, int32_t *next,
          int64_t timeoutNanos) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeoutNanos);
    while (s->state == current && std::chrono::steady_clock::now() < deadline)
        SDL_Delay(1);
    if (next)
        *next = s->state;
    return s->state == current ? kErrorTimeout : kOk;
}

BIONIC_FN(int32_t, AAudioStream_read, AAudioStream *s, void *buffer, int32_t numFrames, int64_t timeoutNanos) {
    if (s->config.direction != kDirectionInput || s->config.dataCallback)
        return kErrorIllegalArgument;
    if (s->state != kStateStarted)
        return kErrorInvalidState;
    const int32_t frameBytes = s->FrameBytes();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeoutNanos);
    int32_t done = 0;
    while (done < numFrames) {
        int got = SDL_GetAudioStreamData(s->sdl, (uint8_t *)buffer + done * frameBytes, (numFrames - done) * frameBytes);
        if (got < 0)
            return kErrorInternal;
        done += got / frameBytes;
        if (done >= numFrames || timeoutNanos <= 0 || std::chrono::steady_clock::now() >= deadline)
            break;
        SDL_Delay(1);
    }
    s->frames += done;
    return done;
}
BIONIC_FN(int32_t, AAudioStream_write, AAudioStream *s, const void *buffer, int32_t numFrames, int64_t timeoutNanos) {
    if (s->config.direction != kDirectionOutput || s->config.dataCallback)
        return kErrorIllegalArgument;
    if (s->state != kStateStarted)
        return kErrorInvalidState;
    const int32_t frameBytes = s->FrameBytes();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeoutNanos);
    while (SDL_GetAudioStreamQueued(s->sdl) >= s->QueueLimitBytes()) {
        if (timeoutNanos <= 0 || std::chrono::steady_clock::now() >= deadline)
            return 0;
        SDL_Delay(1);
    }
    SDL_PutAudioStreamData(s->sdl, buffer, numFrames * frameBytes);
    s->frames += numFrames;
    return numFrames;
}

BIONIC_FN(int32_t, AAudioStream_getSampleRate, AAudioStream *s) { return s->config.sampleRate; }
BIONIC_FN(int32_t, AAudioStream_getChannelCount, AAudioStream *s) { return s->config.channels; }
BIONIC_FN(int32_t, AAudioStream_getSamplesPerFrame, AAudioStream *s) { return s->config.channels; }
BIONIC_FN(int32_t, AAudioStream_getFormat, AAudioStream *s) { return s->config.format; }
BIONIC_FN(int32_t, AAudioStream_getDirection, AAudioStream *s) { return s->config.direction; }
BIONIC_FN(int32_t, AAudioStream_getPerformanceMode, AAudioStream *s) { return s->config.performanceMode; }
BIONIC_FN(int32_t, AAudioStream_getSharingMode, AAudioStream *) { return 1; }
BIONIC_FN(int32_t, AAudioStream_getDeviceId, AAudioStream *) { return 1; }
BIONIC_FN(int32_t, AAudioStream_getFramesPerBurst, AAudioStream *) { return kFramesPerBurst; }
BIONIC_FN(int32_t, AAudioStream_getFramesPerDataCallback, AAudioStream *s) { return s->config.framesPerCallback; }
BIONIC_FN(int32_t, AAudioStream_getBufferCapacityInFrames, AAudioStream *s) {
    return s->config.capacity > 0 ? s->config.capacity : kFramesPerBurst * 8;
}
BIONIC_FN(int32_t, AAudioStream_getBufferSizeInFrames, AAudioStream *s) { return s->bufferSize; }
BIONIC_FN(int32_t, AAudioStream_setBufferSizeInFrames, AAudioStream *s, int32_t frames) {
    const int32_t capacity = bionic_AAudioStream_getBufferCapacityInFrames(s);
    s->bufferSize = frames < kFramesPerBurst ? kFramesPerBurst : frames > capacity ? capacity : frames;
    return s->bufferSize;
}
BIONIC_FN(int32_t, AAudioStream_getXRunCount, AAudioStream *) { return 0; }
BIONIC_FN(int64_t, AAudioStream_getFramesRead, AAudioStream *s) { return s->frames; }
BIONIC_FN(int64_t, AAudioStream_getFramesWritten, AAudioStream *s) { return s->frames; }
BIONIC_FN(int32_t, AAudioStream_getTimestamp, AAudioStream *s, int32_t, int64_t *framePosition, int64_t *timeNanos) {
    if (framePosition)
        *framePosition = s->frames;
    if (timeNanos)
        *timeNanos = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch()).count();
    return kOk;
}
BIONIC_FN(const char *, AAudio_convertResultToText, int32_t result) { return result == kOk ? "AAUDIO_OK" : "AAUDIO_ERROR"; }
BIONIC_FN(const char *, AAudio_convertStreamStateToText, int32_t) { return "AAUDIO_STREAM_STATE"; }
