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
// File: FileBrowser.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: The file operations behind the control panel's File System section.
#include <NoobWarrior/FileSystem/FileBrowser.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>

#include <zip.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <chrono>
#include <fstream>

namespace fs = std::filesystem;
using namespace NoobWarrior;
using namespace NoobWarrior::FileBrowser;

namespace {
std::string ToUtf8(const fs::path &path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

fs::path FromUtf8(std::string_view text) {
    return fs::path(std::u8string(text.begin(), text.end()));
}

int64_t ToUnixTime(fs::file_time_type time) {
    using namespace std::chrono;
    const auto system = time_point_cast<system_clock::duration>(time - fs::file_time_type::clock::now() + system_clock::now());
    return duration_cast<seconds>(system.time_since_epoch()).count();
}

std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// Symlinks, and on Windows junctions too. libc++ reports a junction as an ordinary folder, so
// remove_all and recursive iteration go straight through it into whatever it points at, which can be
// outside the root. Everything that walks a tree here stops at these instead.
bool IsLink(const fs::path &path) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES)
        return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#endif
    std::error_code ec;
    return fs::is_symlink(fs::symlink_status(path, ec));
}

// Removes a link itself rather than what it points at.
void RemoveLink(const fs::path &path, std::error_code &ec) {
#ifdef _WIN32
    if (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_DIRECTORY) {
        if (!RemoveDirectoryW(path.c_str()))
            ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        return;
    }
#endif
    fs::remove(path, ec);
}

void SafeRemoveAll(const fs::path &path, std::error_code &ec) {
    if (IsLink(path)) {
        RemoveLink(path, ec);
        return;
    }
    std::error_code statusEc;
    if (fs::is_directory(path, statusEc)) {
        std::vector<fs::path> children;
        for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec))
            children.push_back(it->path());
        if (ec)
            return;
        for (const fs::path &child : children) {
            SafeRemoveAll(child, ec);
            if (ec)
                return;
        }
    }
    fs::remove(path, ec);
}

// Copies a tree, leaving links out, so a copy can't pull in files from outside the root.
void SafeCopy(const fs::path &source, const fs::path &target, std::error_code &ec) {
    if (IsLink(source))
        return;
    std::error_code statusEc;
    if (!fs::is_directory(source, statusEc)) {
        fs::copy_file(source, target, ec);
        return;
    }
    fs::create_directory(target, ec);
    if (ec)
        return;
    for (fs::directory_iterator it(source, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        SafeCopy(it->path(), target / it->path().filename(), ec);
        if (ec)
            return;
    }
}

// Whether path is base or somewhere under it. Both must already be canonical.
bool IsInside(const fs::path &path, const fs::path &base) {
    const fs::path relative = path.lexically_relative(base);
    return !relative.empty() && *relative.begin() != "..";
}

fs::path CanonicalRoot(Core *core, Root root) {
    std::error_code ec;
    fs::path base = fs::weakly_canonical(GetRootPath(core, root), ec);
    return ec ? fs::path() : base;
}

// The path inside the root that a real path is at, written with "/".
std::string RelativeTo(const fs::path &path, const fs::path &base) {
    const fs::path relative = path.lexically_relative(base);
    if (relative.empty() || relative == ".")
        return "";
    return ToUtf8(relative.generic_u8string());
}

bool HasSubfolders(const fs::path &folder) {
    std::error_code ec;
    int looked = 0;
    for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (it->is_directory(ec))
            return true;
        if (++looked > 500)
            return false;
    }
    return false;
}

Entry MakeEntry(const fs::directory_entry &item, const fs::path &base) {
    std::error_code ec;
    Entry entry;
    entry.Name = ToUtf8(item.path().filename());
    entry.Path = RelativeTo(item.path(), base);
    entry.Folder = item.is_directory(ec);
    if (!entry.Folder)
        entry.Size = item.file_size(ec);
    if (ec)
        entry.Size = 0;
    const fs::file_time_type modified = item.last_write_time(ec);
    entry.Modified = ec ? 0 : ToUnixTime(modified);
    return entry;
}

// "name - Copy.ext", then "name - Copy (2).ext" and so on, like Explorer.
fs::path FreeCopyName(const fs::path &folder, const fs::path &name, bool isFolder) {
    const std::string stem = ToUtf8(isFolder ? name : name.stem());
    const std::string extension = isFolder ? "" : ToUtf8(name.extension());
    std::error_code ec;
    for (int i = 1; i < 10000; i++) {
        const std::string candidate = stem + " - Copy" + (i == 1 ? "" : " (" + std::to_string(i) + ")") + extension;
        fs::path target = folder / FromUtf8(candidate);
        if (!fs::exists(target, ec))
            return target;
    }
    return {};
}


bool AddToZip(zip_t *archive, const fs::path &path, const std::string &nameInZip, uint64_t &added) {
    std::error_code ec;
    if (IsLink(path))
        return true;
    if (++added > kMaxCounted)
        return false;
    if (fs::is_directory(path, ec)) {
        if (zip_dir_add(archive, nameInZip.c_str(), ZIP_FL_ENC_UTF_8) < 0)
            return false;
        for (fs::directory_iterator it(path, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
             it.increment(ec)) {
            if (!AddToZip(archive, it->path(), nameInZip + "/" + ToUtf8(it->path().filename()), added))
                return false;
        }
        return true;
    }
    zip_source_t *source = zip_source_file(archive, ToUtf8(path).c_str(), 0, ZIP_LENGTH_TO_END);
    if (source == nullptr)
        return false;
    if (zip_file_add(archive, nameInZip.c_str(), source, ZIP_FL_ENC_UTF_8 | ZIP_FL_OVERWRITE) < 0) {
        zip_source_free(source);
        return false;
    }
    return true;
}
}

std::string FileBrowser::Describe(Error error) {
    switch (error) {
    case Error::None: return "";
    case Error::BadRoot: return "That folder isn't one the file browser can open.";
    case Error::BadPath: return "That path is outside the folders the file browser can reach.";
    case Error::BadName: return "That name can't be used. Names can't be empty, end in a space or dot, or contain \\ / : * ? \" < > |.";
    case Error::NotFound: return "It doesn't exist any more. Try refreshing.";
    case Error::NotAFolder: return "That isn't a folder.";
    case Error::AlreadyExists: return "Something with that name is already there.";
    case Error::ReadOnly: return "The install folder can't be changed.";
    case Error::IntoItself: return "A folder can't go inside itself.";
    case Error::TooBig: return "There are too many files to do that in one go.";
    case Error::Failed:
    default: return "It didn't work. The file may be in use, or noobWarrior isn't allowed to change it.";
    }
}

std::optional<Root> FileBrowser::ParseRoot(std::string_view name) {
    if (name == "data")
        return Root::Data;
    if (name == "install")
        return Root::Install;
    return std::nullopt;
}

bool FileBrowser::IsReadOnly(Root root) {
    return root == Root::Install;
}

fs::path FileBrowser::GetRootPath(Core *core, Root root) {
    return root == Root::Install ? core->GetInstallDataDir() : core->GetUserDataDir();
}

std::string FileBrowser::Join(std::string_view folder, std::string_view name) {
    if (folder.empty())
        return std::string(name);
    std::string out(folder);
    if (out.back() != '/')
        out += '/';
    out += name;
    return out;
}

bool FileBrowser::IsValidName(std::string_view name) {
    if (name.empty() || name.size() > 255 || name == "." || name == "..")
        return false;
    if (name.back() == ' ' || name.back() == '.')
        return false;
    for (unsigned char c : name)
        if (c < 0x20 || std::string_view("\\/:*?\"<>|").find(static_cast<char>(c)) != std::string_view::npos)
            return false;
    return true;
}

std::optional<fs::path> FileBrowser::Resolve(Core *core, Root root, std::string_view relative) {
    const fs::path base = CanonicalRoot(core, root);
    if (base.empty())
        return std::nullopt;
    fs::path result = base;
    size_t start = 0;
    while (start <= relative.size()) {
        size_t end = relative.find('/', start);
        if (end == std::string_view::npos)
            end = relative.size();
        const std::string_view segment = relative.substr(start, end - start);
        start = end + 1;
        if (segment.empty() || segment == ".")
            continue;
        // ".." would climb out, and on Windows ":" starts a drive or an alternate data stream.
        if (segment == ".." || segment.find_first_of("\\:") != std::string_view::npos)
            return std::nullopt;
        result /= FromUtf8(segment);
    }
    // Canonical, so a link or junction pointing somewhere else is caught too.
    std::error_code ec;
    fs::path canonical = fs::weakly_canonical(result, ec);
    if (ec || !IsInside(canonical, base))
        return std::nullopt;
    return canonical;
}

Error FileBrowser::List(Core *core, Root root, std::string_view folder, std::vector<Entry> &out) {
    const std::optional<fs::path> path = Resolve(core, root, folder);
    if (!path.has_value())
        return Error::BadPath;
    std::error_code ec;
    if (!fs::exists(*path, ec))
        return Error::NotFound;
    if (!fs::is_directory(*path, ec))
        return Error::NotAFolder;
    const fs::path base = CanonicalRoot(core, root);
    for (fs::directory_iterator it(*path, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        Entry entry = MakeEntry(*it, base);
        entry.Path = Join(folder, entry.Name);
        if (entry.Folder)
            entry.HasSubfolders = HasSubfolders(it->path());
        out.push_back(std::move(entry));
    }
    return ec ? Error::Failed : Error::None;
}

Error FileBrowser::Stat(Core *core, Root root, std::string_view path, Entry &out) {
    const std::optional<fs::path> real = Resolve(core, root, path);
    if (!real.has_value())
        return Error::BadPath;
    std::error_code ec;
    fs::directory_entry item(*real, ec);
    if (ec || !item.exists(ec))
        return Error::NotFound;
    out = MakeEntry(item, CanonicalRoot(core, root));
    out.Path = std::string(path);
    return Error::None;
}

Error FileBrowser::Search(Core *core, Root root, std::string_view folder, std::string_view query, size_t limit,
                          std::vector<Entry> &out) {
    const std::optional<fs::path> path = Resolve(core, root, folder);
    if (!path.has_value())
        return Error::BadPath;
    std::error_code ec;
    if (!fs::is_directory(*path, ec))
        return Error::NotAFolder;
    const std::string needle = Lower(query);
    const fs::path base = CanonicalRoot(core, root);
    uint64_t visited = 0;
    for (fs::recursive_directory_iterator it(*path, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end && out.size() < limit && visited < kMaxCounted; it.increment(ec), visited++) {
        if (IsLink(it->path()))
            it.disable_recursion_pending();
        if (Lower(ToUtf8(it->path().filename())).find(needle) == std::string::npos)
            continue;
        out.push_back(MakeEntry(*it, base));
    }
    return Error::None;
}

Error FileBrowser::Measure(Core *core, Root root, std::string_view path, FolderSize &out) {
    const std::optional<fs::path> real = Resolve(core, root, path);
    if (!real.has_value())
        return Error::BadPath;
    std::error_code ec;
    if (!fs::exists(*real, ec))
        return Error::NotFound;
    if (!fs::is_directory(*real, ec)) {
        out.Bytes = fs::file_size(*real, ec);
        out.Files = 1;
        return Error::None;
    }
    for (fs::recursive_directory_iterator it(*real, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (IsLink(it->path()))
            it.disable_recursion_pending();
        if (out.Files + out.Folders >= kMaxCounted) {
            out.Partial = true;
            break;
        }
        std::error_code itemEc;
        if (it->is_directory(itemEc)) {
            out.Folders++;
        } else {
            out.Files++;
            out.Bytes += it->file_size(itemEc);
        }
    }
    return Error::None;
}

Error FileBrowser::CreateFolder(Core *core, Root root, std::string_view folder, std::string_view name) {
    if (IsReadOnly(root))
        return Error::ReadOnly;
    if (!IsValidName(name))
        return Error::BadName;
    const std::optional<fs::path> parent = Resolve(core, root, folder);
    if (!parent.has_value())
        return Error::BadPath;
    std::error_code ec;
    if (!fs::is_directory(*parent, ec))
        return Error::NotAFolder;
    const fs::path target = *parent / FromUtf8(name);
    if (fs::exists(target, ec))
        return Error::AlreadyExists;
    return fs::create_directory(target, ec) && !ec ? Error::None : Error::Failed;
}

Error FileBrowser::Rename(Core *core, Root root, std::string_view path, std::string_view newName) {
    if (IsReadOnly(root))
        return Error::ReadOnly;
    if (!IsValidName(newName))
        return Error::BadName;
    const std::optional<fs::path> source = Resolve(core, root, path);
    if (!source.has_value() || *source == CanonicalRoot(core, root))
        return Error::BadPath;
    std::error_code ec;
    if (!fs::exists(*source, ec))
        return Error::NotFound;
    const fs::path target = source->parent_path() / FromUtf8(newName);
    // Changing only the case of a name finds the same file on Windows, which is fine.
    if (fs::exists(target, ec) && !fs::equivalent(*source, target, ec))
        return Error::AlreadyExists;
    fs::rename(*source, target, ec);
    return ec ? Error::Failed : Error::None;
}

Error FileBrowser::Delete(Core *core, Root root, const std::vector<std::string> &paths) {
    if (IsReadOnly(root))
        return Error::ReadOnly;
    const fs::path base = CanonicalRoot(core, root);
    std::vector<fs::path> targets;
    for (const std::string &path : paths) {
        const std::optional<fs::path> real = Resolve(core, root, path);
        if (!real.has_value() || *real == base)
            return Error::BadPath;
        targets.push_back(*real);
    }
    Error result = Error::None;
    for (const fs::path &target : targets) {
        std::error_code ec;
        if (!fs::exists(target, ec))
            continue;
        SafeRemoveAll(target, ec);
        if (ec)
            result = Error::Failed;
    }
    return result;
}

Error FileBrowser::Copy(Core *core, Root fromRoot, const std::vector<std::string> &paths, Root toRoot,
                        std::string_view folder) {
    if (IsReadOnly(toRoot))
        return Error::ReadOnly;
    const std::optional<fs::path> destination = Resolve(core, toRoot, folder);
    if (!destination.has_value())
        return Error::BadPath;
    std::error_code ec;
    if (!fs::is_directory(*destination, ec))
        return Error::NotAFolder;

    for (const std::string &path : paths) {
        const std::optional<fs::path> source = Resolve(core, fromRoot, path);
        if (!source.has_value() || *source == CanonicalRoot(core, fromRoot))
            return Error::BadPath;
        if (!fs::exists(*source, ec))
            return Error::NotFound;
        const bool isFolder = fs::is_directory(*source, ec);
        if (isFolder && IsInside(*destination, *source))
            return Error::IntoItself;
        fs::path target = *destination / source->filename();
        if (fs::exists(target, ec)) {
            target = FreeCopyName(*destination, source->filename(), isFolder);
            if (target.empty())
                return Error::AlreadyExists;
        }
        SafeCopy(*source, target, ec);
        if (ec)
            return Error::Failed;
    }
    return Error::None;
}

Error FileBrowser::Move(Core *core, Root root, const std::vector<std::string> &paths, std::string_view folder) {
    if (IsReadOnly(root))
        return Error::ReadOnly;
    const std::optional<fs::path> destination = Resolve(core, root, folder);
    if (!destination.has_value())
        return Error::BadPath;
    std::error_code ec;
    if (!fs::is_directory(*destination, ec))
        return Error::NotAFolder;

    for (const std::string &path : paths) {
        const std::optional<fs::path> source = Resolve(core, root, path);
        if (!source.has_value() || *source == CanonicalRoot(core, root))
            return Error::BadPath;
        if (!fs::exists(*source, ec))
            return Error::NotFound;
        if (source->parent_path() == *destination)
            continue;
        if (fs::is_directory(*source, ec) && IsInside(*destination, *source))
            return Error::IntoItself;
        const fs::path target = *destination / source->filename();
        if (fs::exists(target, ec))
            return Error::AlreadyExists;
        fs::rename(*source, target, ec);
        if (ec)
            return Error::Failed;
    }
    return Error::None;
}

Error FileBrowser::Write(Core *core, Root root, std::string_view folder, std::string_view name, std::string_view data,
                         bool overwrite) {
    if (IsReadOnly(root))
        return Error::ReadOnly;
    if (!IsValidName(name))
        return Error::BadName;
    const std::optional<fs::path> parent = Resolve(core, root, folder);
    if (!parent.has_value())
        return Error::BadPath;
    std::error_code ec;
    if (!fs::is_directory(*parent, ec))
        return Error::NotAFolder;
    const fs::path target = *parent / FromUtf8(name);
    if (fs::is_directory(target, ec))
        return Error::AlreadyExists;
    if (fs::exists(target, ec) && !overwrite)
        return Error::AlreadyExists;
    std::ofstream file(target, std::ios::binary | std::ios::trunc);
    if (!file)
        return Error::Failed;
    file.write(data.data(), static_cast<std::streamsize>(data.size()));
    return file.good() ? Error::None : Error::Failed;
}

Error FileBrowser::Append(Core *core, Root root, std::string_view folder, std::string_view name, std::string_view data,
                          bool truncate) {
    if (IsReadOnly(root))
        return Error::ReadOnly;
    if (!IsValidName(name))
        return Error::BadName;
    const std::optional<fs::path> parent = Resolve(core, root, folder);
    if (!parent.has_value())
        return Error::BadPath;
    std::error_code ec;
    if (!fs::is_directory(*parent, ec))
        return Error::NotAFolder;
    const fs::path target = *parent / FromUtf8(name);
    if (fs::is_symlink(target, ec) || fs::is_directory(target, ec))
        return Error::BadPath;
    if (!truncate && !fs::is_regular_file(target, ec))
        return Error::NotFound;
    const std::ios::openmode mode = std::ios::binary | (truncate ? std::ios::trunc : std::ios::app);
    std::ofstream file(target, mode);
    if (!file)
        return Error::Failed;
    if (!data.empty())
        file.write(data.data(), static_cast<std::streamsize>(data.size()));
    return file.good() ? Error::None : Error::Failed;
}

Error FileBrowser::ReadHead(Core *core, Root root, std::string_view path, size_t maxBytes, std::string &out) {
    const std::optional<fs::path> real = Resolve(core, root, path);
    if (!real.has_value())
        return Error::BadPath;
    std::error_code ec;
    if (!fs::is_regular_file(*real, ec))
        return Error::NotFound;
    std::ifstream file(*real, std::ios::binary);
    if (!file)
        return Error::Failed;
    const size_t limit = std::min<size_t>(maxBytes, 65536);
    out.resize(limit);
    file.read(out.data(), static_cast<std::streamsize>(limit));
    out.resize(static_cast<size_t>(file.gcount()));
    return file.bad() ? Error::Failed : Error::None;
}

Error FileBrowser::MoveItem(Core *core, Root root, std::string_view sourcePath, std::string_view destFolder,
                            std::string_view destName, bool overwrite) {
    if (IsReadOnly(root))
        return Error::ReadOnly;
    if (!IsValidName(destName))
        return Error::BadName;
    const std::optional<fs::path> source = Resolve(core, root, sourcePath);
    const std::optional<fs::path> parent = Resolve(core, root, destFolder);
    if (!source.has_value() || !parent.has_value())
        return Error::BadPath;
    std::error_code ec;
    if (!fs::is_regular_file(*source, ec))
        return Error::NotFound;
    if (!fs::is_directory(*parent, ec))
        return Error::NotAFolder;
    const fs::path target = *parent / FromUtf8(destName);
    if (fs::is_directory(target, ec))
        return Error::AlreadyExists;
    if (fs::exists(target, ec) && !overwrite)
        return Error::AlreadyExists;
    fs::rename(*source, target, ec);
    return ec ? Error::Failed : Error::None;
}

Error FileBrowser::Zip(Core *core, Root root, const std::vector<std::string> &paths, std::string &zipPath) {
    if (paths.empty())
        return Error::NotFound;
    std::vector<fs::path> sources;
    for (const std::string &path : paths) {
        const std::optional<fs::path> real = Resolve(core, root, path);
        std::error_code ec;
        if (!real.has_value())
            return Error::BadPath;
        if (!fs::exists(*real, ec))
            return Error::NotFound;
        sources.push_back(*real);
    }

    const std::string relativeFolder = "cache/zips";
    const fs::path folder = core->GetUserDataDir() / NW_PATH_CACHE / "zips";
    std::error_code ec;
    fs::create_directories(folder, ec);
    const std::string fileName = AuthUtil::RandomHex(8) + ".zip";
    const fs::path target = folder / fileName;

    int zipError = 0;
    zip_t *archive = zip_open(ToUtf8(target).c_str(), ZIP_CREATE | ZIP_TRUNCATE, &zipError);
    if (archive == nullptr)
        return Error::Failed;
    uint64_t added = 0;
    for (const fs::path &source : sources) {
        if (!AddToZip(archive, source, ToUtf8(source.filename()), added)) {
            zip_discard(archive);
            fs::remove(target, ec);
            return added > kMaxCounted ? Error::TooBig : Error::Failed;
        }
    }
    if (zip_close(archive) != 0) {
        zip_discard(archive);
        fs::remove(target, ec);
        return Error::Failed;
    }
    zipPath = relativeFolder + "/" + fileName;
    return Error::None;
}

int FileBrowser::ClearOldZips(Core *core, std::chrono::seconds maxAge) {
    const fs::path folder = core->GetUserDataDir() / NW_PATH_CACHE / "zips";
    const auto cutoff = fs::file_time_type::clock::now() - maxAge;
    int removed = 0;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code itemEc;
        if (it->is_regular_file(itemEc) && it->last_write_time(itemEc) < cutoff && fs::remove(it->path(), itemEc))
            removed++;
    }
    return removed;
}
