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
// File: AssetSource.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Where the renderer gets asset bytes from, and a per-render cache of what it decoded.
//              The renderer itself never touches a database: whoever drives it supplies a source,
//              which is how rendering can run off the event loop while SQLite stays on it.
#pragma once
#include <NoobWarrior/Render/Image.h>
#include <NoobWarrior/Render/Mesh.h>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace NoobWarrior::Roblox {
class RobloxFile;
}

namespace NoobWarrior::Render {
using Bytes = std::vector<unsigned char>;

class AssetSource {
public:
    virtual ~AssetSource() = default;
    // The latest version of an asset, decompressed. nullopt when nothing has it.
    virtual std::optional<Bytes> FetchAsset(int64_t id) = 0;
    // rbxasset:// content, a path relative to an engine's content folder. A path starting with
    // "PlatformContent/" is relative to the engine folder itself (that is where studs.dds lives).
    virtual std::optional<Bytes> FetchEngineContent(const std::string &path) { return std::nullopt; }
    virtual void PrefetchAssets(const std::vector<int64_t> &) {}
    virtual MeshPtr GetCachedMesh(const std::string &) { return nullptr; }
    virtual void PutCachedMesh(const std::string &, const MeshPtr &) {}
    virtual ImagePtr GetCachedImage(const std::string &) { return nullptr; }
    virtual void PutCachedImage(const std::string &, const ImagePtr &) {}
    virtual std::shared_ptr<Roblox::RobloxFile> GetCachedModel(int64_t) { return nullptr; }
    virtual void PutCachedModel(int64_t, const std::shared_ptr<Roblox::RobloxFile> &) {}
};

// Answers from an in-memory map. Handy for tests and for content handed over whole.
class MapAssetSource : public AssetSource {
public:
    std::map<int64_t, Bytes> Assets;
    std::map<std::string, Bytes> EngineContent;

    std::optional<Bytes> FetchAsset(int64_t id) override;
    std::optional<Bytes> FetchEngineContent(const std::string &path) override;
};

struct ContentRef {
    enum class Kind { None, Asset, Engine };
    Kind Type {Kind::None};
    int64_t Id {};
    std::string Path;
};

// rbxassetid://1, http://www.roblox.com/asset/?id=1, assetdelivery URLs, bare numbers and
// rbxasset://textures/face.png.
ContentRef ParseContentUrl(const std::string &url);

// Fetches and decodes each piece of content once per render. Not thread-safe.
class ResourceCache {
public:
    explicit ResourceCache(AssetSource &source) : mSource(source) {}

    std::optional<Bytes> Fetch(const std::string &url);
    std::optional<Bytes> FetchAsset(int64_t id);
    void PrefetchAssets(const std::vector<int64_t> &ids);
    MeshPtr GetMesh(const std::string &url);
    // Follows a Decal, Shirt, Pants or ShirtGraphic asset to the image it shows, since people
    // paste those ids where an image id belongs.
    ImagePtr GetImage(const std::string &url);
    std::shared_ptr<Roblox::RobloxFile> GetModel(int64_t id);
    // One 128x512 section (2 x 8 studs) of the surface atlas: 0 studs, 1 weld/glue, 2 inlet,
    // 3 universal. From the engine's studs.dds when there is one, else drawn here.
    ImagePtr GetSurfaceTexture(int section);
    ImagePtr GetSurfaceNormal(int section);
    ImagePtr GetPlasticDetailNormal();

    // Content that could not be loaded, for diagnostics.
    std::vector<std::string> Missing;

private:
    AssetSource &mSource;
    std::map<std::string, std::optional<Bytes>> mBytes;
    std::map<std::string, MeshPtr> mMeshes;
    std::map<std::string, ImagePtr> mImages;
    std::map<int64_t, std::shared_ptr<Roblox::RobloxFile>> mModels;
    std::array<ImagePtr, 4> mSurfaces;
    bool mSurfacesLoaded {false};
    std::array<ImagePtr, 4> mSurfaceNormals;
    bool mSurfaceNormalsLoaded {false};
    std::optional<ImagePtr> mPlasticDetail;

    ImagePtr GetImage(const std::string &url, int depth);
};
}
