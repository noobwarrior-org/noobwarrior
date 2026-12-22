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
// File: PluginManifest.cpp
// Description: Parses, serializes, and manipulates noobWarrior plugin manifest.luau files and VFS helpers.
#include "PluginManifest.h"
#include "Application.h"

#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Lua/LuaState.h>
#include <NoobWarrior/FileSystem/ArchiveDbFileSystem.h>
#include <NoobWarrior/PluginManifestCheck.h>

#include <sol/sol.hpp>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string_view>

using namespace NoobWarrior;

namespace {
std::string EscapeLuaString(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '"':  out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:   out.push_back(static_cast<char>(c)); break;
        }
    }
    out.push_back('"');
    return out;
}

std::vector<std::string> ReadStringArray(const sol::object &obj) {
    std::vector<std::string> result;
    if (!obj.valid() || obj.get_type() != sol::type::table)
        return result;
    sol::table tbl = obj.as<sol::table>();
    const std::size_t n = tbl.size();
    for (std::size_t i = 1; i <= n; ++i) {
        sol::optional<std::string> val = tbl.get<sol::optional<std::string>>(i);
        if (val.has_value() && !val->empty())
            result.push_back(*val);
    }
    return result;
}

void WriteStringArrayInline(std::ostringstream &ss, const std::vector<std::string> &items) {
    if (items.empty()) {
        ss << "{}";
        return;
    }
    ss << "{ ";
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) ss << ", ";
        ss << EscapeLuaString(items[i]);
    }
    ss << " }";
}

std::string StringArrayToLua(const std::vector<std::string> &items) {
    std::ostringstream ss;
    WriteStringArrayInline(ss, items);
    return ss.str();
}

std::string SerializeItem(const PluginManifest::DeclaredDatabase &db, const std::string &indent) {
    return "{\n" +
        indent + "    url = " + EscapeLuaString(db.Url) + ",\n" +
        indent + "    required = " + (db.Required ? "true" : "false") + ",\n" +
        indent + "    writable = " + (db.Writable ? "true" : "false") + ",\n" +
        indent + "}";
}

std::string SerializeItem(const PluginManifest::DataModelMount &dm, const std::string &indent) {
    return "{\n" +
        indent + "    dir = " + EscapeLuaString(dm.Dir) + ",\n" +
        indent + "    side = " + EscapeLuaString(dm.Side.empty() ? "Server" : dm.Side) + ",\n" +
        indent + "    predicate = function(data)\n" +
        indent + "        return true\n" +
        indent + "    end,\n" +
        indent + "}";
}

std::string SerializeItem(const std::string &text, const std::string &) {
    return EscapeLuaString(text);
}

struct LuaToken {
    enum class Kind { Name, String, Number, Symbol };
    Kind Type;
    std::size_t Begin;
    std::size_t End;
};

class ManifestPatcher {
public:
    struct Table {
        std::size_t Open;
        std::size_t Close;
    };

    struct Entry {
        std::string Key;
        std::size_t First;
        std::size_t ValueFirst;
        std::size_t Last;
        std::optional<std::size_t> Separator;
    };

    explicit ManifestPatcher(const std::string &source) : mSource(source) {}

    std::optional<Table> FindReturnedTable() {
        if (!Tokenize())
            return std::nullopt;
        for (std::size_t i = mTokens.size(); i-- > 1;) {
            if (Text(i - 1) != "return" || Text(i) != "{")
                continue;
            std::optional<std::size_t> close = FindClose(i);
            if (!close)
                return std::nullopt;
            const std::size_t trailing = mTokens.size() - 1 - *close;
            if (trailing == 0 || (trailing == 1 && Text(*close + 1) == ";"))
                return Table { i, *close };
        }
        return std::nullopt;
    }

    std::optional<Table> TableValue(const Entry &entry) const {
        if (Text(entry.ValueFirst) != "{")
            return std::nullopt;
        std::optional<std::size_t> close = FindClose(entry.ValueFirst);
        if (!close || *close != entry.Last)
            return std::nullopt;
        return Table { entry.ValueFirst, *close };
    }

    std::vector<Entry> Entries(const Table &table) const {
        std::vector<Entry> entries;
        std::size_t start = table.Open + 1;
        int brackets = 0;
        int blocks = 0;
        for (std::size_t i = start; i <= table.Close; ++i) {
            const std::string_view text = Text(i);
            const bool atEnd = i == table.Close;
            if (atEnd || (brackets == 0 && blocks == 0 && (text == "," || text == ";"))) {
                if (i > start)
                    entries.push_back(MakeEntry(start, i - 1, atEnd ? std::nullopt : std::optional<std::size_t>(i)));
                start = i + 1;
                continue;
            }
            if (text == "{" || text == "(" || text == "[")
                ++brackets;
            else if (text == "}" || text == ")" || text == "]")
                --brackets;
            else if (text == "function" || text == "if" || text == "do" || text == "repeat")
                ++blocks;
            else if (text == "end" || text == "until")
                --blocks;
        }
        return entries;
    }

    std::optional<Entry> Find(const Table &table, const std::string &key) const {
        std::optional<Entry> found;
        for (Entry &entry : Entries(table)) {
            if (entry.Key == key)
                found = std::move(entry);
        }
        return found;
    }

    void Set(const Table &table, const std::string &key, const std::string &value) {
        if (std::optional<Entry> entry = Find(table, key))
            mEdits.push_back({ mTokens[entry->ValueFirst].Begin, mTokens[entry->Last].End, value });
        else
            Append(table, { key + " = " + value });
    }

    void Remove(const Table &table, const std::string &key) {
        std::optional<Entry> entry = Find(table, key);
        if (!entry)
            return;
        std::size_t begin = mTokens[entry->First].Begin;
        std::size_t end = mTokens[entry->Separator.value_or(entry->Last)].End;
        const std::size_t lineStart = LineStart(begin);
        std::size_t lineEnd = end;
        while (lineEnd < mSource.size() && (mSource[lineEnd] == ' ' || mSource[lineEnd] == '\t' || mSource[lineEnd] == '\r'))
            ++lineEnd;
        if (IsBlank(lineStart, begin) && lineEnd < mSource.size() && mSource[lineEnd] == '\n') {
            begin = lineStart;
            end = lineEnd + 1;
        }
        mEdits.push_back({ begin, end, "" });
    }

    std::string ChildIndent(const Table &table) const {
        const std::vector<Entry> entries = Entries(table);
        const std::size_t position = mTokens[entries.empty() ? table.Close : entries.front().First].Begin;
        const std::size_t lineStart = LineStart(position);
        std::size_t indentEnd = lineStart;
        while (indentEnd < position && (mSource[indentEnd] == ' ' || mSource[indentEnd] == '\t'))
            ++indentEnd;
        std::string indent = mSource.substr(lineStart, indentEnd - lineStart);
        if (entries.empty() || indentEnd != position)
            indent += "    ";
        return indent;
    }

    void Append(const Table &table, const std::vector<std::string> &items) {
        if (items.empty())
            return;
        const std::vector<Entry> entries = Entries(table);
        const std::size_t close = mTokens[table.Close].Begin;
        const std::size_t lineStart = LineStart(close);
        if (!entries.empty() && !entries.back().Separator) {
            const std::size_t end = mTokens[entries.back().Last].End;
            const bool pending = std::any_of(mEdits.begin(), mEdits.end(), [&](const Edit &edit) {
                return edit.Begin == end && edit.End == end && edit.Text == ",";
            });
            if (!pending)
                mEdits.push_back({ end, end, "," });
        }

        std::string text;
        if (IsBlank(lineStart, close) && lineStart > mTokens[table.Open].Begin) {
            const std::string indent = ChildIndent(table);
            for (const std::string &item : items)
                text += indent + item + ",\n";
            mEdits.push_back({ lineStart, lineStart, text });
            return;
        }
        for (const std::string &item : items)
            text += (text.empty() ? "" : ", ") + item;
        if (!std::isspace(static_cast<unsigned char>(mSource[close - 1])))
            text = " " + text;
        mEdits.push_back({ close, close, text + " " });
    }

    std::string Apply() const {
        std::vector<Edit> edits = mEdits;
        std::stable_sort(edits.begin(), edits.end(), [](const Edit &a, const Edit &b) { return a.Begin < b.Begin; });
        std::string out;
        std::size_t cursor = 0;
        for (const Edit &edit : edits) {
            if (edit.Begin < cursor)
                continue;
            out.append(mSource, cursor, edit.Begin - cursor);
            out += edit.Text;
            cursor = edit.End;
        }
        out.append(mSource, cursor, std::string::npos);
        return out;
    }

private:
    struct Edit {
        std::size_t Begin;
        std::size_t End;
        std::string Text;
    };

    std::string_view Text(std::size_t index) const {
        const LuaToken &token = mTokens[index];
        if (token.Type == LuaToken::Kind::String)
            return {};
        return std::string_view(mSource).substr(token.Begin, token.End - token.Begin);
    }

    std::size_t LineStart(std::size_t position) const {
        while (position > 0 && mSource[position - 1] != '\n')
            --position;
        return position;
    }

    bool IsBlank(std::size_t begin, std::size_t end) const {
        return std::all_of(mSource.begin() + begin, mSource.begin() + end, [](char c) { return c == ' ' || c == '\t'; });
    }

    std::optional<std::size_t> FindClose(std::size_t open) const {
        int depth = 0;
        for (std::size_t i = open; i < mTokens.size(); ++i) {
            const std::string_view text = Text(i);
            if (text == "{" || text == "(" || text == "[")
                ++depth;
            else if ((text == "}" || text == ")" || text == "]") && --depth == 0)
                return i;
        }
        return std::nullopt;
    }

    Entry MakeEntry(std::size_t first, std::size_t last, std::optional<std::size_t> separator) const {
        Entry entry { {}, first, first, last, separator };
        if (first + 2 <= last && mTokens[first].Type == LuaToken::Kind::Name && Text(first + 1) == "=") {
            entry.Key = std::string(Text(first));
            entry.ValueFirst = first + 2;
        } else if (first + 4 <= last && Text(first) == "[" && mTokens[first + 1].Type == LuaToken::Kind::String &&
                   Text(first + 2) == "]" && Text(first + 3) == "=") {
            const LuaToken &key = mTokens[first + 1];
            entry.Key = mSource.substr(key.Begin + 1, key.End - key.Begin - 2);
            entry.ValueFirst = first + 4;
        }
        return entry;
    }

    std::optional<std::size_t> SkipLongBracket(std::size_t position) const {
        std::size_t cursor = position + 1;
        while (cursor < mSource.size() && mSource[cursor] == '=')
            ++cursor;
        if (cursor >= mSource.size() || mSource[cursor] != '[')
            return std::nullopt;
        const std::string closing = "]" + std::string(cursor - position - 1, '=') + "]";
        const std::size_t end = mSource.find(closing, cursor + 1);
        return end == std::string::npos ? mSource.size() + 1 : end + closing.size();
    }

    bool Tokenize() {
        mTokens.clear();
        std::size_t i = 0;
        while (i < mSource.size()) {
            const unsigned char c = static_cast<unsigned char>(mSource[i]);
            if (std::isspace(c)) {
                ++i;
                continue;
            }
            if (mSource.compare(i, 2, "--") == 0) {
                std::optional<std::size_t> end;
                if (i + 2 < mSource.size() && mSource[i + 2] == '[')
                    end = SkipLongBracket(i + 2);
                if (end) {
                    if (*end > mSource.size())
                        return false;
                    i = *end;
                } else {
                    while (i < mSource.size() && mSource[i] != '\n')
                        ++i;
                }
                continue;
            }
            const std::size_t begin = i;
            if (c == '"' || c == '\'') {
                ++i;
                while (i < mSource.size() && static_cast<unsigned char>(mSource[i]) != c)
                    i += mSource[i] == '\\' ? 2 : 1;
                if (i >= mSource.size())
                    return false;
                mTokens.push_back({ LuaToken::Kind::String, begin, ++i });
                continue;
            }
            if (c == '[') {
                if (std::optional<std::size_t> end = SkipLongBracket(i)) {
                    if (*end > mSource.size())
                        return false;
                    i = *end;
                    mTokens.push_back({ LuaToken::Kind::String, begin, i });
                    continue;
                }
            }
            if (std::isalnum(c) || c == '_' || c >= 0x80) {
                const bool number = std::isdigit(c);
                while (i < mSource.size()) {
                    const unsigned char n = static_cast<unsigned char>(mSource[i]);
                    if (!std::isalnum(n) && n != '_' && n < 0x80 && !(number && n == '.'))
                        break;
                    ++i;
                }
                mTokens.push_back({ number ? LuaToken::Kind::Number : LuaToken::Kind::Name, begin, i });
                continue;
            }
            const std::string_view pair = std::string_view(mSource).substr(i, 2);
            i += (pair == "==" || pair == "~=" || pair == "<=" || pair == ">=") ? 2 : 1;
            mTokens.push_back({ LuaToken::Kind::Symbol, begin, i });
        }
        return true;
    }

    const std::string mSource;
    std::vector<LuaToken> mTokens;
    std::vector<Edit> mEdits;
};

template <typename T>
bool PatchList(ManifestPatcher &patcher, const ManifestPatcher::Table &table, const std::string &key,
               const std::vector<T> &before, const std::vector<T> &after) {
    if (before == after)
        return true;

    const std::optional<ManifestPatcher::Entry> entry = patcher.Find(table, key);
    const std::optional<ManifestPatcher::Table> list = entry ? patcher.TableValue(*entry) : std::nullopt;
    const bool appendOnly = after.size() > before.size() && std::equal(before.begin(), before.end(), after.begin());
    if (list && appendOnly && patcher.Entries(*list).size() == before.size()) {
        const std::string indent = patcher.ChildIndent(*list);
        std::vector<std::string> items;
        for (std::size_t i = before.size(); i < after.size(); ++i)
            items.push_back(SerializeItem(after[i], indent));
        patcher.Append(*list, items);
        return true;
    }

    if constexpr (std::is_same_v<T, std::string>) {
        patcher.Set(table, key, StringArrayToLua(after));
        return true;
    } else {
        if (!before.empty())
            return false;
        const std::string indent = patcher.ChildIndent(table);
        std::string value = "{\n";
        for (const T &item : after)
            value += indent + "    " + SerializeItem(item, indent + "    ") + ",\n";
        patcher.Set(table, key, value + indent + "}");
        return true;
    }
}
}

std::string PluginManifest::QuoteLuaString(const std::string &text) {
    return EscapeLuaString(text);
}

std::string PluginManifest::ScriptNameFromIdentifier(const std::string &identifier) {
    std::string name = identifier.substr(0, identifier.find('@'));
    std::string lower;
    for (char &c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u >= 0x80 || (!std::isalnum(u) && c != '_' && c != '.' && c != '-'))
            c = '_';
        lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (name.empty())
        return "plugin";
    return lower == "init" ? name + "_plugin" : name;
}

std::optional<std::string> PluginManifest::PatchSource(const std::string &source, const PluginManifest &before, const PluginManifest &after) {
    ManifestPatcher patcher(source);
    const std::optional<ManifestPatcher::Table> root = patcher.FindReturnedTable();
    if (!root || before.Styles != after.Styles)
        return std::nullopt;

    const auto patchText = [&](const std::string &key, const std::string &oldValue, const std::string &newValue) {
        if (oldValue != newValue)
            patcher.Set(*root, key, EscapeLuaString(newValue));
    };
    patchText("identifier", before.Identifier, after.Identifier);
    patchText("title", before.Title, after.Title);
    patchText("version", before.Version, after.Version);
    patchText("description", before.Description, after.Description);
    if (after.Icon.empty() && !before.Icon.empty())
        patcher.Remove(*root, "icon");
    else
        patchText("icon", before.Icon, after.Icon);

    bool ok = PatchList(patcher, *root, "authors", before.Authors, after.Authors) &&
        PatchList(patcher, *root, "autorun", before.Autorun, after.Autorun) &&
        PatchList(patcher, *root, "databases", before.Databases, after.Databases) &&
        PatchList(patcher, *root, "datamodel", before.DataModels, after.DataModels) &&
        PatchList(patcher, *root, "permissions", before.Permissions, after.Permissions);

    if (before.EngineAutorunClient != after.EngineAutorunClient ||
        before.EngineAutorunServer != after.EngineAutorunServer ||
        before.EngineAutorunShared != after.EngineAutorunShared) {
        const std::optional<ManifestPatcher::Entry> entry = patcher.Find(*root, "engine_autorun");
        if (entry) {
            const std::optional<ManifestPatcher::Table> engine = patcher.TableValue(*entry);
            ok = ok && engine &&
                PatchList(patcher, *engine, "client", before.EngineAutorunClient, after.EngineAutorunClient) &&
                PatchList(patcher, *engine, "server", before.EngineAutorunServer, after.EngineAutorunServer) &&
                PatchList(patcher, *engine, "shared", before.EngineAutorunShared, after.EngineAutorunShared);
        } else {
            const std::string indent = patcher.ChildIndent(*root);
            std::string value = "{\n";
            if (!after.EngineAutorunClient.empty())
                value += indent + "    client = " + StringArrayToLua(after.EngineAutorunClient) + ",\n";
            if (!after.EngineAutorunServer.empty())
                value += indent + "    server = " + StringArrayToLua(after.EngineAutorunServer) + ",\n";
            if (!after.EngineAutorunShared.empty())
                value += indent + "    shared = " + StringArrayToLua(after.EngineAutorunShared) + ",\n";
            patcher.Set(*root, "engine_autorun", value + indent + "}");
        }
    }
    if (!ok)
        return std::nullopt;

    std::string patched = patcher.Apply();
    const std::optional<PluginManifest> reparsed = ParseFromLua(patched);
    if (!reparsed || *reparsed != after)
        return std::nullopt;
    return patched;
}

std::filesystem::path PluginManifest::ResolveProjectPath(const std::filesystem::path &path) {
    std::string name = path.filename().string();
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::error_code ec;
    if ((name != "manifest.luau" && name != "manifest.lua") || !std::filesystem::is_regular_file(path, ec))
        return path;
    const std::filesystem::path absolute = std::filesystem::absolute(path, ec);
    return ec ? path : absolute.parent_path();
}

std::string PluginManifest::FindManifestPath(VirtualFileSystem *vfs) {
    if (vfs != nullptr) {
        if (vfs->EntryExists("/manifest.luau"))
            return "/manifest.luau";
        if (vfs->EntryExists("/manifest.lua"))
            return "/manifest.lua";
    }
    return "/manifest.luau";
}

bool PluginManifest::ReadVfsFile(VirtualFileSystem *vfs, const std::string &path, std::vector<unsigned char> *out) {
    if (vfs == nullptr || out == nullptr)
        return false;
    out->clear();

    if (auto *archive = dynamic_cast<ArchiveDbFileSystem*>(vfs))
        return archive->ReadFile(path, out) == VirtualFileSystem::Response::Success;

    FSEntryHandle handle = vfs->OpenHandle(path);
    if (handle == 0)
        return false;
    std::vector<unsigned char> chunk;
    while (true) {
        chunk.clear();
        bool more = vfs->ReadHandleChunk(handle, &chunk, 16384);
        if (!chunk.empty())
            out->insert(out->end(), chunk.begin(), chunk.end());
        if (!more)
            break;
    }
    vfs->CloseHandle(handle);
    return true;
}

namespace {
bool CopyVfsDirectory(VirtualFileSystem *src, VirtualFileSystem *dst, const std::string &dirPath, const std::string &rootPrefix) {
    const std::string current = ArchiveDbFileSystem::NormalizePath(dirPath);
    for (const FSEntryInfo &entry : src->GetEntriesInDirectory(dirPath)) {
        const std::string full = ArchiveDbFileSystem::NormalizePath(entry.Path);
        if (!entry.Exists || full == current)
            continue;
        if (!full.starts_with(rootPrefix))
            return false;
        const std::string relative = "/" + full.substr(rootPrefix.size());
        if (entry.Type == FSEntryInfo::Type::Directory) {
            if (dst->CreateDirectories(relative) != VirtualFileSystem::Response::Success)
                return false;
            if (!CopyVfsDirectory(src, dst, entry.Path, rootPrefix))
                return false;
        } else {
            std::vector<unsigned char> data;
            if (!PluginManifest::ReadVfsFile(src, entry.Path, &data))
                return false;
            if (dst->WriteFile(relative, data) != VirtualFileSystem::Response::Success)
                return false;
        }
    }
    return true;
}
}

bool PluginManifest::CopyVfsTree(VirtualFileSystem *src, VirtualFileSystem *dst, const std::string &dirPath) {
    if (src == nullptr || dst == nullptr)
        return false;
    const std::string root = ArchiveDbFileSystem::NormalizePath(dirPath);
    return CopyVfsDirectory(src, dst, dirPath, root.empty() ? "" : root + "/");
}

std::optional<PluginManifest> PluginManifest::LoadFromVfs(VirtualFileSystem *vfs, std::string *errorOut) {
    if (vfs == nullptr) {
        if (errorOut) *errorOut = "Virtual file system is null.";
        return std::nullopt;
    }
    std::string path = FindManifestPath(vfs);
    if (!vfs->EntryExists(path)) {
        if (errorOut) *errorOut = "No manifest.luau or manifest.lua found at plugin root.";
        return std::nullopt;
    }
    std::vector<unsigned char> data;
    if (!ReadVfsFile(vfs, path, &data)) {
        if (errorOut) *errorOut = "Could not read manifest file.";
        return std::nullopt;
    }
    std::string source(reinterpret_cast<const char*>(data.data()), data.size());
    return ParseFromLua(source, errorOut);
}

std::optional<PluginManifest> PluginManifest::ParseFromLua(const std::string &source, std::string *errorOut) {
    LuaState *lua = gApp != nullptr && gApp->GetCore() != nullptr ? gApp->GetCore()->GetLuaState() : nullptr;
    if (lua == nullptr || !lua->Opened()) {
        if (errorOut) *errorOut = "Lua state is not available.";
        return std::nullopt;
    }

    sol::environment env(*lua, sol::create);
    sol::protected_function_result res = lua->safe_script(source, env, sol::script_pass_on_error);
    if (!res.valid()) {
        sol::error err = res;
        if (errorOut) *errorOut = err.what();
        return std::nullopt;
    }
    if (res.get_type() != sol::type::table) {
        if (errorOut) *errorOut = "Manifest script did not return a table.";
        return std::nullopt;
    }

    sol::table tbl = res.get<sol::table>();
    PluginManifest m;
    m.Identifier = tbl.get_or<std::string>("identifier", "");
    m.Title = tbl.get_or<std::string>("title", "");
    m.Version = tbl.get_or<std::string>("version", "v1.0");
    m.Description = tbl.get_or<std::string>("description", "");
    m.Icon = tbl.get_or<std::string>("icon", "");
    m.Authors = ReadStringArray(tbl["authors"]);
    m.Autorun = ReadStringArray(tbl["autorun"]);
    m.Permissions = ReadStringArray(tbl["permissions"]);

    if (sol::object ea = tbl["engine_autorun"]; ea.valid() && ea.get_type() == sol::type::table) {
        sol::table eaTbl = ea.as<sol::table>();
        m.EngineAutorunClient = ReadStringArray(eaTbl["client"]);
        m.EngineAutorunServer = ReadStringArray(eaTbl["server"]);
        m.EngineAutorunShared = ReadStringArray(eaTbl["shared"]);
    }

    if (sol::object dbs = tbl["databases"]; dbs.valid() && dbs.get_type() == sol::type::table) {
        sol::table dbsTbl = dbs.as<sol::table>();
        for (std::size_t i = 1; i <= dbsTbl.size(); ++i) {
            sol::object item = dbsTbl[i];
            if (!item.valid() || item.get_type() != sol::type::table)
                continue;
            sol::table entry = item.as<sol::table>();
            DeclaredDatabase db;
            db.Url = entry.get_or<std::string>("url", "");
            db.Required = entry.get<sol::optional<bool>>("required").value_or(false);
            db.Writable = entry.get<sol::optional<bool>>("writable").value_or(false);
            if (!db.Url.empty())
                m.Databases.push_back(std::move(db));
        }
    }

    if (sol::object dms = tbl["datamodel"]; dms.valid() && dms.get_type() == sol::type::table) {
        sol::table dmsTbl = dms.as<sol::table>();
        for (std::size_t i = 1; i <= dmsTbl.size(); ++i) {
            sol::object item = dmsTbl[i];
            if (!item.valid() || item.get_type() != sol::type::table)
                continue;
            sol::table entry = item.as<sol::table>();
            DataModelMount dm;
            dm.Dir = entry.get_or<std::string>("dir", "");
            dm.Side = entry.get_or<std::string>("side", "Server");
            sol::object pred = entry["predicate"];
            dm.HasPredicate = pred.valid() && pred.get_type() == sol::type::function;
            if (!dm.Dir.empty())
                m.DataModels.push_back(std::move(dm));
        }
    }

    if (sol::object styles = tbl["styles"]; styles.valid() && styles.get_type() == sol::type::table) {
        sol::table stylesTbl = styles.as<sol::table>();
        for (std::size_t i = 1; i <= stylesTbl.size(); ++i) {
            sol::object item = stylesTbl[i];
            if (!item.valid() || item.get_type() != sol::type::table)
                continue;
            sol::table entry = item.as<sol::table>();
            StyleEntry st;
            st.Id = entry.get_or<std::string>("id", "");
            st.Title = entry.get_or<std::string>("title", "");
            st.File = entry.get_or<std::string>("file", "");
            if (!st.File.empty() || !st.Id.empty())
                m.Styles.push_back(std::move(st));
        }
    }

    return m;
}

std::string PluginManifest::SerializeToLua(const PluginManifest &m) {
    std::ostringstream ss;
    ss << "return {\n";
    ss << "    identifier = " << EscapeLuaString(m.Identifier) << ",\n";
    ss << "    title = " << EscapeLuaString(m.Title) << ",\n";
    ss << "    version = " << EscapeLuaString(m.Version.empty() ? "v1.0" : m.Version) << ",\n";
    ss << "    description = " << EscapeLuaString(m.Description) << ",\n";
    ss << "    api_version = " << kPluginApiVersion << ",\n";
    if (!m.Icon.empty())
        ss << "    icon = " << EscapeLuaString(m.Icon) << ",\n";
    ss << "    authors = ";
    WriteStringArrayInline(ss, m.Authors);
    ss << ",\n";

    if (!m.Autorun.empty()) {
        ss << "\n    autorun = ";
        WriteStringArrayInline(ss, m.Autorun);
        ss << ",\n";
    }

    if (!m.EngineAutorunClient.empty() || !m.EngineAutorunServer.empty() || !m.EngineAutorunShared.empty()) {
        ss << "\n    engine_autorun = {\n";
        if (!m.EngineAutorunClient.empty()) {
            ss << "        client = ";
            WriteStringArrayInline(ss, m.EngineAutorunClient);
            ss << ",\n";
        }
        if (!m.EngineAutorunServer.empty()) {
            ss << "        server = ";
            WriteStringArrayInline(ss, m.EngineAutorunServer);
            ss << ",\n";
        }
        if (!m.EngineAutorunShared.empty()) {
            ss << "        shared = ";
            WriteStringArrayInline(ss, m.EngineAutorunShared);
            ss << ",\n";
        }
        ss << "    },\n";
    }

    if (!m.Databases.empty()) {
        ss << "\n    databases = {\n";
        for (const DeclaredDatabase &db : m.Databases)
            ss << "        " << SerializeItem(db, "        ") << ",\n";
        ss << "    },\n";
    }

    if (!m.DataModels.empty()) {
        ss << "\n    datamodel = {\n";
        for (const DataModelMount &dm : m.DataModels)
            ss << "        " << SerializeItem(dm, "        ") << ",\n";
        ss << "    },\n";
    }

    if (!m.Styles.empty()) {
        ss << "\n    styles = {\n";
        for (const StyleEntry &st : m.Styles) {
            ss << "        {\n";
            if (!st.Id.empty())
                ss << "            id = " << EscapeLuaString(st.Id) << ",\n";
            if (!st.Title.empty())
                ss << "            title = " << EscapeLuaString(st.Title) << ",\n";
            if (!st.File.empty())
                ss << "            file = " << EscapeLuaString(st.File) << ",\n";
            ss << "        },\n";
        }
        ss << "    },\n";
    }

    ss << "\n    permissions = ";
    WriteStringArrayInline(ss, m.Permissions);
    ss << ",\n";
    ss << "}\n";
    return ss.str();
}
