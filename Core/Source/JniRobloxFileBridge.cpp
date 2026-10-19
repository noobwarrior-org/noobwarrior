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
// File: JniRobloxFileBridge.cpp
// Started by: Hattozo
// Started on: 10/18/2026
// Description: Read-only JNI surface over the Roblox file format for the Android SDK's Explorer and
//   Properties views. Instances are addressed by per-file keys; values are rendered the way the Qt
//   SDK's PropertiesWidget renders them.
//   This file is only compiled into NoobWarrior.Core on Android (see Core/CMakeLists.txt).
#include <jni.h>
#include <android/log.h>

#include "JniStrings.h"

#include <NoobWarrior/Roblox/FileFormat/RobloxFile.h>
#include <NoobWarrior/Roblox/FileFormat/DataTypes/DataTypes.h>
#include <NoobWarrior/Roblox/FileFormat/Utility/BrickColors.h>

#ifdef NOOBWARRIOR_HAVE_GENERATED_ROBLOX_API
#include <NoobWarrior/Roblox/FileFormat/Generated/EnumItems.h>
#include <NoobWarrior/Roblox/FileFormat/Generated/Registry.h>
#endif

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

using namespace NoobWarrior;
using json = nlohmann::json;

namespace {
    struct OpenRobloxFile {
        std::mutex Mutex;
        std::unique_ptr<Roblox::RobloxFile> File;
        std::vector<Roblox::Instance *> Instances;
        std::unordered_map<Roblox::Instance *, int64_t> Keys;

        int64_t KeyOf(Roblox::Instance *instance) {
            auto [it, inserted] = Keys.try_emplace(instance, static_cast<int64_t>(Instances.size()));
            if (inserted) Instances.push_back(instance);
            return it->second;
        }

        Roblox::Instance *Find(jlong key) {
            if (key < 0 || static_cast<size_t>(key) >= Instances.size()) return nullptr;
            return Instances[static_cast<size_t>(key)];
        }
    };

    std::mutex gFilesMutex;
    std::map<jlong, std::shared_ptr<OpenRobloxFile>> gFiles;
    jlong gNextHandle = 1;
    std::string gLastOpenError;

    struct RenderedValue {
        std::string Text;
        std::optional<std::string> Swatch;
        std::optional<bool> Bool;
    };

    std::shared_ptr<OpenRobloxFile> Find(jlong handle) {
        std::lock_guard<std::mutex> lock(gFilesMutex);
        auto it = gFiles.find(handle);
        return it == gFiles.end() ? nullptr : it->second;
    }

    jlong Register(std::unique_ptr<Roblox::RobloxFile> file) {
        auto entry = std::make_shared<OpenRobloxFile>();
        entry->File = std::move(file);
        entry->KeyOf(entry->File.get());
        std::lock_guard<std::mutex> lock(gFilesMutex);
        gLastOpenError.clear();
        jlong handle = gNextHandle++;
        gFiles.emplace(handle, std::move(entry));
        return handle;
    }

    jlong Fail(const std::string &message) {
        std::lock_guard<std::mutex> lock(gFilesMutex);
        gLastOpenError = message;
        return 0;
    }

    std::string DescribeResponse(Roblox::FileResponse response) {
        switch (response) {
        case Roblox::FileResponse::InvalidHeader: return "This is not a Roblox place or model file.";
        case Roblox::FileResponse::CouldNotParse: return "The file could not be parsed.";
        case Roblox::FileResponse::InvalidVersion: return "The file uses an unsupported format version.";
        case Roblox::FileResponse::VersionTooLow: return "The file's format version is too old.";
        default: return "The file could not be opened.";
        }
    }

    std::string FormatNumber(double v) {
        std::string s = std::format("{:.3f}", v);
        while (s.find('.') != std::string::npos && (s.back() == '0' || s.back() == '.'))
            s.pop_back();
        return s == "-0" ? "0" : s;
    }

    std::string FormatVector3(const Roblox::DataTypes::Vector3 &v) {
        return FormatNumber(v.X) + ", " + FormatNumber(v.Y) + ", " + FormatNumber(v.Z);
    }

    std::string HexColor(int r, int g, int b) {
        return std::format("#{:02X}{:02X}{:02X}", r, g, b);
    }

    int ToByte(float channel) {
        return std::clamp(static_cast<int>(std::lround(channel * 255.0f)), 0, 255);
    }

    bool LooksBinary(const std::string &s) {
        return std::any_of(s.begin(), s.end(), [](unsigned char c) {
            return c < 0x20 && c != '\t' && c != '\r' && c != '\n';
        });
    }

    std::optional<std::string> ScriptSource(const Roblox::Property &prop) {
        if (const auto *ps = prop.CastValue<Roblox::DataTypes::ProtectedString>()) return ps->ToString();
        if (const auto *s = prop.CastValue<std::string>()) return *s;
        return std::nullopt;
    }

    RenderedValue RenderBrickColor(int32_t number) {
        if (const auto *info = Roblox::BrickColors::FindByNumber(number)) {
            Roblox::DataTypes::Color3 c = info->Color();
            return { std::string(info->Name), HexColor(ToByte(c.R), ToByte(c.G), ToByte(c.B)) };
        }
        return { std::to_string(number) };
    }

    RenderedValue Render(const std::string &className, const std::string &propName, const Roblox::Property &prop) {
#ifdef NOOBWARRIOR_HAVE_GENERATED_ROBLOX_API
        if (const auto *u = prop.CastValue<uint32_t>()) {
            const Roblox::PropertyDescriptor *descriptor = Roblox::FindProperty(className, propName);
            if (descriptor != nullptr && descriptor->Category == "Enum") {
                if (const Roblox::EnumInfo *info = Roblox::FindEnumInfo(descriptor->Type)) {
                    for (const Roblox::EnumItemInfo &item : info->Items)
                        if (item.Value == static_cast<int32_t>(*u)) return { std::string(item.Name) };
                }
                return { std::to_string(*u) };
            }
        }
#endif
        if (propName == "Source") {
            if (std::optional<std::string> source = ScriptSource(prop)) {
                std::string firstLine = source->substr(0, source->find('\n'));
                if (firstLine.size() > 40) firstLine = firstLine.substr(0, 40);
                return { firstLine.empty() ? std::string() : firstLine + "…" };
            }
        }
        if (const auto *b = prop.CastValue<bool>()) return { *b ? "true" : "false", std::nullopt, *b };
        if (const auto *i = prop.CastValue<int32_t>()) {
            if (propName == "BrickColor") return RenderBrickColor(*i);
            return { std::to_string(*i) };
        }
        if (const auto *u = prop.CastValue<uint32_t>()) return { std::to_string(*u) };
        if (const auto *l = prop.CastValue<int64_t>()) return { std::to_string(*l) };
        if (const auto *f = prop.CastValue<float>()) return { FormatNumber(*f) };
        if (const auto *d = prop.CastValue<double>()) return { FormatNumber(*d) };
        if (const auto *s = prop.CastValue<std::string>())
            return { LooksBinary(*s) ? std::format("<{} bytes>", s->size()) : *s };
        if (const auto *v3 = prop.CastValue<Roblox::DataTypes::Vector3>()) return { FormatVector3(*v3) };
        if (const auto *v2 = prop.CastValue<Roblox::DataTypes::Vector2>())
            return { FormatNumber(v2->X) + ", " + FormatNumber(v2->Y) };
        if (const auto *c3 = prop.CastValue<Roblox::DataTypes::Color3>()) {
            int r = ToByte(c3->R), g = ToByte(c3->G), b = ToByte(c3->B);
            return { std::format("[{}, {}, {}]", r, g, b), HexColor(r, g, b) };
        }
        if (const auto *c8 = prop.CastValue<Roblox::DataTypes::Color3uint8>())
            return { std::format("[{}, {}, {}]", c8->R, c8->G, c8->B), HexColor(c8->R, c8->G, c8->B) };
        if (const auto *bc = prop.CastValue<Roblox::DataTypes::BrickColor>()) return RenderBrickColor(bc->Number);
        if (const auto *cf = prop.CastValue<Roblox::DataTypes::CFrame>())
            return { FormatVector3(Roblox::DataTypes::Vector3(cf->Components[0], cf->Components[1], cf->Components[2])) };
        if (const auto *ud = prop.CastValue<Roblox::DataTypes::UDim>())
            return { std::format("{}, {}", FormatNumber(ud->Scale), ud->Offset) };
        if (const auto *ud2 = prop.CastValue<Roblox::DataTypes::UDim2>())
            return { std::format("{{{}, {}}}, {{{}, {}}}", FormatNumber(ud2->X.Scale), ud2->X.Offset,
                                 FormatNumber(ud2->Y.Scale), ud2->Y.Offset) };
        if (const auto *ps = prop.CastValue<Roblox::DataTypes::ProtectedString>())
            return { std::format("<ProtectedString ({} bytes)>", ps->RawBuffer.size()) };
        if (const auto *uid = prop.CastValue<Roblox::DataTypes::UniqueId>()) return { uid->ToString() };
        if (const auto *ss = prop.CastValue<Roblox::DataTypes::SharedString>())
            return { std::format("<SharedString ({} bytes)>", ss->Value.size()) };
        if (const auto *cid = prop.CastValue<Roblox::DataTypes::ContentId>()) return { cid->Uri };
        if (const auto *content = prop.CastValue<Roblox::DataTypes::Content>()) {
            if (content->SourceType == Roblox::DataTypes::ContentSourceType::Uri) return { content->Uri };
            if (content->SourceType == Roblox::DataTypes::ContentSourceType::None) return { "Content.none" };
            return { "<Content (object)>" };
        }
        if (const auto *ref = prop.CastValue<Roblox::Instance *>()) return { *ref != nullptr ? (*ref)->Name : std::string() };
        if (!prop.XmlToken.empty()) return { "<" + prop.XmlToken + ">" };
        return { std::format("<type {}>", static_cast<int>(prop.Type)) };
    }

    std::string DisplayNameOf(const std::string &serializedName) {
        static const std::unordered_map<std::string, std::string> kAliases = {
            { "Color3uint8", "Color" }, { "size", "Size" }, { "shape", "Shape" },
            { "Health_XML", "Health" }, { "MaterialVariantSerialized", "MaterialVariant" },
        };
        auto it = kAliases.find(serializedName);
        return it == kAliases.end() ? serializedName : it->second;
    }

    template<typename Fn>
    auto WithFile(jlong handle, auto fallback, Fn &&fn) -> decltype(fallback) {
        std::shared_ptr<OpenRobloxFile> entry = Find(handle);
        if (!entry) return fallback;
        std::lock_guard<std::mutex> lock(entry->Mutex);
        if (!entry->File) return fallback;
        try {
            return fn(*entry);
        } catch (const std::exception &e) {
            __android_log_print(ANDROID_LOG_ERROR, "noobwarrior", "Roblox file bridge call failed: %s", e.what());
            return fallback;
        }
    }
}

extern "C" {
JNIEXPORT jlong JNICALL
Java_org_noobwarrior_sdk_RobloxFileNative_openBytes(JNIEnv *env, jobject, jbyteArray jBytes) {
    std::vector<unsigned char> bytes(static_cast<size_t>(env->GetArrayLength(jBytes)));
    env->GetByteArrayRegion(jBytes, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<jbyte *>(bytes.data()));
    std::unique_ptr<Roblox::RobloxFile> file;
    Roblox::FileResponse response = Roblox::RobloxFile::Open(file, bytes);
    if (response != Roblox::FileResponse::Success || !file) return Fail(DescribeResponse(response));
    return Register(std::move(file));
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_RobloxFileNative_lastOpenError(JNIEnv *env, jobject) {
    std::lock_guard<std::mutex> lock(gFilesMutex);
    return Jni::ToJString(env, gLastOpenError);
}

JNIEXPORT void JNICALL
Java_org_noobwarrior_sdk_RobloxFileNative_close(JNIEnv *, jobject, jlong handle) {
    std::shared_ptr<OpenRobloxFile> entry;
    {
        std::lock_guard<std::mutex> lock(gFilesMutex);
        auto it = gFiles.find(handle);
        if (it == gFiles.end()) return;
        entry = std::move(it->second);
        gFiles.erase(it);
    }
    std::lock_guard<std::mutex> lock(entry->Mutex);
    entry->Keys.clear();
    entry->Instances.clear();
    entry->File.reset();
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_RobloxFileNative_children(JNIEnv *env, jobject, jlong handle, jlong key) {
    std::string result = WithFile(handle, std::string("[]"), [key](OpenRobloxFile &entry) {
        Roblox::Instance *parent = entry.Find(key);
        if (parent == nullptr) return std::string("[]");
        json children = json::array();
        for (Roblox::Instance *child : parent->GetChildren()) {
            children.push_back({
                { "Key", entry.KeyOf(child) },
                { "ClassName", child->ClassName },
                { "Name", child->Name },
                { "ChildCount", child->GetChildren().size() },
                { "IsService", child->IsService },
                { "HasSource", child->GetProperty("Source") != nullptr },
            });
        }
        return children.dump(-1, ' ', false, json::error_handler_t::replace);
    });
    return Jni::ToJString(env, result);
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_RobloxFileNative_properties(JNIEnv *env, jobject, jlong handle, jlong key) {
    std::string result = WithFile(handle, std::string("[]"), [key](OpenRobloxFile &entry) {
        Roblox::Instance *instance = entry.Find(key);
        if (instance == nullptr) return std::string("[]");
        json properties = json::array();
        for (const auto &[serializedName, prop] : instance->GetProperties()) {
            RenderedValue value = Render(instance->ClassName, serializedName, prop);
            json row = {
                { "Name", DisplayNameOf(serializedName) },
                { "Text", value.Text },
            };
            if (value.Swatch) row["Swatch"] = *value.Swatch;
            if (value.Bool) row["Bool"] = *value.Bool;
            properties.push_back(std::move(row));
        }
        return properties.dump(-1, ' ', false, json::error_handler_t::replace);
    });
    return Jni::ToJString(env, result);
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_RobloxFileNative_source(JNIEnv *env, jobject, jlong handle, jlong key) {
    std::optional<std::string> source = WithFile(handle, std::optional<std::string>(), [key](OpenRobloxFile &entry) {
        Roblox::Instance *instance = entry.Find(key);
        if (instance == nullptr) return std::optional<std::string>();
        const Roblox::Property *prop = instance->GetProperty("Source");
        return prop == nullptr ? std::optional<std::string>() : ScriptSource(*prop);
    });
    return source ? Jni::ToJString(env, *source) : nullptr;
}
} // extern "C"
