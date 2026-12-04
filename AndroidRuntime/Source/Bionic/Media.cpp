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

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <wmcodecdsp.h>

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
constexpr GUID kLowLatencyMode = {0x9c27891a, 0xed7a, 0x40e1, {0x88, 0xe8, 0xb2, 0x27, 0x27, 0xa0, 0x24, 0xee}};

struct MediaFormat {
    std::map<std::string, std::variant<int32_t, int64_t, float, std::string, std::vector<uint8_t>>> values;
    std::string text;
};

struct BufferInfo {
    int32_t offset, size;
    int64_t presentationTimeUs;
    uint32_t flags;
};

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
