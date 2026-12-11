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
// File: Media.cpp
// Started by: Hattozo
// Started on: 12/3/2026
// Description: NDK AMediaFormat and AMediaCodec decoders on Media Foundation. H.264 decodes on the GPU
//              when a D3D11 video device is available; output is NV12 or 16-bit PCM in byte buffers.
#include "Bionic.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <wmcodecdsp.h>
#elif defined(__APPLE__)
#include <AudioToolbox/AudioToolbox.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>
#endif

#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <set>
#include <map>
#include <mutex>
#include <string>
#include <variant>
#include <vector>

using namespace NoobWarrior::Android;

namespace {

constexpr int32_t kOk = 0, kErrorUnknown = -10000, kErrorInvalidParameter = -10012;
constexpr ssize_t kTryAgainLater = -1, kOutputFormatChanged = -2;
constexpr uint32_t kFlagEndOfStream = 4, kFlagDecodeOnly = 32;
constexpr int32_t kColorFormatNv12 = 21;
constexpr int kInputSlots = 4;
#ifdef _WIN32
constexpr GUID kLowLatencyMode = {0x9c27891a, 0xed7a, 0x40e1, {0x88, 0xe8, 0xb2, 0x27, 0x27, 0xa0, 0x24, 0xee}};
#endif

struct MediaFormat {
    std::map<std::string, std::variant<int32_t, int64_t, float, std::string, std::vector<uint8_t>>> values;
    std::string text;
};

struct BufferInfo {
    int32_t offset, size;
    int64_t presentationTimeUs;
    uint32_t flags;
};

#ifdef _WIN32
template <typename T> struct Com {
    T *p = nullptr;
    Com() = default;
    Com(const Com &) = delete;
    Com &operator=(const Com &) = delete;
    ~Com() { Reset(); }
    void Reset() {
        if (p)
            p->Release();
        p = nullptr;
    }
    T **operator&() {
        Reset();
        return &p;
    }
    T *operator->() const { return p; }
    operator T *() const { return p; }
};

enum class Kind { Avc, Aac };

struct Output {
    std::vector<uint8_t> data;
    int64_t ptsUs = 0;
    uint32_t flags = 0;
    bool busy = false;
};

struct Codec {
    Kind kind;
    std::string mime, name;
    std::mutex m;
    Com<IMFTransform> mft;
    Com<ID3D11Device> device;
    Com<IMFDXGIDeviceManager> manager;
    UINT resetToken = 0;
    bool hardware = false, providesSamples = false, started = false, formatPending = false;
    DWORD outputSize = 0;
    std::vector<uint8_t> inputs[kInputSlots];
    bool inputBusy[kInputSlots] = {};
    std::vector<Output> outputs;
    std::deque<size_t> ready;
    std::set<int64_t> decodeOnly;
    MediaFormat outputFormat;
    std::vector<uint8_t> codecConfig;
    int32_t sampleRate = 0, channels = 0;
};

void EnsureMediaFoundation() {
    static std::once_flag once;
    std::call_once(once, [] { MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET); });
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
}

void SetFormatInt(MediaFormat &f, const char *key, int32_t value) { f.values[key] = value; }

bool CreateHardwareManager(Codec &c) {
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                 D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                 D3D11_SDK_VERSION, &c.device, nullptr, nullptr)))
        return false;
    Com<ID3D10Multithread> multithread;
    if (SUCCEEDED(c.device->QueryInterface(__uuidof(ID3D10Multithread), (void **)&multithread)))
        multithread->SetMultithreadProtected(TRUE);
    if (FAILED(MFCreateDXGIDeviceManager(&c.resetToken, &c.manager)) ||
        FAILED(c.manager->ResetDevice(c.device, c.resetToken)))
        return false;
    return SUCCEEDED(c.mft->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)c.manager.p));
}

bool SetVideoOutputType(Codec &c) {
    for (DWORD i = 0;; i++) {
        Com<IMFMediaType> type;
        if (FAILED(c.mft->GetOutputAvailableType(0, i, &type)))
            return false;
        GUID subtype{};
        type->GetGUID(MF_MT_SUBTYPE, &subtype);
        if (subtype != MFVideoFormat_NV12 || FAILED(c.mft->SetOutputType(0, type, 0)))
            continue;
        UINT32 w = 0, h = 0;
        MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &w, &h);
        UINT32 visibleW = w, visibleH = h;
        MFVideoArea area{};
        if (SUCCEEDED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, (UINT8 *)&area, sizeof(area), nullptr))) {
            visibleW = (UINT32)area.Area.cx;
            visibleH = (UINT32)area.Area.cy;
        }
        MediaFormat &f = c.outputFormat;
        f.values["mime"] = c.mime;
        SetFormatInt(f, "color-format", kColorFormatNv12);
        SetFormatInt(f, "width", (int32_t)w);
        SetFormatInt(f, "height", (int32_t)h);
        SetFormatInt(f, "stride", (int32_t)w);
        SetFormatInt(f, "slice-height", (int32_t)h);
        SetFormatInt(f, "crop-left", 0);
        SetFormatInt(f, "crop-top", 0);
        SetFormatInt(f, "crop-right", (int32_t)visibleW - 1);
        SetFormatInt(f, "crop-bottom", (int32_t)visibleH - 1);
        c.formatPending = true;
        MFT_OUTPUT_STREAM_INFO info{};
        c.mft->GetOutputStreamInfo(0, &info);
        c.providesSamples = info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES);
        c.outputSize = info.cbSize ? info.cbSize : w * h * 3 / 2;
        Log("[media] %s decoder output %ux%u (visible %ux%u) NV12 on the %s", c.mime.c_str(), w, h, visibleW,
            visibleH, c.hardware ? "GPU" : "CPU");
        return true;
    }
}

bool SetAudioOutputType(Codec &c) {
    for (DWORD i = 0;; i++) {
        Com<IMFMediaType> type;
        if (FAILED(c.mft->GetOutputAvailableType(0, i, &type)))
            return false;
        GUID subtype{};
        type->GetGUID(MF_MT_SUBTYPE, &subtype);
        if (subtype != MFAudioFormat_PCM || MFGetAttributeUINT32(type, MF_MT_AUDIO_BITS_PER_SAMPLE, 0) != 16 ||
            FAILED(c.mft->SetOutputType(0, type, 0)))
            continue;
        c.sampleRate = (int32_t)MFGetAttributeUINT32(type, MF_MT_AUDIO_SAMPLES_PER_SECOND, c.sampleRate);
        c.channels = (int32_t)MFGetAttributeUINT32(type, MF_MT_AUDIO_NUM_CHANNELS, c.channels);
        MediaFormat &f = c.outputFormat;
        f.values["mime"] = c.mime;
        SetFormatInt(f, "sample-rate", c.sampleRate);
        SetFormatInt(f, "channel-count", c.channels);
        SetFormatInt(f, "pcm-encoding", 2);
        c.formatPending = true;
        MFT_OUTPUT_STREAM_INFO info{};
        c.mft->GetOutputStreamInfo(0, &info);
        c.providesSamples = info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES);
        c.outputSize = info.cbSize ? info.cbSize : 65536;
        return true;
    }
}

bool CopySample(IMFSample *sample, std::vector<uint8_t> &out) {
    Com<IMFMediaBuffer> buffer;
    if (FAILED(sample->GetBufferByIndex(0, &buffer)))
        return false;
    Com<IMF2DBuffer> buffer2d;
    if (SUCCEEDED(buffer->QueryInterface(__uuidof(IMF2DBuffer), (void **)&buffer2d))) {
        DWORD length = 0;
        if (SUCCEEDED(buffer2d->GetContiguousLength(&length))) {
            out.resize(length);
            if (SUCCEEDED(buffer2d->ContiguousCopyTo(out.data(), length)))
                return true;
        }
    }
    BYTE *data = nullptr;
    DWORD length = 0;
    if (FAILED(buffer->Lock(&data, nullptr, &length)))
        return false;
    out.assign(data, data + length);
    buffer->Unlock();
    return true;
}

void PushOutput(Codec &c, std::vector<uint8_t> data, int64_t ptsUs, uint32_t flags) {
    size_t slot = c.outputs.size();
    for (size_t i = 0; i < c.outputs.size(); i++)
        if (!c.outputs[i].busy) {
            slot = i;
            break;
        }
    if (slot == c.outputs.size())
        c.outputs.emplace_back();
    Output &o = c.outputs[slot];
    o.data = std::move(data);
    o.ptsUs = ptsUs;
    o.flags = flags;
    o.busy = true;
    c.ready.push_back(slot);
}

void DrainOutputs(Codec &c) {
    for (;;) {
        MFT_OUTPUT_DATA_BUFFER out{};
        Com<IMFSample> own;
        if (!c.providesSamples) {
            Com<IMFMediaBuffer> buffer;
            if (FAILED(MFCreateSample(&own)) || FAILED(MFCreateMemoryBuffer(c.outputSize, &buffer)))
                return;
            own->AddBuffer(buffer);
            out.pSample = own;
        }
        DWORD status = 0;
        const HRESULT hr = c.mft->ProcessOutput(0, 1, &out, &status);
        if (out.pEvents)
            out.pEvents->Release();
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
            if (!(c.kind == Kind::Avc ? SetVideoOutputType(c) : SetAudioOutputType(c)))
                return;
            continue;
        }
        if (FAILED(hr)) {
            if (hr != MF_E_TRANSFORM_NEED_MORE_INPUT)
                Log("[media] %s ProcessOutput failed 0x%08lx", c.mime.c_str(), (unsigned long)hr);
            return;
        }
        IMFSample *sample = out.pSample;
        LONGLONG time = 0;
        sample->GetSampleTime(&time);
        std::vector<uint8_t> data;
        if (!c.decodeOnly.erase(time / 10) && CopySample(sample, data))
            PushOutput(c, std::move(data), time / 10, 0);
        if (c.providesSamples)
            sample->Release();
    }
}

bool SubmitInput(Codec &c, const uint8_t *data, size_t size, int64_t ptsUs) {
    Com<IMFSample> sample;
    Com<IMFMediaBuffer> buffer;
    if (FAILED(MFCreateSample(&sample)) || FAILED(MFCreateMemoryBuffer((DWORD)size, &buffer)))
        return false;
    BYTE *dst = nullptr;
    buffer->Lock(&dst, nullptr, nullptr);
    memcpy(dst, data, size);
    buffer->Unlock();
    buffer->SetCurrentLength((DWORD)size);
    sample->AddBuffer(buffer);
    sample->SetSampleTime(ptsUs * 10);
    for (int attempt = 0; attempt < 2; attempt++) {
        const HRESULT hr = c.mft->ProcessInput(0, sample, 0);
        if (SUCCEEDED(hr)) {
            DrainOutputs(c);
            return true;
        }
        if (hr != MF_E_NOTACCEPTING) {
            Log("[media] %s ProcessInput failed 0x%08lx", c.mime.c_str(), (unsigned long)hr);
            return false;
        }
        DrainOutputs(c);
    }
    return false;
}

bool ConfigureAvc(Codec &c, MediaFormat *format) {
    if (FAILED(CoCreateInstance(CLSID_CMSH264DecoderMFT, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMFTransform),
                                (void **)&c.mft)))
        return false;
    Com<IMFAttributes> attributes;
    UINT32 d3dAware = 0;
    if (SUCCEEDED(c.mft->GetAttributes(&attributes))) {
        attributes->SetUINT32(kLowLatencyMode, TRUE);
        attributes->GetUINT32(MF_SA_D3D11_AWARE, &d3dAware);
    }
    c.hardware = d3dAware && CreateHardwareManager(c);
    if (!c.hardware) {
        c.manager.Reset();
        c.device.Reset();
    }
    Com<IMFMediaType> in;
    MFCreateMediaType(&in);
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    int32_t w = 0, h = 0;
    if (auto it = format->values.find("width"); it != format->values.end() && std::holds_alternative<int32_t>(it->second))
        w = std::get<int32_t>(it->second);
    if (auto it = format->values.find("height"); it != format->values.end() && std::holds_alternative<int32_t>(it->second))
        h = std::get<int32_t>(it->second);
    if (w > 0 && h > 0)
        MFSetAttributeSize(in, MF_MT_FRAME_SIZE, (UINT32)w, (UINT32)h);
    if (FAILED(c.mft->SetInputType(0, in, 0)))
        return false;
    for (const char *key : {"csd-0", "csd-1"})
        if (auto it = format->values.find(key); it != format->values.end())
            if (auto *bytes = std::get_if<std::vector<uint8_t>>(&it->second))
                c.codecConfig.insert(c.codecConfig.end(), bytes->begin(), bytes->end());
    return SetVideoOutputType(c);
}

bool ConfigureAac(Codec &c, MediaFormat *format) {
    if (FAILED(CoCreateInstance(CLSID_CMSAACDecMFT, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMFTransform),
                                (void **)&c.mft)))
        return false;
    auto intValue = [&](const char *key) {
        auto it = format->values.find(key);
        return it != format->values.end() && std::holds_alternative<int32_t>(it->second) ? std::get<int32_t>(it->second) : 0;
    };
    c.sampleRate = intValue("sample-rate");
    c.channels = intValue("channel-count");
    std::vector<uint8_t> config;
    if (auto it = format->values.find("csd-0"); it != format->values.end())
        if (auto *bytes = std::get_if<std::vector<uint8_t>>(&it->second))
            config = *bytes;
    const bool adts = intValue("is-adts") != 0;
    std::vector<uint8_t> userData(12, 0);
    userData[0] = adts ? 1 : 0;
    userData[2] = 0xfe;
    userData.insert(userData.end(), config.begin(), config.end());
    Com<IMFMediaType> in;
    MFCreateMediaType(&in);
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    in->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
    in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32)c.sampleRate);
    in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, (UINT32)c.channels);
    in->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    in->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, adts ? 1 : 0);
    in->SetBlob(MF_MT_USER_DATA, userData.data(), (UINT32)userData.size());
    if (FAILED(c.mft->SetInputType(0, in, 0)))
        return false;
    return SetAudioOutputType(c);
}

Codec *CreateDecoder(const char *mime) {
    if (!mime)
        return nullptr;
    Kind kind;
    const char *name;
    if (!strcmp(mime, "video/avc")) {
        kind = Kind::Avc;
        name = "c2.noobwarrior.avc.decoder";
    } else if (!strcmp(mime, "audio/mp4a-latm")) {
        kind = Kind::Aac;
        name = "c2.noobwarrior.aac.decoder";
    } else {
        Log("[media] no decoder for %s; the engine falls back to its own", mime);
        return nullptr;
    }
    EnsureMediaFoundation();
    auto *c = new Codec;
    c->kind = kind;
    c->mime = mime;
    c->name = name;
    return c;
}
#elif defined(__linux__)
struct Codec {};
Codec *CreateDecoder(const char *) { return nullptr; }
#else
enum class Kind { Avc, Aac };

struct Output {
    std::vector<uint8_t> data;
    int64_t ptsUs = 0;
    uint32_t flags = 0;
    bool busy = false;
};

struct DecodedFrame {
    std::vector<uint8_t> data;
    int64_t ptsUs = 0;
    int32_t width = 0, height = 0;
};

struct Codec {
    Kind kind;
    std::string mime, name;
    std::mutex m;
    bool started = false, formatPending = false;
    std::vector<uint8_t> inputs[kInputSlots];
    bool inputBusy[kInputSlots] = {};
    std::vector<Output> outputs;
    std::deque<size_t> ready;
    std::set<int64_t> decodeOnly;
    MediaFormat outputFormat;

    std::vector<uint8_t> sps, pps;
    CMVideoFormatDescriptionRef videoFormat = nullptr;
    VTDecompressionSessionRef session = nullptr;
    int32_t width = 0, height = 0;
    std::mutex decodedMutex;
    std::deque<DecodedFrame> decoded;

    AudioConverterRef converter = nullptr;
    std::vector<uint8_t> audioConfig;
    bool adts = false;
    int32_t sampleRate = 0, channels = 0;

    ~Codec() {
        if (session) {
            VTDecompressionSessionInvalidate(session);
            CFRelease(session);
        }
        if (videoFormat)
            CFRelease(videoFormat);
        if (converter)
            AudioConverterDispose(converter);
    }
};

void SetFormatInt(MediaFormat &f, const char *key, int32_t value) { f.values[key] = value; }

int32_t FormatInt(MediaFormat *format, const char *key) {
    auto it = format->values.find(key);
    return it != format->values.end() && std::holds_alternative<int32_t>(it->second) ? std::get<int32_t>(it->second) : 0;
}

const std::vector<uint8_t> *FormatBytes(MediaFormat *format, const char *key) {
    auto it = format->values.find(key);
    return it == format->values.end() ? nullptr : std::get_if<std::vector<uint8_t>>(&it->second);
}

void PushOutput(Codec &c, std::vector<uint8_t> data, int64_t ptsUs, uint32_t flags) {
    size_t slot = c.outputs.size();
    for (size_t i = 0; i < c.outputs.size(); i++)
        if (!c.outputs[i].busy) {
            slot = i;
            break;
        }
    if (slot == c.outputs.size())
        c.outputs.emplace_back();
    Output &o = c.outputs[slot];
    o.data = std::move(data);
    o.ptsUs = ptsUs;
    o.flags = flags;
    o.busy = true;
    c.ready.push_back(slot);
}

std::vector<std::pair<const uint8_t *, size_t>> SplitNals(const uint8_t *data, size_t size) {
    std::vector<std::pair<const uint8_t *, size_t>> nals;
    const bool annexB = size >= 4 && data[0] == 0 && data[1] == 0 && (data[2] == 1 || (data[2] == 0 && data[3] == 1));
    if (!annexB) {
        for (size_t at = 0; at + 4 <= size;) {
            const size_t length = ((size_t)data[at] << 24) | ((size_t)data[at + 1] << 16) | ((size_t)data[at + 2] << 8) | data[at + 3];
            if (!length || at + 4 + length > size)
                break;
            nals.emplace_back(data + at + 4, length);
            at += 4 + length;
        }
        return nals;
    }
    size_t start = std::string::npos;
    for (size_t i = 0; i + 3 <= size;) {
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            if (start != std::string::npos) {
                size_t end = i;
                while (end > start && data[end - 1] == 0)
                    end--;
                nals.emplace_back(data + start, end - start);
            }
            i += 3;
            start = i;
        } else
            i++;
    }
    if (start != std::string::npos && start < size)
        nals.emplace_back(data + start, size - start);
    return nals;
}

void VideoDecoded(void *refCon, void *frameRef, OSStatus status, VTDecodeInfoFlags, CVImageBufferRef image, CMTime pts,
                  CMTime) {
    auto *c = (Codec *)refCon;
    (void)frameRef;
    if (status != noErr || !image)
        return;
    CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
    DecodedFrame frame;
    frame.width = (int32_t)CVPixelBufferGetWidth(image);
    frame.height = (int32_t)CVPixelBufferGetHeight(image);
    frame.ptsUs = pts.timescale ? pts.value * 1000000 / pts.timescale : pts.value;
    const size_t w = (size_t)frame.width, h = (size_t)frame.height;
    frame.data.resize(w * h + w * ((h + 1) / 2));
    const auto *y = (const uint8_t *)CVPixelBufferGetBaseAddressOfPlane(image, 0);
    const size_t yStride = CVPixelBufferGetBytesPerRowOfPlane(image, 0);
    for (size_t row = 0; row < h; row++)
        memcpy(frame.data.data() + row * w, y + row * yStride, w);
    const auto *uv = (const uint8_t *)CVPixelBufferGetBaseAddressOfPlane(image, 1);
    const size_t uvStride = CVPixelBufferGetBytesPerRowOfPlane(image, 1);
    for (size_t row = 0; row < (h + 1) / 2; row++)
        memcpy(frame.data.data() + w * h + row * w, uv + row * uvStride, w);
    CVPixelBufferUnlockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
    std::lock_guard lock(c->decodedMutex);
    c->decoded.push_back(std::move(frame));
}

void DestroySession(Codec &c) {
    if (c.session) {
        VTDecompressionSessionWaitForAsynchronousFrames(c.session);
        VTDecompressionSessionInvalidate(c.session);
        CFRelease(c.session);
        c.session = nullptr;
    }
    if (c.videoFormat) {
        CFRelease(c.videoFormat);
        c.videoFormat = nullptr;
    }
}

bool CreateSession(Codec &c) {
    DestroySession(c);
    if (c.sps.empty() || c.pps.empty())
        return false;
    const uint8_t *sets[2] = {c.sps.data(), c.pps.data()};
    const size_t sizes[2] = {c.sps.size(), c.pps.size()};
    OSStatus status = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, 2, sets, sizes, 4,
                                                                          &c.videoFormat);
    if (status != noErr) {
        Log("[media] %s parameter sets rejected (%d)", c.mime.c_str(), (int)status);
        return false;
    }
    const int32_t pixelFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    CFNumberRef number = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &pixelFormat);
    const void *keys[] = {kCVPixelBufferPixelFormatTypeKey};
    const void *values[] = {number};
    CFDictionaryRef attributes = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
                                                    &kCFTypeDictionaryValueCallBacks);
    VTDecompressionOutputCallbackRecord callback{VideoDecoded, &c};
    status = VTDecompressionSessionCreate(kCFAllocatorDefault, c.videoFormat, nullptr, attributes, &callback, &c.session);
    CFRelease(attributes);
    CFRelease(number);
    if (status != noErr) {
        Log("[media] %s VTDecompressionSessionCreate failed (%d)", c.mime.c_str(), (int)status);
        return false;
    }
    const CMVideoDimensions dims = CMVideoFormatDescriptionGetDimensions(c.videoFormat);
    Log("[media] %s decoder ready for %dx%d on VideoToolbox", c.mime.c_str(), dims.width, dims.height);
    return true;
}

void CollectDecodedFrames(Codec &c) {
    std::deque<DecodedFrame> frames;
    {
        std::lock_guard lock(c.decodedMutex);
        frames.swap(c.decoded);
    }
    for (DecodedFrame &frame : frames) {
        if (frame.width != c.width || frame.height != c.height) {
            c.width = frame.width;
            c.height = frame.height;
            MediaFormat &f = c.outputFormat;
            f.values["mime"] = c.mime;
            SetFormatInt(f, "color-format", kColorFormatNv12);
            SetFormatInt(f, "width", c.width);
            SetFormatInt(f, "height", c.height);
            SetFormatInt(f, "stride", c.width);
            SetFormatInt(f, "slice-height", c.height);
            SetFormatInt(f, "crop-left", 0);
            SetFormatInt(f, "crop-top", 0);
            SetFormatInt(f, "crop-right", c.width - 1);
            SetFormatInt(f, "crop-bottom", c.height - 1);
            c.formatPending = true;
            Log("[media] %s decoder output %dx%d NV12", c.mime.c_str(), c.width, c.height);
        }
        if (!c.decodeOnly.erase(frame.ptsUs))
            PushOutput(c, std::move(frame.data), frame.ptsUs, 0);
    }
}

bool SubmitVideo(Codec &c, const uint8_t *data, size_t size, int64_t ptsUs) {
    std::vector<uint8_t> sample;
    bool parametersChanged = false;
    for (auto [nal, length] : SplitNals(data, size)) {
        const uint8_t type = nal[0] & 0x1f;
        if (type == 7 || type == 8) {
            std::vector<uint8_t> &slot = type == 7 ? c.sps : c.pps;
            if (slot.size() != length || memcmp(slot.data(), nal, length) != 0) {
                slot.assign(nal, nal + length);
                parametersChanged = true;
            }
            continue;
        }
        if (type == 9)
            continue;
        const uint32_t be = __builtin_bswap32((uint32_t)length);
        sample.insert(sample.end(), (const uint8_t *)&be, (const uint8_t *)&be + 4);
        sample.insert(sample.end(), nal, nal + length);
    }
    if ((parametersChanged || !c.session) && !CreateSession(c))
        return !parametersChanged || sample.empty();
    if (sample.empty())
        return true;
    CMBlockBufferRef block = nullptr;
    OSStatus status = CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, sample.size(), kCFAllocatorDefault,
                                                         nullptr, 0, sample.size(), 0, &block);
    if (status == noErr)
        status = CMBlockBufferReplaceDataBytes(sample.data(), block, 0, sample.size());
    CMSampleBufferRef buffer = nullptr;
    const CMSampleTimingInfo timing{kCMTimeInvalid, CMTimeMake(ptsUs, 1000000), kCMTimeInvalid};
    const size_t sampleSize = sample.size();
    if (status == noErr)
        status = CMSampleBufferCreateReady(kCFAllocatorDefault, block, c.videoFormat, 1, 1, &timing, 1, &sampleSize, &buffer);
    if (block)
        CFRelease(block);
    if (status != noErr) {
        Log("[media] %s could not wrap a sample (%d)", c.mime.c_str(), (int)status);
        return false;
    }
    status = VTDecompressionSessionDecodeFrame(c.session, buffer,
                                               kVTDecodeFrame_EnableAsynchronousDecompression |
                                                   kVTDecodeFrame_EnableTemporalProcessing,
                                               nullptr, nullptr);
    CFRelease(buffer);
    if (status != noErr) {
        static std::atomic<int> logged{0};
        if (logged++ < 5)
            Log("[media] %s VTDecompressionSessionDecodeFrame failed (%d)", c.mime.c_str(), (int)status);
        return false;
    }
    return true;
}

std::vector<uint8_t> EsdsCookie(const std::vector<uint8_t> &config) {
    auto descriptor = [](uint8_t tag, const std::vector<uint8_t> &body) {
        std::vector<uint8_t> out{tag, (uint8_t)(0x80 | ((body.size() >> 21) & 0x7f)), (uint8_t)(0x80 | ((body.size() >> 14) & 0x7f)),
                                 (uint8_t)(0x80 | ((body.size() >> 7) & 0x7f)), (uint8_t)(body.size() & 0x7f)};
        out.insert(out.end(), body.begin(), body.end());
        return out;
    };
    std::vector<uint8_t> decoderConfig{0x40, 0x15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const std::vector<uint8_t> specific = descriptor(0x05, config);
    decoderConfig.insert(decoderConfig.end(), specific.begin(), specific.end());
    std::vector<uint8_t> es{0, 0, 0};
    const std::vector<uint8_t> dc = descriptor(0x04, decoderConfig);
    es.insert(es.end(), dc.begin(), dc.end());
    const std::vector<uint8_t> sl = descriptor(0x06, {0x02});
    es.insert(es.end(), sl.begin(), sl.end());
    return descriptor(0x03, es);
}

bool ConfigureAudio(Codec &c, MediaFormat *format) {
    c.sampleRate = FormatInt(format, "sample-rate");
    c.channels = FormatInt(format, "channel-count");
    c.adts = FormatInt(format, "is-adts") != 0;
    if (const std::vector<uint8_t> *config = FormatBytes(format, "csd-0"))
        c.audioConfig = *config;
    if (c.sampleRate <= 0 || c.channels <= 0)
        return false;
    AudioStreamBasicDescription in{};
    in.mSampleRate = c.sampleRate;
    in.mFormatID = kAudioFormatMPEG4AAC;
    in.mChannelsPerFrame = (UInt32)c.channels;
    in.mFramesPerPacket = 1024;
    AudioStreamBasicDescription out{};
    out.mSampleRate = c.sampleRate;
    out.mFormatID = kAudioFormatLinearPCM;
    out.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
    out.mChannelsPerFrame = (UInt32)c.channels;
    out.mBitsPerChannel = 16;
    out.mBytesPerFrame = 2 * (UInt32)c.channels;
    out.mFramesPerPacket = 1;
    out.mBytesPerPacket = out.mBytesPerFrame;
    OSStatus status = AudioConverterNew(&in, &out, &c.converter);
    if (status != noErr) {
        Log("[media] %s AudioConverterNew failed (%d)", c.mime.c_str(), (int)status);
        return false;
    }
    if (!c.audioConfig.empty()) {
        const std::vector<uint8_t> cookie = EsdsCookie(c.audioConfig);
        status = AudioConverterSetProperty(c.converter, kAudioConverterDecompressionMagicCookie, (UInt32)cookie.size(),
                                           cookie.data());
        if (status != noErr)
            Log("[media] %s rejected its AudioSpecificConfig (%d)", c.mime.c_str(), (int)status);
    }
    MediaFormat &f = c.outputFormat;
    f.values["mime"] = c.mime;
    SetFormatInt(f, "sample-rate", c.sampleRate);
    SetFormatInt(f, "channel-count", c.channels);
    SetFormatInt(f, "pcm-encoding", 2);
    c.formatPending = true;
    Log("[media] %s decoder ready for %d Hz, %d channels on AudioToolbox", c.mime.c_str(), c.sampleRate, c.channels);
    return true;
}

struct AudioPacket {
    const uint8_t *data;
    UInt32 size;
    bool consumed;
    AudioStreamPacketDescription description;
};

OSStatus FeedAudioPacket(AudioConverterRef, UInt32 *packets, AudioBufferList *io, AudioStreamPacketDescription **descriptions,
                         void *user) {
    auto *packet = (AudioPacket *)user;
    if (packet->consumed) {
        *packets = 0;
        return 1;
    }
    packet->consumed = true;
    io->mNumberBuffers = 1;
    io->mBuffers[0].mData = (void *)packet->data;
    io->mBuffers[0].mDataByteSize = packet->size;
    io->mBuffers[0].mNumberChannels = 0;
    packet->description = {0, 0, packet->size};
    if (descriptions)
        *descriptions = &packet->description;
    *packets = 1;
    return noErr;
}

bool SubmitAudio(Codec &c, const uint8_t *data, size_t size, int64_t ptsUs) {
    if (c.adts && size >= 7 && data[0] == 0xff && (data[1] & 0xf0) == 0xf0) {
        const size_t header = (data[1] & 1) ? 7 : 9;
        if (size <= header)
            return true;
        data += header;
        size -= header;
    }
    AudioPacket packet{data, (UInt32)size, false, {}};
    std::vector<uint8_t> pcm(4096 * 2 * (size_t)c.channels);
    AudioBufferList list{};
    list.mNumberBuffers = 1;
    list.mBuffers[0].mNumberChannels = (UInt32)c.channels;
    list.mBuffers[0].mDataByteSize = (UInt32)pcm.size();
    list.mBuffers[0].mData = pcm.data();
    UInt32 frames = 4096;
    OSStatus status = AudioConverterFillComplexBuffer(c.converter, FeedAudioPacket, &packet, &frames, &list, nullptr);
    if (status != noErr && status != 1) {
        static std::atomic<int> logged{0};
        if (logged++ < 5)
            Log("[media] %s AudioConverterFillComplexBuffer failed (%d)", c.mime.c_str(), (int)status);
        return false;
    }
    pcm.resize((size_t)frames * 2 * (size_t)c.channels);
    if (!pcm.empty() && !c.decodeOnly.erase(ptsUs))
        PushOutput(c, std::move(pcm), ptsUs, 0);
    return true;
}

Codec *CreateDecoder(const char *mime) {
    if (!mime)
        return nullptr;
    Kind kind;
    const char *name;
    if (!strcmp(mime, "video/avc")) {
        kind = Kind::Avc;
        name = "c2.noobwarrior.avc.decoder";
    } else if (!strcmp(mime, "audio/mp4a-latm")) {
        kind = Kind::Aac;
        name = "c2.noobwarrior.aac.decoder";
    } else {
        Log("[media] no decoder for %s; the engine falls back to its own", mime);
        return nullptr;
    }
    auto *c = new Codec;
    c->kind = kind;
    c->mime = mime;
    c->name = name;
    return c;
}
#endif

const std::string *FormatString(MediaFormat *f, const char *key) {
    auto it = f->values.find(key);
    return it == f->values.end() ? nullptr : std::get_if<std::string>(&it->second);
}

}

BIONIC_FN(MediaFormat *, AMediaFormat_new) { return new MediaFormat; }
BIONIC_FN(int32_t, AMediaFormat_delete, MediaFormat *f) {
    delete f;
    return kOk;
}
BIONIC_FN(void, AMediaFormat_setInt32, MediaFormat *f, const char *key, int32_t value) { f->values[key] = value; }
BIONIC_FN(void, AMediaFormat_setInt64, MediaFormat *f, const char *key, int64_t value) { f->values[key] = value; }
BIONIC_FN(void, AMediaFormat_setFloat, MediaFormat *f, const char *key, float value) { f->values[key] = value; }
BIONIC_FN(void, AMediaFormat_setString, MediaFormat *f, const char *key, const char *value) {
    f->values[key] = std::string(value ? value : "");
}
BIONIC_FN(void, AMediaFormat_setBuffer, MediaFormat *f, const char *key, const void *data, size_t size) {
    f->values[key] = std::vector<uint8_t>((const uint8_t *)data, (const uint8_t *)data + size);
}
BIONIC_FN(bool, AMediaFormat_getInt32, MediaFormat *f, const char *key, int32_t *out) {
    auto it = f->values.find(key);
    if (it == f->values.end() || !std::holds_alternative<int32_t>(it->second))
        return false;
    *out = std::get<int32_t>(it->second);
    return true;
}
BIONIC_FN(bool, AMediaFormat_getInt64, MediaFormat *f, const char *key, int64_t *out) {
    auto it = f->values.find(key);
    if (it == f->values.end())
        return false;
    if (auto *v = std::get_if<int64_t>(&it->second))
        *out = *v;
    else if (auto *v32 = std::get_if<int32_t>(&it->second))
        *out = *v32;
    else
        return false;
    return true;
}
BIONIC_FN(bool, AMediaFormat_getFloat, MediaFormat *f, const char *key, float *out) {
    auto it = f->values.find(key);
    if (it == f->values.end() || !std::holds_alternative<float>(it->second))
        return false;
    *out = std::get<float>(it->second);
    return true;
}
BIONIC_FN(bool, AMediaFormat_getString, MediaFormat *f, const char *key, const char **out) {
    const std::string *s = FormatString(f, key);
    if (!s)
        return false;
    *out = s->c_str();
    return true;
}
BIONIC_FN(bool, AMediaFormat_getBuffer, MediaFormat *f, const char *key, void **data, size_t *size) {
    auto it = f->values.find(key);
    auto *bytes = it == f->values.end() ? nullptr : std::get_if<std::vector<uint8_t>>(&it->second);
    if (!bytes)
        return false;
    *data = bytes->data();
    *size = bytes->size();
    return true;
}
BIONIC_FN(const char *, AMediaFormat_toString, MediaFormat *f) {
    f->text = "{";
    for (const auto &[key, value] : f->values) {
        f->text += (f->text.size() > 1 ? ", " : "") + key + "=";
        if (auto *i = std::get_if<int32_t>(&value)) f->text += std::to_string(*i);
        else if (auto *l = std::get_if<int64_t>(&value)) f->text += std::to_string(*l);
        else if (auto *fl = std::get_if<float>(&value)) f->text += std::to_string(*fl);
        else if (auto *s = std::get_if<std::string>(&value)) f->text += *s;
        else f->text += std::to_string(std::get<std::vector<uint8_t>>(value).size()) + " bytes";
    }
    f->text += "}";
    return f->text.c_str();
}

BIONIC_FN(Codec *, AMediaCodec_createDecoderByType, const char *mime) { return CreateDecoder(mime); }
BIONIC_FN(Codec *, AMediaCodec_createCodecByName, const char *name) {
    if (name && strstr(name, ".avc."))
        return CreateDecoder("video/avc");
    if (name && strstr(name, ".aac."))
        return CreateDecoder("audio/mp4a-latm");
    Log("[media] no codec named %s", name ? name : "(null)");
    return nullptr;
}
BIONIC_FN(Codec *, AMediaCodec_createEncoderByType, const char *mime) {
    Log("[media] no encoder for %s", mime ? mime : "(null)");
    return nullptr;
}
#ifdef _WIN32
BIONIC_FN(int32_t, AMediaCodec_getName, Codec *c, char **out) {
    *out = c ? _strdup(c->name.c_str()) : nullptr;
    return c ? kOk : kErrorInvalidParameter;
}
BIONIC_FN(void, AMediaCodec_releaseName, Codec *, char *name) { free(name); }

BIONIC_FN(int32_t, AMediaCodec_configure, Codec *c, MediaFormat *format, void *surface, void *, uint32_t flags) {
    if (!c || !format)
        return kErrorInvalidParameter;
    if (surface || flags)
        Log("[media] %s configure with surface %p flags %u is not supported; using byte buffers", c->mime.c_str(),
            surface, flags);
    EnsureMediaFoundation();
    std::lock_guard lock(c->m);
    const bool ok = c->kind == Kind::Avc ? ConfigureAvc(*c, format) : ConfigureAac(*c, format);
    Log("[media] %s configure %s -> %s", c->mime.c_str(), bionic_AMediaFormat_toString(format), ok ? "ok" : "failed");
    return ok ? kOk : kErrorUnknown;
}

BIONIC_FN(int32_t, AMediaCodec_start, Codec *c) {
    std::lock_guard lock(c->m);
    c->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    c->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    c->started = true;
    if (!c->codecConfig.empty()) {
        SubmitInput(*c, c->codecConfig.data(), c->codecConfig.size(), 0);
        c->codecConfig.clear();
    }
    return kOk;
}

BIONIC_FN(int32_t, AMediaCodec_stop, Codec *c) {
    std::lock_guard lock(c->m);
    if (c->started)
        c->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
    c->started = false;
    return kOk;
}

BIONIC_FN(int32_t, AMediaCodec_flush, Codec *c) {
    std::lock_guard lock(c->m);
    c->mft->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
    c->ready.clear();
    c->decodeOnly.clear();
    for (Output &o : c->outputs)
        o.busy = false;
    for (bool &busy : c->inputBusy)
        busy = false;
    return kOk;
}

BIONIC_FN(int32_t, AMediaCodec_delete, Codec *c) {
    if (c && c->mft && c->started)
        c->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
    delete c;
    return kOk;
}

BIONIC_FN(ssize_t, AMediaCodec_dequeueInputBuffer, Codec *c, int64_t) {
    std::lock_guard lock(c->m);
    for (int i = 0; i < kInputSlots; i++)
        if (!c->inputBusy[i]) {
            c->inputBusy[i] = true;
            return i;
        }
    return kTryAgainLater;
}

BIONIC_FN(uint8_t *, AMediaCodec_getInputBuffer, Codec *c, size_t index, size_t *size) {
    std::lock_guard lock(c->m);
    if (index >= kInputSlots)
        return nullptr;
    std::vector<uint8_t> &buffer = c->inputs[index];
    if (buffer.empty())
        buffer.resize(4 << 20);
    *size = buffer.size();
    return buffer.data();
}

BIONIC_FN(int32_t, AMediaCodec_queueInputBuffer, Codec *c, size_t index, int64_t offset, size_t size, uint64_t ptsUs,
          uint32_t flags) {
    std::lock_guard lock(c->m);
    if (index >= kInputSlots)
        return kErrorInvalidParameter;
    c->inputBusy[index] = false;
    const uint8_t *data = c->inputs[index].data() + offset;
    // Seeking feeds frames before the target as decode-only, and Android never returns those.
    if (flags & kFlagDecodeOnly) {
        c->decodeOnly.insert((int64_t)ptsUs);
        if (c->decodeOnly.size() > 256)
            c->decodeOnly.erase(c->decodeOnly.begin());
    }
    if (size)
        SubmitInput(*c, data, size, (int64_t)ptsUs);
    if (flags & kFlagEndOfStream) {
        c->mft->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
        DrainOutputs(*c);
        PushOutput(*c, {}, (int64_t)ptsUs, kFlagEndOfStream);
    }
    return kOk;
}

BIONIC_FN(ssize_t, AMediaCodec_dequeueOutputBuffer, Codec *c, BufferInfo *info, int64_t) {
    std::lock_guard lock(c->m);
    if (c->formatPending) {
        c->formatPending = false;
        return kOutputFormatChanged;
    }
    if (c->ready.empty())
        return kTryAgainLater;
    const size_t index = c->ready.front();
    c->ready.pop_front();
    const Output &o = c->outputs[index];
    info->offset = 0;
    info->size = (int32_t)o.data.size();
    info->presentationTimeUs = o.ptsUs;
    info->flags = o.flags;
    return (ssize_t)index;
}

BIONIC_FN(uint8_t *, AMediaCodec_getOutputBuffer, Codec *c, size_t index, size_t *size) {
    std::lock_guard lock(c->m);
    if (index >= c->outputs.size())
        return nullptr;
    *size = c->outputs[index].data.size();
    return c->outputs[index].data.data();
}

BIONIC_FN(int32_t, AMediaCodec_releaseOutputBuffer, Codec *c, size_t index, bool) {
    std::lock_guard lock(c->m);
    if (index < c->outputs.size())
        c->outputs[index].busy = false;
    return kOk;
}

BIONIC_FN(MediaFormat *, AMediaCodec_getOutputFormat, Codec *c) {
    std::lock_guard lock(c->m);
    return new MediaFormat(c->outputFormat);
}
#elif defined(__APPLE__)
BIONIC_FN(int32_t, AMediaCodec_getName, Codec *c, char **out) {
    *out = c ? strdup(c->name.c_str()) : nullptr;
    return c ? kOk : kErrorInvalidParameter;
}
BIONIC_FN(void, AMediaCodec_releaseName, Codec *, char *name) { free(name); }

BIONIC_FN(int32_t, AMediaCodec_configure, Codec *c, MediaFormat *format, void *surface, void *, uint32_t flags) {
    if (!c || !format)
        return kErrorInvalidParameter;
    if (surface || flags)
        Log("[media] %s configure with surface %p flags %u is not supported; using byte buffers", c->mime.c_str(),
            surface, flags);
    std::lock_guard lock(c->m);
    bool ok;
    if (c->kind == Kind::Avc) {
        std::vector<uint8_t> config;
        for (const char *key : {"csd-0", "csd-1"})
            if (const std::vector<uint8_t> *bytes = FormatBytes(format, key))
                config.insert(config.end(), bytes->begin(), bytes->end());
        for (auto [nal, length] : SplitNals(config.data(), config.size())) {
            const uint8_t type = nal[0] & 0x1f;
            if (type == 7)
                c->sps.assign(nal, nal + length);
            else if (type == 8)
                c->pps.assign(nal, nal + length);
        }
        ok = c->sps.empty() || CreateSession(*c);
    } else
        ok = ConfigureAudio(*c, format);
    Log("[media] %s configure %s -> %s", c->mime.c_str(), bionic_AMediaFormat_toString(format), ok ? "ok" : "failed");
    return ok ? kOk : kErrorUnknown;
}

BIONIC_FN(int32_t, AMediaCodec_start, Codec *c) {
    std::lock_guard lock(c->m);
    c->started = true;
    return kOk;
}

BIONIC_FN(int32_t, AMediaCodec_stop, Codec *c) {
    std::lock_guard lock(c->m);
    if (c->session)
        VTDecompressionSessionWaitForAsynchronousFrames(c->session);
    c->started = false;
    return kOk;
}

BIONIC_FN(int32_t, AMediaCodec_flush, Codec *c) {
    std::lock_guard lock(c->m);
    if (c->session)
        VTDecompressionSessionWaitForAsynchronousFrames(c->session);
    if (c->converter)
        AudioConverterReset(c->converter);
    {
        std::lock_guard decodedLock(c->decodedMutex);
        c->decoded.clear();
    }
    c->ready.clear();
    c->decodeOnly.clear();
    for (Output &o : c->outputs)
        o.busy = false;
    for (bool &busy : c->inputBusy)
        busy = false;
    return kOk;
}

BIONIC_FN(int32_t, AMediaCodec_delete, Codec *c) {
    if (c && c->session)
        VTDecompressionSessionWaitForAsynchronousFrames(c->session);
    delete c;
    return kOk;
}

BIONIC_FN(ssize_t, AMediaCodec_dequeueInputBuffer, Codec *c, int64_t) {
    std::lock_guard lock(c->m);
    for (int i = 0; i < kInputSlots; i++)
        if (!c->inputBusy[i]) {
            c->inputBusy[i] = true;
            return i;
        }
    return kTryAgainLater;
}

BIONIC_FN(uint8_t *, AMediaCodec_getInputBuffer, Codec *c, size_t index, size_t *size) {
    std::lock_guard lock(c->m);
    if (index >= kInputSlots)
        return nullptr;
    std::vector<uint8_t> &buffer = c->inputs[index];
    if (buffer.empty())
        buffer.resize(4 << 20);
    *size = buffer.size();
    return buffer.data();
}

BIONIC_FN(int32_t, AMediaCodec_queueInputBuffer, Codec *c, size_t index, int64_t offset, size_t size, uint64_t ptsUs,
          uint32_t flags) {
    std::lock_guard lock(c->m);
    if (index >= kInputSlots)
        return kErrorInvalidParameter;
    c->inputBusy[index] = false;
    const uint8_t *data = c->inputs[index].data() + offset;
    if (flags & kFlagDecodeOnly) {
        c->decodeOnly.insert((int64_t)ptsUs);
        if (c->decodeOnly.size() > 256)
            c->decodeOnly.erase(c->decodeOnly.begin());
    }
    if (size) {
        if (c->kind == Kind::Avc)
            SubmitVideo(*c, data, size, (int64_t)ptsUs);
        else
            SubmitAudio(*c, data, size, (int64_t)ptsUs);
    }
    if (flags & kFlagEndOfStream) {
        if (c->session) {
            VTDecompressionSessionFinishDelayedFrames(c->session);
            VTDecompressionSessionWaitForAsynchronousFrames(c->session);
        }
        CollectDecodedFrames(*c);
        PushOutput(*c, {}, (int64_t)ptsUs, kFlagEndOfStream);
    }
    return kOk;
}

BIONIC_FN(ssize_t, AMediaCodec_dequeueOutputBuffer, Codec *c, BufferInfo *info, int64_t) {
    std::lock_guard lock(c->m);
    if (c->kind == Kind::Avc)
        CollectDecodedFrames(*c);
    if (c->formatPending) {
        c->formatPending = false;
        return kOutputFormatChanged;
    }
    if (c->ready.empty())
        return kTryAgainLater;
    const size_t index = c->ready.front();
    c->ready.pop_front();
    const Output &o = c->outputs[index];
    info->offset = 0;
    info->size = (int32_t)o.data.size();
    info->presentationTimeUs = o.ptsUs;
    info->flags = o.flags;
    return (ssize_t)index;
}

BIONIC_FN(uint8_t *, AMediaCodec_getOutputBuffer, Codec *c, size_t index, size_t *size) {
    std::lock_guard lock(c->m);
    if (index >= c->outputs.size())
        return nullptr;
    *size = c->outputs[index].data.size();
    return c->outputs[index].data.data();
}

BIONIC_FN(int32_t, AMediaCodec_releaseOutputBuffer, Codec *c, size_t index, bool) {
    std::lock_guard lock(c->m);
    if (index < c->outputs.size())
        c->outputs[index].busy = false;
    return kOk;
}

BIONIC_FN(MediaFormat *, AMediaCodec_getOutputFormat, Codec *c) {
    std::lock_guard lock(c->m);
    return new MediaFormat(c->outputFormat);
}
#endif
