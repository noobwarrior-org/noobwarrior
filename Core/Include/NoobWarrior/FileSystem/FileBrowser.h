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
// File: FileBrowser.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: The file operations behind the control panel's File System section. Paths are
//              "/"-separated and relative to a root folder, and nothing can reach outside that root,
//              whether through "..", a drive letter or a link that points elsewhere.
#pragma once
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace NoobWarrior {
class Core;
namespace FileBrowser {

enum class Root {
    Data,   // the user data folder, which can be changed
    Install // the install folder, which can only be read
};

enum class Error {
    None,
    BadRoot,
    BadPath,
    BadName,
    NotFound,
    NotAFolder,
    AlreadyExists,
    ReadOnly,
    IntoItself,
    TooBig,
    Failed
};

std::string Describe(Error error);
std::optional<Root> ParseRoot(std::string_view name);
bool IsReadOnly(Root root);
std::filesystem::path GetRootPath(Core *core, Root root);

// The real path for a path inside a root, or nullopt if it would land outside it. The path doesn't
// have to exist.
std::optional<std::filesystem::path> Resolve(Core *core, Root root, std::string_view relative);
// Joins a folder path and a name the way paths here are written: "a/b" + "c" = "a/b/c".
std::string Join(std::string_view folder, std::string_view name);
// Whether a new file or folder may be called this. It rules out what Windows refuses too, so a
// folder copied between machines keeps working.
bool IsValidName(std::string_view name);

struct Entry {
    std::string Name;
    std::string Path; // relative to the root
    bool Folder { false };
    uint64_t Size { 0 };
    int64_t Modified { 0 }; // Unix time
    bool HasSubfolders { false };
};

Error List(Core *core, Root root, std::string_view folder, std::vector<Entry> &out);
Error Stat(Core *core, Root root, std::string_view path, Entry &out);
// Names in or under the folder that contain the query, ignoring case. Stops after limit matches.
Error Search(Core *core, Root root, std::string_view folder, std::string_view query, size_t limit,
             std::vector<Entry> &out);

struct FolderSize {
    uint64_t Bytes { 0 };
    uint64_t Files { 0 };
    uint64_t Folders { 0 };
    bool Partial { false }; // gave up counting past kMaxCounted entries
};
static constexpr uint64_t kMaxCounted = 200000;
Error Measure(Core *core, Root root, std::string_view path, FolderSize &out);

Error CreateFolder(Core *core, Root root, std::string_view folder, std::string_view name);
Error Rename(Core *core, Root root, std::string_view path, std::string_view newName);
Error Delete(Core *core, Root root, const std::vector<std::string> &paths);
// Copying something into the folder it's already in names the copy "name - Copy", like Explorer.
Error Copy(Core *core, Root fromRoot, const std::vector<std::string> &paths, Root toRoot, std::string_view folder);
Error Move(Core *core, Root root, const std::vector<std::string> &paths, std::string_view folder);
Error Write(Core *core, Root root, std::string_view folder, std::string_view name, std::string_view data,
            bool overwrite);
// Appends a chunk to a file inside folder. When truncate is true, creates or truncates the file first.
Error Append(Core *core, Root root, std::string_view folder, std::string_view name, std::string_view data,
             bool truncate);
// Reads at most maxBytes (clamped to 64 KiB) from the start of a regular file.
Error ReadHead(Core *core, Root root, std::string_view path, size_t maxBytes, std::string &out);
// Atomically moves and renames a single regular file into destFolder/destName.
Error MoveItem(Core *core, Root root, std::string_view sourcePath, std::string_view destFolder,
               std::string_view destName, bool overwrite);

// Zips files and folders into a temporary file under <userdata>/cache/zips and returns its path
// inside the data root. The task scheduler's "Clear temporary files" task deletes old ones.
Error Zip(Core *core, Root root, const std::vector<std::string> &paths, std::string &zipPath);
// Deletes zips that have been in <userdata>/cache/zips longer than maxAge, and says how many.
int ClearOldZips(Core *core, std::chrono::seconds maxAge);

}
}
