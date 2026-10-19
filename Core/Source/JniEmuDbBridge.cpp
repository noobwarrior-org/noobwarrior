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
// File: JniEmuDbBridge.cpp
// Started by: Hattozo
// Started on: 10/18/2026
// Description: Thin JNI surface over EmuDb for the Android SDK. Databases are opened as private,
//   non-autocommit connections addressed by handle; rows cross the boundary as JSON.
//   This file is only compiled into NoobWarrior.Core on Android (see Core/CMakeLists.txt).
#include <jni.h>
#include <android/log.h>

#include "JniStrings.h"

#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/EmuDb/ItemType.h>
#include <NoobWarrior/FileSystem/EmuDbFileSystem.h>
#include <NoobWarrior/Roblox/FileFormat/Utility/Formatting.h>

#include <nlohmann/json.hpp>

#include <ctime>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace NoobWarrior;
using json = nlohmann::json;

namespace {
    constexpr const char *kBlobKey = "$base64";

    struct OpenDatabase {
        std::mutex Mutex;
        std::unique_ptr<EmuDb> Db;
    };

    std::mutex gHandlesMutex;
    std::map<jlong, std::shared_ptr<OpenDatabase>> gHandles;
    jlong gNextHandle = 1;
    std::string gLastOpenError;

    std::string JStringToStd(JNIEnv *env, jstring s) {
        return Jni::ToStdString(env, s);
    }

    jstring StdToJString(JNIEnv *env, const std::string &s) {
        return Jni::ToJString(env, s);
    }

    std::shared_ptr<OpenDatabase> Find(jlong handle) {
        std::lock_guard<std::mutex> lock(gHandlesMutex);
        auto it = gHandles.find(handle);
        return it == gHandles.end() ? nullptr : it->second;
    }

    std::optional<ItemType> ToItemType(jint type) {
        if (type < 0 || type >= ItemTypeCount) return std::nullopt;
        return static_cast<ItemType>(type);
    }

    std::string TableOf(ItemType type) {
        return GetTableNameFromItemType(type);
    }

    json ToJson(const SqlValue &value) {
        switch (value.index()) {
        case 1: return std::get<int>(value);
        case 2: return std::get<std::string>(value);
        case 3: {
            const auto &bytes = std::get<std::vector<unsigned char>>(value);
            return json { { kBlobKey, Roblox::Tokens::Base64Encode(
                std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size())) } };
        }
        case 4: return std::get<int64_t>(value);
        case 5: return std::get<double>(value);
        case 6: return std::get<bool>(value);
        default: return nullptr;
        }
    }

    json ToJson(const SqlRow &row) {
        json object = json::object();
        for (const SqlColumn &column : row)
            object[column.first] = ToJson(column.second);
        return object;
    }

    json ToJson(const SqlRows &rows) {
        json array = json::array();
        for (const SqlRow &row : rows)
            array.push_back(ToJson(row));
        return array;
    }

    std::optional<SqlValue> ToSqlValue(const json &value) {
        if (value.is_null()) return SqlValue {};
        if (value.is_boolean()) return SqlValue { value.get<bool>() };
        if (value.is_number_integer()) return SqlValue { value.get<int64_t>() };
        if (value.is_number_float()) return SqlValue { value.get<double>() };
        if (value.is_string()) return SqlValue { value.get<std::string>() };
        if (value.is_object() && value.contains(kBlobKey) && value[kBlobKey].is_string()) {
            std::vector<unsigned char> bytes;
            if (!Roblox::Tokens::Base64Decode(value[kBlobKey].get<std::string>(), bytes))
                return std::nullopt;
            return SqlValue { std::move(bytes) };
        }
        return std::nullopt;
    }

    std::optional<SqlRow> ToSqlRow(const std::string &text) {
        json object = json::parse(text, nullptr, false);
        if (object.is_discarded() || !object.is_object()) return std::nullopt;
        SqlRow row;
        for (const auto &[key, value] : object.items()) {
            std::optional<SqlValue> converted = ToSqlValue(value);
            if (!converted) return std::nullopt;
            row.emplace_back(key, std::move(*converted));
        }
        return row;
    }

    jint ToJint(SqlDb::Response response) {
        return static_cast<jint>(response);
    }

    constexpr const char *kSearchCondition =
        "(?1 = '' OR Name LIKE '%' || ?1 || '%' OR CAST(Id AS TEXT) = ?1)";

    jbyteArray ToJByteArray(JNIEnv *env, const std::vector<unsigned char> &bytes) {
        jbyteArray array = env->NewByteArray(static_cast<jsize>(bytes.size()));
        env->SetByteArrayRegion(array, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte *>(bytes.data()));
        return array;
    }

    std::vector<unsigned char> FromJByteArray(JNIEnv *env, jbyteArray array) {
        std::vector<unsigned char> bytes(static_cast<size_t>(env->GetArrayLength(array)));
        env->GetByteArrayRegion(array, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<jbyte *>(bytes.data()));
        return bytes;
    }

    std::vector<unsigned char> OrDefaultIcon(std::vector<unsigned char> icon) {
        return icon.empty() ? EmuDb::GetDefaultIconData() : icon;
    }

    std::string TimelineColumnOf(EmuDb &db, ItemType type) {
        bool hasCreated = false;
        bool hasJoinDate = false;
        for (const SqlRow &row : db.Query(std::format("PRAGMA table_info(\"{}\");", TableOf(type)))) {
            for (const SqlColumn &column : row) {
                if (column.first != "name" || !std::holds_alternative<std::string>(column.second)) continue;
                const std::string &name = std::get<std::string>(column.second);
                hasCreated |= name == "Created";
                hasJoinDate |= name == "JoinDate";
            }
        }
        if (hasCreated) return "Created";
        if (hasJoinDate) return "JoinDate";
        return "";
    }

    std::optional<int64_t> ToParentId(jlong parentId) {
        if (parentId < 0) return std::nullopt;
        return static_cast<int64_t>(parentId);
    }

    json ToJson(const EmuDbFileSystem::Node &node) {
        return json {
            { "Id", node.Id },
            { "ParentId", node.ParentId ? json(*node.ParentId) : json(nullptr) },
            { "Name", node.Name },
            { "Type", static_cast<int>(node.Type) },
            { "Size", node.Size },
            { "CreatedAt", node.CreatedAt },
            { "ModifiedAt", node.ModifiedAt },
            { "ShortcutItemType", node.ShortcutItemType ? json(*node.ShortcutItemType) : json(nullptr) },
            { "ShortcutItemId", node.ShortcutItemId ? json(*node.ShortcutItemId) : json(nullptr) },
        };
    }

    jboolean ToJboolean(VirtualFileSystem::Response response) {
        return response == VirtualFileSystem::Response::Success ? JNI_TRUE : JNI_FALSE;
    }

    template<typename Fn>
    auto WithDatabase(jlong handle, auto fallback, Fn &&fn) -> decltype(fallback) {
        std::shared_ptr<OpenDatabase> entry = Find(handle);
        if (!entry) return fallback;
        std::lock_guard<std::mutex> lock(entry->Mutex);
        if (!entry->Db) return fallback;
        try {
            return fn(*entry->Db);
        } catch (const std::exception &e) {
            __android_log_print(ANDROID_LOG_ERROR, "noobwarrior", "EmuDb bridge call failed: %s", e.what());
            return fallback;
        }
    }
}

extern "C" {
JNIEXPORT jlong JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_open(JNIEnv *env, jobject, jstring jPath, jboolean readOnly) {
    std::string path = JStringToStd(env, jPath);
    if (path.empty()) path = ":memory:";

    auto db = std::make_unique<EmuDb>(path, false,
        readOnly ? SqlDb::OpenMode::ReadOnly : SqlDb::OpenMode::ReadWrite);

    std::lock_guard<std::mutex> lock(gHandlesMutex);
    if (db->Fail()) {
        std::string migrationMsg = db->GetMigrationFailMsg();
        gLastOpenError = !migrationMsg.empty() ? migrationMsg : db->GetLastErrorMsg();
        return 0;
    }
    gLastOpenError.clear();

    auto entry = std::make_shared<OpenDatabase>();
    entry->Db = std::move(db);
    jlong handle = gNextHandle++;
    gHandles.emplace(handle, std::move(entry));
    return handle;
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_lastOpenError(JNIEnv *env, jobject) {
    std::lock_guard<std::mutex> lock(gHandlesMutex);
    return StdToJString(env, gLastOpenError);
}

JNIEXPORT void JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_close(JNIEnv *, jobject, jlong handle) {
    std::shared_ptr<OpenDatabase> entry;
    {
        std::lock_guard<std::mutex> lock(gHandlesMutex);
        auto it = gHandles.find(handle);
        if (it == gHandles.end()) return;
        entry = std::move(it->second);
        gHandles.erase(it);
    }
    std::lock_guard<std::mutex> lock(entry->Mutex);
    entry->Db.reset();
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_lastError(JNIEnv *env, jobject, jlong handle) {
    return StdToJString(env, WithDatabase(handle, std::string(), [](EmuDb &db) {
        return db.GetLastErrorMsg();
    }));
}

JNIEXPORT jboolean JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_isDirty(JNIEnv *, jobject, jlong handle) {
    return WithDatabase(handle, false, [](EmuDb &db) { return db.IsDirty(); }) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_isMemory(JNIEnv *, jobject, jlong handle) {
    return WithDatabase(handle, false, [](EmuDb &db) { return db.IsMemory(); }) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_isReadOnly(JNIEnv *, jobject, jlong handle) {
    return WithDatabase(handle, true, [](EmuDb &db) { return db.IsReadOnly(); }) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_getFilePath(JNIEnv *env, jobject, jlong handle) {
    return StdToJString(env, WithDatabase(handle, std::string(), [](EmuDb &db) {
        return db.GetFilePath().string();
    }));
}

JNIEXPORT jint JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_save(JNIEnv *, jobject, jlong handle) {
    return WithDatabase(handle, ToJint(SqlDb::Response::DatabaseFailed), [](EmuDb &db) {
        return ToJint(db.WriteChangesToDisk());
    });
}

JNIEXPORT jint JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_saveAs(JNIEnv *env, jobject, jlong handle, jstring jPath) {
    std::string path = JStringToStd(env, jPath);
    return WithDatabase(handle, ToJint(SqlDb::Response::DatabaseFailed), [&path](EmuDb &db) {
        SqlDb::Response response = db.SaveAs(path);
        if (response == SqlDb::Response::Success) db.UnmarkDirty();
        return ToJint(response);
    });
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_getMeta(JNIEnv *env, jobject, jlong handle) {
    return StdToJString(env, WithDatabase(handle, std::string("{}"), [](EmuDb &db) {
        return json {
            { "Title", db.GetTitle() },
            { "Description", db.GetDescription() },
            { "Version", db.GetVersion() },
            { "Author", db.GetAuthor() },
            { "Mutable", db.IsMutable() },
        }.dump(-1, ' ', false, json::error_handler_t::replace);
    }));
}

JNIEXPORT jint JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_setMeta(JNIEnv *env, jobject, jlong handle, jstring jKey, jstring jValue) {
    std::string key = JStringToStd(env, jKey);
    std::string value = JStringToStd(env, jValue);
    return WithDatabase(handle, ToJint(SqlDb::Response::DatabaseFailed), [&](EmuDb &db) {
        return ToJint(db.SetMetaKeyValue(key, value));
    });
}

JNIEXPORT jbyteArray JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_getIcon(JNIEnv *env, jobject, jlong handle) {
    return ToJByteArray(env, OrDefaultIcon(WithDatabase(handle, std::vector<unsigned char>(), [](EmuDb &db) {
        return db.GetIcon();
    })));
}

JNIEXPORT jint JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_setIcon(JNIEnv *env, jobject, jlong handle, jbyteArray jIcon) {
    std::vector<unsigned char> icon = FromJByteArray(env, jIcon);
    return WithDatabase(handle, ToJint(SqlDb::Response::DatabaseFailed), [&icon](EmuDb &db) {
        return ToJint(db.SetIcon(icon));
    });
}

JNIEXPORT jlong JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_countItems(JNIEnv *, jobject, jlong handle, jint jType) {
    std::optional<ItemType> type = ToItemType(jType);
    if (!type) return 0;
    return WithDatabase(handle, static_cast<int64_t>(0), [&type](EmuDb &db) {
        return db.CountItems(*type);
    });
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_getColumns(JNIEnv *env, jobject, jlong handle, jint jType) {
    std::optional<ItemType> type = ToItemType(jType);
    if (!type) return StdToJString(env, "[]");
    return StdToJString(env, WithDatabase(handle, std::string("[]"), [&type](EmuDb &db) {
        return ToJson(db.Query(std::format("PRAGMA table_info(\"{}\");", TableOf(*type)))).dump(-1, ' ', false, json::error_handler_t::replace);
    }));
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_listItems(JNIEnv *env, jobject, jlong handle, jint jType,
                                                 jstring jSearch, jint limit, jint offset) {
    std::optional<ItemType> type = ToItemType(jType);
    if (!type) return StdToJString(env, "[]");
    std::string search = JStringToStd(env, jSearch);
    return StdToJString(env, WithDatabase(handle, std::string("[]"), [&](EmuDb &db) {
        std::string column = TimelineColumnOf(db, *type);
        std::string sql = column.empty()
            ? std::format("SELECT Id, Name, NULL AS Timestamp FROM \"{}\" WHERE {} ORDER BY Id DESC LIMIT ?2 OFFSET ?3;",
                          TableOf(*type), kSearchCondition)
            : std::format("SELECT Id, Name, \"{0}\" AS Timestamp FROM \"{1}\" WHERE {2} "
                          "ORDER BY \"{0}\" IS NULL, \"{0}\" DESC, Id DESC LIMIT ?2 OFFSET ?3;",
                          column, TableOf(*type), kSearchCondition);
        Statement stmt = db.PrepareStatement(sql);
        if (stmt.Fail()) return std::string("[]");
        stmt.Bind(1, search);
        stmt.Bind(2, static_cast<int>(limit));
        stmt.Bind(3, static_cast<int>(offset));
        SqlRows rows;
        while (stmt.Step() == SQLITE_ROW)
            rows.push_back(stmt.GetColumns());
        return ToJson(rows).dump(-1, ' ', false, json::error_handler_t::replace);
    }));
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_getItem(JNIEnv *env, jobject, jlong handle, jint jType, jlong id) {
    std::optional<ItemType> type = ToItemType(jType);
    if (!type) return nullptr;
    std::optional<std::string> item = WithDatabase(handle, std::optional<std::string>(), [&](EmuDb &db) {
        Statement stmt = db.PrepareStatement(std::format("SELECT * FROM \"{}\" WHERE Id = ?;", TableOf(*type)));
        if (stmt.Fail()) return std::optional<std::string>();
        stmt.Bind(1, static_cast<int64_t>(id));
        if (stmt.Step() != SQLITE_ROW) return std::optional<std::string>();
        return std::optional<std::string>(ToJson(stmt.GetColumns()).dump(-1, ' ', false, json::error_handler_t::replace));
    });
    return item ? StdToJString(env, *item) : nullptr;
}

JNIEXPORT jint JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_addItem(JNIEnv *env, jobject, jlong handle, jint jType, jstring jRow) {
    std::optional<ItemType> type = ToItemType(jType);
    std::optional<SqlRow> row = ToSqlRow(JStringToStd(env, jRow));
    if (!type || !row) return ToJint(SqlDb::Response::Misuse);
    return WithDatabase(handle, ToJint(SqlDb::Response::DatabaseFailed), [&](EmuDb &db) {
        SqlDb::Response response = db.AddItem(*type, std::move(*row));
        if (response == SqlDb::Response::Success) db.MarkDirty();
        return ToJint(response);
    });
}

JNIEXPORT jint JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_updateItem(JNIEnv *env, jobject, jlong handle, jint jType, jlong id, jstring jRow) {
    std::optional<ItemType> type = ToItemType(jType);
    std::optional<SqlRow> row = ToSqlRow(JStringToStd(env, jRow));
    if (!type || !row) return ToJint(SqlDb::Response::Misuse);
    return WithDatabase(handle, ToJint(SqlDb::Response::DatabaseFailed), [&](EmuDb &db) {
        SqlDb::Response response = db.UpdateItem(*type, static_cast<int64_t>(id), std::move(*row));
        if (response == SqlDb::Response::Success) db.MarkDirty();
        return ToJint(response);
    });
}

JNIEXPORT jint JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_deleteItem(JNIEnv *, jobject, jlong handle, jint jType, jlong id) {
    std::optional<ItemType> type = ToItemType(jType);
    if (!type) return ToJint(SqlDb::Response::Misuse);
    return WithDatabase(handle, ToJint(SqlDb::Response::DatabaseFailed), [&](EmuDb &db) {
        return ToJint(db.DeleteItem(*type, static_cast<int64_t>(id)));
    });
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_executeSql(JNIEnv *env, jobject, jlong handle, jstring jSql) {
    std::string sql = JStringToStd(env, jSql);
    return StdToJString(env, WithDatabase(handle, std::string(R"({"error":"No such database"})"), [&sql](EmuDb &db) {
        bool failed = false;
        int changesBefore = sqlite3_total_changes(db.Get());
        SqlRows rows = db.Query(sql, &failed);
        if (failed) return json { { "error", db.GetLastErrorMsg() } }.dump(-1, ' ', false, json::error_handler_t::replace);
        if (sqlite3_total_changes(db.Get()) != changesBefore) db.MarkDirty();
        return json { { "rows", ToJson(rows) } }.dump(-1, ' ', false, json::error_handler_t::replace);
    }));
}

JNIEXPORT jbyteArray JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_assetData(JNIEnv *env, jobject, jlong handle, jlong assetId) {
    std::optional<std::vector<unsigned char>> data = WithDatabase(handle, std::optional<std::vector<unsigned char>>(), [&](EmuDb &db) {
        std::vector<unsigned char> bytes;
        if (db.RetrieveDecodedAssetData(static_cast<int64_t>(assetId), 0, &bytes) != SqlDb::Response::Success)
            return std::optional<std::vector<unsigned char>>();
        return std::optional<std::vector<unsigned char>>(std::move(bytes));
    });
    return data ? ToJByteArray(env, *data) : nullptr;
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_assetVersions(JNIEnv *env, jobject, jlong handle, jlong assetId) {
    return StdToJString(env, WithDatabase(handle, std::string("[]"), [&](EmuDb &db) {
        Statement stmt = db.PrepareStatement(
            "SELECT a.Version AS Version, a.DataHash AS Hash, length(b.Blob) AS Size FROM AssetData a "
            "LEFT JOIN BlobStorage b ON b.Hash = a.DataHash WHERE a.Id = ? ORDER BY a.Version DESC;");
        if (stmt.Fail()) return std::string("[]");
        stmt.Bind(1, static_cast<int64_t>(assetId));
        SqlRows rows;
        while (stmt.Step() == SQLITE_ROW)
            rows.push_back(stmt.GetColumns());
        return ToJson(rows).dump(-1, ' ', false, json::error_handler_t::replace);
    }));
}

JNIEXPORT jbyteArray JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_assetVersionData(JNIEnv *env, jobject, jlong handle, jlong assetId, jint version) {
    std::optional<std::vector<unsigned char>> data = WithDatabase(handle, std::optional<std::vector<unsigned char>>(), [&](EmuDb &db) {
        std::vector<unsigned char> bytes;
        if (db.RetrieveDecodedAssetData(static_cast<int64_t>(assetId), static_cast<int>(version), &bytes) != SqlDb::Response::Success)
            return std::optional<std::vector<unsigned char>>();
        return std::optional<std::vector<unsigned char>>(std::move(bytes));
    });
    return data ? ToJByteArray(env, *data) : nullptr;
}

JNIEXPORT jint JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_addAssetVersion(JNIEnv *env, jobject, jlong handle, jlong assetId, jbyteArray jData) {
    std::vector<unsigned char> data = FromJByteArray(env, jData);
    return WithDatabase(handle, -1, [&](EmuDb &db) {
        if (db.AttachDataToAsset(static_cast<int64_t>(assetId), 0, data) != SqlDb::Response::Success) return -1;
        db.MarkDirty();
        Statement stmt = db.PrepareStatement("SELECT MAX(Version) FROM AssetData WHERE Id = ?;");
        if (stmt.Fail()) return -1;
        stmt.Bind(1, static_cast<int64_t>(assetId));
        return stmt.Step() == SQLITE_ROW ? stmt.GetIntFromColumnIndex(0) : -1;
    });
}

JNIEXPORT jint JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_removeAssetVersion(JNIEnv *, jobject, jlong handle, jlong assetId, jint version) {
    return WithDatabase(handle, ToJint(SqlDb::Response::DatabaseFailed), [&](EmuDb &db) {
        SqlDb::Response response = db.DetachDataFromAsset(static_cast<int64_t>(assetId), static_cast<int>(version));
        if (response == SqlDb::Response::Success) db.MarkDirty();
        return ToJint(response);
    });
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_probeTitle(JNIEnv *env, jobject, jstring jPath) {
    return StdToJString(env, EmuDb::ProbeTitle(JStringToStd(env, jPath)));
}

JNIEXPORT jbyteArray JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_probeIcon(JNIEnv *env, jobject, jstring jPath) {
    return ToJByteArray(env, OrDefaultIcon(EmuDb::ProbeIcon(JStringToStd(env, jPath))));
}

JNIEXPORT jbyteArray JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_defaultIcon(JNIEnv *env, jobject) {
    return ToJByteArray(env, EmuDb::GetDefaultIconData());
}

JNIEXPORT jlongArray JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_itemIndex(JNIEnv *env, jobject, jlong handle, jint jType, jstring jSearch) {
    std::optional<ItemType> type = ToItemType(jType);
    std::string search = JStringToStd(env, jSearch);
    std::vector<jlong> pairs;
    if (type) {
        pairs = WithDatabase(handle, std::vector<jlong>(), [&](EmuDb &db) {
            std::string column = TimelineColumnOf(db, *type);
            std::string sql = column.empty()
                ? std::format("SELECT Id, NULL FROM \"{}\" WHERE {} ORDER BY Id DESC;", TableOf(*type), kSearchCondition)
                : std::format("SELECT Id, \"{0}\" FROM \"{1}\" WHERE {2} ORDER BY \"{0}\" IS NULL, \"{0}\" DESC, Id DESC;",
                              column, TableOf(*type), kSearchCondition);
            std::vector<jlong> out;
            Statement stmt = db.PrepareStatement(sql);
            if (stmt.Fail()) return out;
            stmt.Bind(1, search);
            while (stmt.Step() == SQLITE_ROW) {
                out.push_back(static_cast<jlong>(stmt.GetInt64FromColumnIndex(0)));
                out.push_back(stmt.IsColumnIndexNull(1) ? std::numeric_limits<jlong>::min()
                                                        : static_cast<jlong>(stmt.GetInt64FromColumnIndex(1)));
            }
            return out;
        });
    }
    jlongArray array = env->NewLongArray(static_cast<jsize>(pairs.size()));
    env->SetLongArrayRegion(array, 0, static_cast<jsize>(pairs.size()), pairs.data());
    return array;
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_itemNames(JNIEnv *env, jobject, jlong handle, jint jType, jlongArray jIds) {
    std::optional<ItemType> type = ToItemType(jType);
    if (!type) return StdToJString(env, "{}");
    std::vector<jlong> ids(static_cast<size_t>(env->GetArrayLength(jIds)));
    env->GetLongArrayRegion(jIds, 0, static_cast<jsize>(ids.size()), ids.data());
    return StdToJString(env, WithDatabase(handle, std::string("{}"), [&](EmuDb &db) {
        json names = json::object();
        Statement stmt = db.PrepareStatement(std::format("SELECT Name FROM \"{}\" WHERE Id = ?;", TableOf(*type)));
        if (stmt.Fail()) return names.dump();
        for (jlong id : ids) {
            stmt.Reset();
            stmt.ClearBindings();
            stmt.Bind(1, static_cast<int64_t>(id));
            if (stmt.Step() == SQLITE_ROW && !stmt.IsColumnIndexNull(0))
                names[std::to_string(id)] = stmt.GetStringFromColumnIndex(0);
        }
        return names.dump(-1, ' ', false, json::error_handler_t::replace);
    }));
}

JNIEXPORT jbyteArray JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_itemImage(JNIEnv *env, jobject, jlong handle, jint jType, jlong id) {
    std::optional<ItemType> type = ToItemType(jType);
    if (!type) return nullptr;
    std::vector<unsigned char> image = WithDatabase(handle, std::vector<unsigned char>(), [&](EmuDb &db) {
        return db.RetrieveImageData(*type, static_cast<int64_t>(id));
    });
    return image.empty() ? nullptr : ToJByteArray(env, image);
}

JNIEXPORT jlong JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_createImageAsset(JNIEnv *env, jobject, jlong handle, jstring jName, jbyteArray jImage) {
    std::string name = JStringToStd(env, jName);
    std::vector<unsigned char> image = FromJByteArray(env, jImage);
    return WithDatabase(handle, static_cast<int64_t>(-1), [&](EmuDb &db) -> int64_t {
        std::random_device device;
        std::mt19937_64 generator(device());
        std::uniform_int_distribution<int64_t> distribution(1, 2147483647);
        int64_t id = distribution(generator);
        for (int attempt = 0; attempt < 8 && db.DoesItemExist(ItemType::Asset, id); attempt++)
            id = distribution(generator);
        if (db.DoesItemExist(ItemType::Asset, id)) return -1;

        int64_t now = static_cast<int64_t>(std::time(nullptr));
        SqlRow row = {
            { "Id", id },
            { "Name", name },
            { "Type", static_cast<int64_t>(Roblox::AssetType::Image) },
            { "Created", now },
            { "Updated", now },
        };
        if (db.AddItem(ItemType::Asset, row) != SqlDb::Response::Success) return -1;

        std::string hash;
        SqlDb::Response blob = db.AddBlob(image, &hash);
        if (blob != SqlDb::Response::Success && blob != SqlDb::Response::DidNothing) return -1;
        if (db.AttachBlobHashToAsset(id, 1, hash) != SqlDb::Response::Success) return -1;
        db.MarkDirty();
        return id;
    });
}

JNIEXPORT jint JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_attachHeadshot(JNIEnv *env, jobject, jlong handle, jlong userId, jbyteArray jImage) {
    std::vector<unsigned char> image = FromJByteArray(env, jImage);
    return WithDatabase(handle, ToJint(SqlDb::Response::DatabaseFailed), [&](EmuDb &db) {
        SqlDb::Response response = db.AttachHeadshotToUser(static_cast<int64_t>(userId), image);
        if (response == SqlDb::Response::Success) db.MarkDirty();
        return ToJint(response);
    });
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsList(JNIEnv *env, jobject, jlong handle, jlong parentId) {
    return StdToJString(env, WithDatabase(handle, std::string("[]"), [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        json nodes = json::array();
        for (const EmuDbFileSystem::Node &node : fs.ListChildren(ToParentId(parentId)))
            nodes.push_back(ToJson(node));
        return nodes.dump(-1, ' ', false, json::error_handler_t::replace);
    }));
}

JNIEXPORT jstring JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsGetNode(JNIEnv *env, jobject, jlong handle, jlong id) {
    std::optional<std::string> node = WithDatabase(handle, std::optional<std::string>(), [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        std::optional<EmuDbFileSystem::Node> found = fs.GetNode(static_cast<int64_t>(id));
        return found ? std::optional<std::string>(ToJson(*found).dump(-1, ' ', false, json::error_handler_t::replace)) : std::nullopt;
    });
    return node ? StdToJString(env, *node) : nullptr;
}

JNIEXPORT jboolean JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsNameExists(JNIEnv *env, jobject, jlong handle, jlong parentId, jstring jName, jlong excludeId) {
    std::string name = JStringToStd(env, jName);
    return WithDatabase(handle, false, [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        std::optional<int64_t> exclude = excludeId < 0 ? std::nullopt : std::optional<int64_t>(excludeId);
        return fs.NameExistsInDirectory(ToParentId(parentId), name, exclude);
    }) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jlong JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsCreateFolder(JNIEnv *env, jobject, jlong handle, jlong parentId, jstring jName) {
    std::string name = JStringToStd(env, jName);
    return WithDatabase(handle, static_cast<int64_t>(-1), [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        int64_t id = -1;
        return fs.CreateDirectory(ToParentId(parentId), name, &id) == VirtualFileSystem::Response::Success ? id : -1;
    });
}

JNIEXPORT jlong JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsCreateDocument(JNIEnv *env, jobject, jlong handle, jlong parentId, jstring jName, jbyteArray jContent) {
    std::string name = JStringToStd(env, jName);
    std::vector<unsigned char> content = FromJByteArray(env, jContent);
    return WithDatabase(handle, static_cast<int64_t>(-1), [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        int64_t id = -1;
        return fs.CreateDocument(ToParentId(parentId), name, content, &id) == VirtualFileSystem::Response::Success ? id : -1;
    });
}

JNIEXPORT jlong JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsCreateShortcut(JNIEnv *env, jobject, jlong handle, jlong parentId, jstring jName,
                                                      jint itemType, jlong itemId) {
    std::string name = JStringToStd(env, jName);
    if (!ToItemType(itemType)) return -1;
    return WithDatabase(handle, static_cast<int64_t>(-1), [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        int64_t id = -1;
        return fs.CreateShortcut(ToParentId(parentId), name, itemType, static_cast<int64_t>(itemId), &id) ==
            VirtualFileSystem::Response::Success ? id : -1;
    });
}

JNIEXPORT jboolean JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsRename(JNIEnv *env, jobject, jlong handle, jlong id, jstring jName) {
    std::string name = JStringToStd(env, jName);
    return WithDatabase(handle, JNI_FALSE, [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        return ToJboolean(fs.RenameNode(static_cast<int64_t>(id), name));
    });
}

JNIEXPORT jboolean JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsMove(JNIEnv *, jobject, jlong handle, jlong id, jlong newParentId) {
    return WithDatabase(handle, JNI_FALSE, [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        return ToJboolean(fs.MoveNode(static_cast<int64_t>(id), ToParentId(newParentId)));
    });
}

JNIEXPORT jlong JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsCopy(JNIEnv *, jobject, jlong handle, jlong id, jlong destParentId) {
    return WithDatabase(handle, static_cast<int64_t>(-1), [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        int64_t copyId = -1;
        return fs.CopyNode(static_cast<int64_t>(id), ToParentId(destParentId), &copyId) ==
            VirtualFileSystem::Response::Success ? copyId : -1;
    });
}

JNIEXPORT jboolean JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsDelete(JNIEnv *, jobject, jlong handle, jlong id) {
    return WithDatabase(handle, JNI_FALSE, [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        return ToJboolean(fs.DeleteNode(static_cast<int64_t>(id)));
    });
}

JNIEXPORT jbyteArray JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsRead(JNIEnv *env, jobject, jlong handle, jlong id) {
    std::optional<std::vector<unsigned char>> content = WithDatabase(handle, std::optional<std::vector<unsigned char>>(), [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        std::vector<unsigned char> bytes;
        if (fs.ReadFileContent(static_cast<int64_t>(id), &bytes) != VirtualFileSystem::Response::Success)
            return std::optional<std::vector<unsigned char>>();
        return std::optional<std::vector<unsigned char>>(std::move(bytes));
    });
    return content ? ToJByteArray(env, *content) : nullptr;
}

JNIEXPORT jboolean JNICALL
Java_org_noobwarrior_sdk_EmuDbNative_fsWrite(JNIEnv *env, jobject, jlong handle, jlong id, jbyteArray jContent) {
    std::vector<unsigned char> content = FromJByteArray(env, jContent);
    return WithDatabase(handle, JNI_FALSE, [&](EmuDb &db) {
        EmuDbFileSystem fs(&db);
        return ToJboolean(fs.WriteFileContent(static_cast<int64_t>(id), content));
    });
}
} // extern "C"
