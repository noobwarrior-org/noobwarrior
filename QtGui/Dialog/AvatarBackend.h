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
// File: AvatarBackend.h
// Started by: Hattozo
// Started on: 7/3/2026
// Description: Backend interface for avatar editor
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace NoobWarrior {
class Core;

// A self-contained "fetch this asset's thumbnail bytes" callable. It captures everything it needs by value
// (e.g. a remote URL + session) so a background thread can call it safely without touching the backend or
// the dialog, which decouples it from their lifetimes. originDomain routes a federated item's preview to the
// master that owns it (empty = the browsed server's own item).
using ThumbnailFetcher = std::function<std::vector<unsigned char>(int64_t assetId, const std::string& originDomain)>;

struct AvatarData {
    std::map<std::string, std::string> Colors;
    std::map<std::string, double> Scales;
    std::string AvatarType { "R6" };
    std::map<std::string, int64_t> Slots;
    std::vector<int64_t> Accessories;
    // Worn accessory id to its asset type, as reported by the backend. Lets the editor classify a remote
    // account's accessories without having the assets locally (0/absent means resolve it locally instead).
    std::map<int64_t, int> AccessoryTypes;
};

struct AvatarCatalogItem {
    int64_t Id { 0 };
    std::string Name;
    int AssetType { 0 };
    std::string OriginDomain; // federated origin master (empty = the browsed server's own / non-federated item)
    std::string Db;           // the database the item lives in (shown in the picker)
};

struct AvatarCatalogPage {
    std::vector<AvatarCatalogItem> Items;
    int Page { 0 };
    int PageCount { 1 };
    std::string SelfDomain; // the browsed server's own master domain; items with a different OriginDomain are peers
};

class AvatarBackend {
public:
    virtual ~AvatarBackend() = default;
    virtual bool Load(AvatarData& out) = 0;
    virtual bool Save(const AvatarData& data) = 0;
    virtual AvatarCatalogPage Catalog(int assetType, const std::string& search, int page) = 0;
    // Returns a lifetime-independent callable that fetches an asset's preview image bytes (PNG/JPEG/GIF),
    // used to fill in a catalog item the client has no local copy of. Empty for backends that don't fetch
    // remotely (the local player renders straight from its databases).
    virtual ThumbnailFetcher MakeThumbnailFetcher() = 0;
    virtual std::string Describe() = 0;
    // True when Catalog lists only the account's own inventory rather than everything available.
    virtual bool IsWardrobe() const { return false; }
};

struct AvatarSlotDef { std::string RegKey; int AssetType; };
const std::vector<AvatarSlotDef>& AvatarSlots();
const std::vector<std::string>& AvatarColorParts();
const std::vector<std::string>& AvatarScaleKeys();
bool IsAvatarAccessoryType(int assetType);

class LocalRegistryBackend : public AvatarBackend {
public:
    explicit LocalRegistryBackend(Core* core);
    bool Load(AvatarData& out) override;
    bool Save(const AvatarData& data) override;
    AvatarCatalogPage Catalog(int assetType, const std::string& search, int page) override;
    ThumbnailFetcher MakeThumbnailFetcher() override;
    std::string Describe() override;
private:
    Core* mCore;
};

class RemoteAccountBackend : public AvatarBackend {
public:
    RemoteAccountBackend(std::string baseUrl, std::string session, std::string label);
    bool Load(AvatarData& out) override;
    bool Save(const AvatarData& data) override;
    AvatarCatalogPage Catalog(int assetType, const std::string& search, int page) override;
    ThumbnailFetcher MakeThumbnailFetcher() override;
    std::string Describe() override;
    bool IsWardrobe() const override { return true; }
private:
    std::string mBaseUrl;
    std::string mSession;
    std::string mLabel;
};
}
