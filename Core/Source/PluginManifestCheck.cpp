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
// File: PluginManifestCheck.cpp
// Started by: Hattozo
// Started on: 12/21/2026
// Description: Checks a plugin's manifest and scripts, and reports problems with file and line
#include <NoobWarrior/PluginManifestCheck.h>
#include <NoobWarrior/Permission.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <format>
#include <initializer_list>
#include <optional>
#include <string_view>

using namespace NoobWarrior;

namespace {
using Severity = PluginProblem::Severity;

struct SourceToken {
    std::string Text;
    int Line;
    bool IsString;
};

std::vector<SourceToken> Tokenize(const std::string &source) {
    std::vector<SourceToken> tokens;
    int line = 1;
    std::size_t i = 0;
    const auto longBracketEnd = [&](std::size_t open) -> std::optional<std::pair<std::size_t, std::size_t>> {
        std::size_t cursor = open + 1;
        while (cursor < source.size() && source[cursor] == '=')
            cursor++;
        if (cursor >= source.size() || source[cursor] != '[')
            return std::nullopt;
        const std::string closing = "]" + std::string(cursor - open - 1, '=') + "]";
        const std::size_t end = source.find(closing, cursor + 1);
        if (end == std::string::npos)
            return std::pair { source.size(), source.size() };
        return std::pair { end, end + closing.size() };
    };
    const auto advance = [&](std::size_t to) {
        line += static_cast<int>(std::count(source.begin() + i, source.begin() + to, '\n'));
        i = to;
    };

    while (i < source.size()) {
        const unsigned char c = source[i];
        if (std::isspace(c)) {
            advance(i + 1);
        } else if (source.compare(i, 2, "--") == 0) {
            if (i + 2 < source.size() && source[i + 2] == '[') {
                if (auto end = longBracketEnd(i + 2)) {
                    advance(end->second);
                    continue;
                }
            }
            advance(std::min(source.find('\n', i), source.size()));
        } else if (c == '"' || c == '\'') {
            std::size_t end = i + 1;
            while (end < source.size() && source[end] != static_cast<char>(c) && source[end] != '\n')
                end += source[end] == '\\' ? 2 : 1;
            end = std::min(end, source.size());
            tokens.push_back({ source.substr(i + 1, end - i - 1), line, true });
            advance(std::min(end + 1, source.size()));
        } else if (auto end = c == '[' ? longBracketEnd(i) : std::nullopt) {
            tokens.push_back({ source.substr(i, end->first - i), line, true });
            advance(end->second);
        } else if (std::isalnum(c) || c == '_') {
            std::size_t end = i;
            while (end < source.size() && (std::isalnum(static_cast<unsigned char>(source[end])) || source[end] == '_'))
                end++;
            tokens.push_back({ source.substr(i, end - i), line, false });
            i = end;
        } else {
            tokens.push_back({ std::string(1, static_cast<char>(c)), line, false });
            i++;
        }
    }
    return tokens;
}

std::size_t EditDistance(std::string_view a, std::string_view b) {
    std::vector<std::size_t> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); j++)
        row[j] = j;
    for (std::size_t i = 1; i <= a.size(); i++) {
        std::size_t diagonal = row[0];
        row[0] = i;
        for (std::size_t j = 1; j <= b.size(); j++) {
            const std::size_t above = row[j];
            row[j] = std::min({ row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1) });
            diagonal = above;
        }
    }
    return row[b.size()];
}

std::string TrimSlashes(std::string path) {
    std::ranges::replace(path, '\\', '/');
    while (path.starts_with("./"))
        path.erase(0, 2);
    while (path.starts_with('/'))
        path.erase(0, 1);
    while (path.ends_with('/'))
        path.pop_back();
    return path;
}

bool IsPresent(const sol::object &value) {
    return value.valid() && value.get_type() != sol::type::lua_nil && value.get_type() != sol::type::none;
}

// Splits Luau's "file:line: message", for a chunk that was loaded as "=file".
PluginProblem ProblemFromLuaError(const std::string &file, std::string_view text) {
    PluginProblem problem { Severity::Error, file, 0, std::string(text) };
    if (!text.starts_with(file + ":"))
        return problem;
    text.remove_prefix(file.size() + 1);
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), problem.Line);
    if (error == std::errc() && end != text.data() + text.size() && *end == ':') {
        text.remove_prefix(end - text.data() + 1);
        while (text.starts_with(' '))
            text.remove_prefix(1);
        problem.Message = std::string(text.substr(0, text.find('\n')));
    }
    return problem;
}

class ManifestChecker {
public:
    ManifestChecker(const std::string &source, std::string fileName, VirtualFileSystem *vfs) :
        mTokens(Tokenize(source)), mFileName(std::move(fileName)), mVfs(vfs) {}

    std::vector<PluginProblem> Problems;

    void Check(const sol::table &manifest) {
        CheckKeys(manifest, "the manifest", {
            "identifier", "title", "version", "description", "icon", "authors", "api_version", "dependencies", "autorun",
            "engine_autorun", "databases", "datamodel", "styles", "permissions"
        });
        for (const char *key : { "identifier", "title" }) {
            const std::optional<std::string> value = String(manifest, key);
            if (!IsPresent(manifest[key]))
                Report(Severity::Error, 0, std::format("\"{}\" is missing. Every plugin needs one.", key));
            else if (value && value->empty())
                Report(Severity::Error, KeyLine(key), std::format("\"{}\" is empty.", key));
        }
        if (const std::optional<std::string> identifier = String(manifest, "identifier");
            identifier && (identifier->find_first_of("/\\:*?\"<>| ") != std::string::npos || identifier->find("..") != std::string::npos))
            Report(Severity::Error, KeyLine("identifier"), "\"identifier\" can't contain spaces, \"..\" or any of / \\ : * ? \" < > |, because it's used in URLs and as a folder name.");
        String(manifest, "version");
        String(manifest, "description");
        if (const std::optional<std::string> icon = String(manifest, "icon"))
            CheckFile(*icon, "The icon", Severity::Warning);
        CheckApiVersion(manifest);
        CheckDependencies(manifest);
        Strings(manifest, "authors");
        for (const std::string &script : Strings(manifest, "autorun"))
            CheckFile(script, "The autorun script");
        CheckEngineAutorun(manifest);
        CheckDatabases(manifest);
        CheckDataModels(manifest);
        CheckStyles(manifest);
        for (const std::string &name : Strings(manifest, "permissions")) {
            if (!PermissionFromName(name))
                Report(Severity::Warning, StringLine(name), std::format("There is no permission called \"{}\".{}", name, SuggestPermission(name)));
        }
    }

private:
    void Report(Severity level, int line, std::string message) {
        Problems.push_back({ level, mFileName, line, std::move(message) });
    }

    int KeyLine(const std::string &key) const {
        for (std::size_t i = 0; i + 1 < mTokens.size(); i++) {
            if (mTokens[i].Text != key)
                continue;
            if (!mTokens[i].IsString && mTokens[i + 1].Text == "=" && !mTokens[i + 1].IsString)
                return mTokens[i].Line;
            if (mTokens[i].IsString && i + 2 < mTokens.size() && mTokens[i + 1].Text == "]" && mTokens[i + 2].Text == "=")
                return mTokens[i].Line;
        }
        return 0;
    }

    int StringLine(const std::string &text) const {
        for (const SourceToken &token : mTokens) {
            if (token.IsString && token.Text == text)
                return token.Line;
        }
        return 0;
    }

    static std::string Suggest(const std::string &name, const std::vector<std::string> &known) {
        std::string best;
        std::size_t bestDistance = std::max<std::size_t>(2, name.size() / 3) + 1;
        for (const std::string &candidate : known) {
            const std::size_t distance = EditDistance(name, candidate);
            if (distance < bestDistance) {
                bestDistance = distance;
                best = candidate;
            }
        }
        return best.empty() ? "" : std::format(" Did you mean \"{}\"?", best);
    }

    static std::string SuggestPermission(const std::string &name) {
        std::vector<std::string> known;
        for (const PermissionInfo &info : kPermissions)
            known.emplace_back(info.Name);
        return Suggest(name, known);
    }

    void CheckKeys(const sol::table &table, const std::string &where, const std::vector<std::string> &known) {
        table.for_each([&](const sol::object &key, const sol::object &) {
            if (key.get_type() != sol::type::string) {
                Report(Severity::Warning, 0, std::format("There's a value without a name in {}. It's ignored.", where));
                return;
            }
            const std::string name = key.as<std::string>();
            if (std::ranges::find(known, name) == known.end())
                Report(Severity::Warning, KeyLine(name), std::format("Unknown field \"{}\" in {}. It's ignored.{}", name, where, Suggest(name, known)));
        });
    }

    std::optional<std::string> String(const sol::table &table, const std::string &key) {
        const sol::object value = table[key];
        if (!IsPresent(value))
            return std::nullopt;
        if (value.get_type() != sol::type::string) {
            Report(Severity::Error, KeyLine(key), std::format("\"{}\" must be a string.", key));
            return std::nullopt;
        }
        return value.as<std::string>();
    }

    std::optional<int> WholeNumber(const sol::table &table, const std::string &key) {
        const sol::object value = table[key];
        if (!IsPresent(value))
            return std::nullopt;
        const double number = value.get_type() == sol::type::number ? value.as<double>() : 0;
        if (number < 1 || number > 1e6 || number != std::floor(number)) {
            Report(Severity::Error, KeyLine(key), std::format("\"{}\" must be a whole number, 1 or higher.", key));
            return std::nullopt;
        }
        return static_cast<int>(number);
    }

    void Bool(const sol::table &table, const std::string &key) {
        const sol::object value = table[key];
        if (IsPresent(value) && value.get_type() != sol::type::boolean)
            Report(Severity::Error, KeyLine(key), std::format("\"{}\" must be true or false.", key));
    }

    std::optional<sol::table> Table(const sol::table &table, const std::string &key) {
        const sol::object value = table[key];
        if (!IsPresent(value))
            return std::nullopt;
        if (value.get_type() != sol::type::table) {
            Report(Severity::Error, KeyLine(key), std::format("\"{}\" must be a table.", key));
            return std::nullopt;
        }
        return value.as<sol::table>();
    }

    std::vector<std::string> Strings(const sol::table &table, const std::string &key) {
        std::vector<std::string> strings;
        const std::optional<sol::table> list = Table(table, key);
        for (std::size_t i = 1; list && i <= list->size(); i++) {
            const sol::object value = (*list)[i];
            if (value.get_type() == sol::type::string)
                strings.push_back(value.as<std::string>());
            else
                Report(Severity::Error, KeyLine(key), std::format("Item {} in \"{}\" must be a string.", i, key));
        }
        return strings;
    }

    std::vector<sol::table> Tables(const sol::table &table, const std::string &key) {
        std::vector<sol::table> tables;
        const std::optional<sol::table> list = Table(table, key);
        for (std::size_t i = 1; list && i <= list->size(); i++) {
            const sol::object value = (*list)[i];
            if (value.get_type() == sol::type::table)
                tables.push_back(value.as<sol::table>());
            else
                Report(Severity::Error, KeyLine(key), std::format("Item {} in \"{}\" must be a table.", i, key));
        }
        if (list && tables.empty() && list->size() == 0 && list->begin() != list->end())
            Report(Severity::Error, KeyLine(key), std::format("\"{}\" must be a list of tables, so wrap this one in another pair of braces.", key));
        return tables;
    }

    bool FileExists(const std::string &path) const {
        return mVfs == nullptr || path.find("://") != std::string::npos || mVfs->EntryExists("/" + TrimSlashes(path));
    }

    bool FolderExists(const std::string &path) const {
        return FileExists(path) || !mVfs->GetEntriesInDirectory("/" + TrimSlashes(path)).empty();
    }

    void CheckFile(const std::string &path, const std::string &what, Severity level = Severity::Error) {
        if (!FileExists(path))
            Report(level, StringLine(path), std::format("{} \"{}\" isn't in the plugin.", what, path));
    }

    void CheckApiVersion(const sol::table &manifest) {
        const std::optional<int> version = WholeNumber(manifest, "api_version");
        if (version && *version > kPluginApiVersion)
            Report(Severity::Error, KeyLine("api_version"), std::format("This plugin needs plugin API {}, but this version of noobWarrior supports up to {}.", *version, kPluginApiVersion));
    }

    void CheckDependencies(const sol::table &manifest) {
        const std::optional<sol::table> list = Table(manifest, "dependencies");
        for (std::size_t i = 1; list && i <= list->size(); i++) {
            const sol::object value = (*list)[i];
            if (value.get_type() == sol::type::string)
                continue;
            if (value.get_type() != sol::type::table) {
                Report(Severity::Error, KeyLine("dependencies"), std::format("Item {} in \"dependencies\" must be an identifier or a table.", i));
                continue;
            }
            const sol::table entry = value.as<sol::table>();
            CheckKeys(entry, "a dependency", { "identifier", "min_version", "optional" });
            if (!String(entry, "identifier"))
                Report(Severity::Error, KeyLine("dependencies"), std::format("Item {} in \"dependencies\" has no \"identifier\".", i));
            String(entry, "min_version");
            Bool(entry, "optional");
        }
    }

    void CheckEngineAutorun(const sol::table &manifest) {
        const std::optional<sol::table> sides = Table(manifest, "engine_autorun");
        if (!sides)
            return;
        CheckKeys(*sides, "\"engine_autorun\"", { "client", "server", "shared" });
        for (const char *side : { "client", "server", "shared" }) {
            for (const std::string &script : Strings(*sides, side))
                CheckFile(script, "The engine_autorun script");
        }
    }

    void CheckDatabases(const sol::table &manifest) {
        for (const sol::table &entry : Tables(manifest, "databases")) {
            CheckKeys(entry, "a database", { "url", "required", "writable", "version", "migrations" });
            Bool(entry, "required");
            Bool(entry, "writable");
            const std::optional<std::string> url = String(entry, "url");
            if (!url || url->empty())
                Report(Severity::Error, KeyLine("databases"), "A database has no \"url\".");
            else
                CheckFile(*url, "The database");

            const std::optional<int> version = WholeNumber(entry, "version");
            const std::optional<std::string> migrations = String(entry, "migrations");
            const bool writable = entry.get<sol::optional<bool>>("writable").value_or(false);
            if (!version || *version <= 1)
                continue;
            if (!writable) {
                Report(Severity::Warning, KeyLine("version"), "A database's \"version\" only matters when it's writable. Read-only copies are always replaced.");
            } else if (!migrations) {
                Report(Severity::Error, KeyLine("version"), "This database has a \"version\" but no \"migrations\" folder, so copies players already have can't be updated.");
            } else {
                for (int step = 2; step <= *version; step++) {
                    const std::string script = std::format("{}/{}.sql", TrimSlashes(*migrations), step);
                    if (!FileExists(script))
                        Report(Severity::Error, StringLine(*migrations), std::format("The migration \"{}\" isn't in the plugin, so version {} of this database can't be updated.", script, step - 1));
                }
            }
        }
    }

    void CheckDataModels(const sol::table &manifest) {
        for (const sol::table &entry : Tables(manifest, "datamodel")) {
            CheckKeys(entry, "a datamodel entry", { "dir", "side", "predicate" });
            const std::optional<std::string> dir = String(entry, "dir");
            if (!dir)
                Report(Severity::Error, KeyLine("datamodel"), "A datamodel entry has no \"dir\".");
            else if (!FolderExists(*dir))
                Report(Severity::Error, StringLine(*dir), std::format("The datamodel folder \"{}\" isn't in the plugin.", *dir));

            std::string side = String(entry, "side").value_or("");
            const std::string written = side;
            std::ranges::transform(side, side.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (side == "client")
                Report(Severity::Warning, StringLine(written), "Client datamodel folders aren't supported yet, so this one is skipped.");
            else if (side != "server" && side != "shared")
                Report(Severity::Error, side.empty() ? KeyLine("datamodel") : StringLine(written), "A datamodel entry's \"side\" must be \"Server\" or \"Shared\".");

            const sol::object predicate = entry["predicate"];
            if (IsPresent(predicate) && predicate.get_type() != sol::type::function)
                Report(Severity::Error, KeyLine("predicate"), "\"predicate\" must be a function.");
        }
    }

    void CheckStyles(const sol::table &manifest) {
        for (const sol::table &entry : Tables(manifest, "styles")) {
            CheckKeys(entry, "a style", { "id", "title", "file" });
            String(entry, "title");
            if (!String(entry, "id"))
                Report(Severity::Error, KeyLine("styles"), "A style has no \"id\".");
            if (const std::optional<std::string> file = String(entry, "file"))
                CheckFile(*file, "The style file");
            else
                Report(Severity::Error, KeyLine("styles"), "A style has no \"file\".");
        }
    }

    std::vector<SourceToken> mTokens;
    std::string mFileName;
    VirtualFileSystem *mVfs;
};

constexpr std::uintmax_t kMaxScriptSize = 4u << 20;
constexpr std::size_t kMaxScripts = 5000;

void CollectScripts(VirtualFileSystem *vfs, const std::string &dir, int depth, std::vector<FSEntryInfo> &scripts) {
    if (depth > 32)
        return;
    for (const FSEntryInfo &entry : vfs->GetEntriesInDirectory(dir)) {
        if (!entry.Exists || scripts.size() >= kMaxScripts || entry.Name == ".git" || entry.Name == "node_modules")
            continue;
        if (entry.Type == FSEntryInfo::Type::Directory)
            CollectScripts(vfs, entry.Path, depth + 1, scripts);
        else if (entry.Size <= kMaxScriptSize && (entry.Name.ends_with(".luau") || entry.Name.ends_with(".lua")))
            scripts.push_back(entry);
    }
}
}

std::string PluginProblem::Describe() const {
    const char *level = Level == Severity::Error ? "error" : "warning";
    return Line > 0 ? std::format("{}:{}: {}: {}", File, Line, level, Message) : std::format("{}: {}: {}", File, level, Message);
}

int NoobWarrior::ComparePluginVersions(const std::string &a, const std::string &b) {
    const auto numbers = [](const std::string &version) {
        std::vector<long long> parts;
        for (std::size_t i = 0; i < version.size();) {
            if (!std::isdigit(static_cast<unsigned char>(version[i]))) {
                if (!parts.empty() && version[i] != '.')
                    break;
                i++;
                continue;
            }
            long long value = 0;
            const auto [end, error] = std::from_chars(version.data() + i, version.data() + version.size(), value);
            parts.push_back(value);
            i = end - version.data();
        }
        return parts;
    };
    std::vector<long long> left = numbers(a), right = numbers(b);
    left.resize(std::max(left.size(), right.size()));
    right.resize(left.size());
    if (left == right)
        return 0;
    return left < right ? -1 : 1;
}

std::vector<PluginDependency> NoobWarrior::ParsePluginDependencies(const sol::object &value) {
    std::vector<PluginDependency> dependencies;
    if (!IsPresent(value) || value.get_type() != sol::type::table)
        return dependencies;
    const sol::table list = value.as<sol::table>();
    for (std::size_t i = 1; i <= list.size(); i++) {
        const sol::object item = list[i];
        PluginDependency dependency;
        if (item.get_type() == sol::type::string) {
            dependency.Identifier = item.as<std::string>();
        } else if (item.get_type() == sol::type::table) {
            const sol::table entry = item.as<sol::table>();
            dependency.Identifier = entry.get<sol::optional<std::string>>("identifier").value_or("");
            dependency.MinVersion = entry.get<sol::optional<std::string>>("min_version").value_or("");
            dependency.Optional = entry.get<sol::optional<bool>>("optional").value_or(false);
        }
        if (!dependency.Identifier.empty())
            dependencies.push_back(std::move(dependency));
    }
    return dependencies;
}

std::vector<PluginProblem> NoobWarrior::CheckPluginManifest(sol::state_view lua, const std::string &source, const std::string &fileName,
                                                            VirtualFileSystem *vfs) {
    sol::environment env(lua, sol::create);
    sol::protected_function_result result = lua.safe_script(source, env, sol::script_pass_on_error, "=" + fileName);
    if (!result.valid()) {
        const sol::error error = result;
        return { ProblemFromLuaError(fileName, error.what()) };
    }
    if (result.get_type() != sol::type::table)
        return { { Severity::Error, fileName, 0, "The manifest must return a table." } };

    ManifestChecker checker(source, fileName, vfs);
    checker.Check(result.get<sol::table>());
    return std::move(checker.Problems);
}

std::vector<PluginProblem> NoobWarrior::CheckPluginScripts(sol::state_view lua, VirtualFileSystem *vfs) {
    std::vector<PluginProblem> problems;
    if (vfs == nullptr)
        return problems;
    std::vector<FSEntryInfo> scripts;
    CollectScripts(vfs, "/", 0, scripts);
    for (const FSEntryInfo &script : scripts) {
        const std::string name = TrimSlashes(script.Path);
        if (name == "manifest.luau" || name == "manifest.lua")
            continue;
        const FSEntryHandle handle = vfs->OpenHandle(script.Path);
        if (handle == 0)
            continue;
        std::vector<unsigned char> bytes;
        if (script.Size > 0)
            vfs->ReadHandleChunk(handle, &bytes, static_cast<unsigned int>(script.Size));
        vfs->CloseHandle(handle);
        std::string source(bytes.begin(), bytes.end());
        if (source.starts_with("\xEF\xBB\xBF"))
            source.erase(0, 3);
        const sol::load_result chunk = lua.load(source, "=" + name, sol::load_mode::text);
        if (!chunk.valid()) {
            const sol::error error = chunk;
            problems.push_back(ProblemFromLuaError(name, error.what()));
        }
    }
    return problems;
}
