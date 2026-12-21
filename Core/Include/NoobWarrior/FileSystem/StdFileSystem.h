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
// File: StdFileSystem.h
// Started by: Hattozo
// Started on: 12/5/2025
// Description:
#pragma once
#include "VirtualFileSystem.h"

#include <filesystem>
#include <string>
#include <memory>
#include <optional>
#include <unordered_map>

namespace NoobWarrior {
class StdFileSystem : public VirtualFileSystem {
public:
    StdFileSystem(const std::filesystem::path &root);
    ~StdFileSystem() override;

    std::unique_ptr<VirtualFileSystem> MakeUnique() const override;
    
    FSEntryInfo GetEntryFromPath(const std::string &path) override;
    std::vector<FSEntryInfo> GetEntriesInDirectory(const std::string &path) override;

    FSEntryHandle OpenHandle(const std::string &path) override;
    Response CloseHandle(FSEntryHandle handle) override;
    bool IsHandleEOF(FSEntryHandle handle) override;

    bool ReadHandleChunk(FSEntryHandle handle, std::vector<unsigned char> *buf, unsigned int size) override;
    bool ReadHandleLine(FSEntryHandle handle, std::string *buf) override;

    bool EntryExists(const std::string &path) override;
    Response DeleteEntry(const std::string &path) override;

    Response WriteFile(const std::string &path, const std::vector<unsigned char> &data) override;
    Response CreateDirectories(const std::string &path) override;
    Response RenameEntry(const std::string &oldPath, const std::string &newPath) override;
    bool IsWritable() const override { return mFailCode == 0; }
protected:
    std::filesystem::path ConstructRealPath(std::string submittedPath);
    std::string GetRelativePath(const std::filesystem::path &fullPath) const;
    std::optional<std::filesystem::path> ResolveEntryInsideRoot(const std::string &submittedPath) const;
    std::filesystem::path mRoot;
    std::unordered_map<int, std::shared_ptr<std::fstream>> mHandles;
};
}