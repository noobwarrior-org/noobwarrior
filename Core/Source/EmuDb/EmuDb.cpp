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
// File: EmuDb.cpp
// Started by: Hattozo
// Started on: 2/17/2025
// Description: Encapsulates a SQLite database and creates tables containing Roblox assets and other kinds of data
// You can find documentation on the file format in the corresponding header file.
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/SqlDb/Common.h>
#include <NoobWarrior/SqlDb/Statement.h>
#include <NoobWarrior/NoobWarrior.h>

#include <openssl/sha.h>
#include <sqlite3.h>
#include <zstd.h>
#include <cstdio>
#include <algorithm>
#include <limits>

#include "../algorithm/base64.h"
#include "../algorithm/gzip.h"

#include "NoobWarrior/EmuDb/ContentImages.h"
#include "NoobWarrior/EmuDb/ItemType.h"
#include "NoobWarrior/Roblox/Api/Asset.h"

#include "migrations/migration_table.sql.inc.cpp"
#include "migrations/v1.sql.inc.cpp"
#include "migrations/v2.sql.inc.cpp"
#include "migrations/v3.sql.inc.cpp"
#include "migrations/v4.sql.inc.cpp"
#include "migrations/v5.sql.inc.cpp"
#include "migrations/v6.sql.inc.cpp"
#include "migrations/v7.sql.inc.cpp"
#include "migrations/v8.sql.inc.cpp"
#include "migrations/v9.sql.inc.cpp"
#include "migrations/v10.sql.inc.cpp"
#include "migrations/v11.sql.inc.cpp"
#include "migrations/v12.sql.inc.cpp"
#include "migrations/v13.sql.inc.cpp"
#include "migrations/v14.sql.inc.cpp"
#include "migrations/v15.sql.inc.cpp"
#include "migrations/v16.sql.inc.cpp"
#include "migrations/v17.sql.inc.cpp"
#include "migrations/v18.sql.inc.cpp"
#include "migrations/v19.sql.inc.cpp"
#include "migrations/v20.sql.inc.cpp"
#include "migrations/v21.sql.inc.cpp"
#include "migrations/v22.sql.inc.cpp"
#include "migrations/v23.sql.inc.cpp"
#include "migrations/v24.sql.inc.cpp"
#include "migrations/v25.sql.inc.cpp"
#include "migrations/v26.sql.inc.cpp"
#include "migrations/v27.sql.inc.cpp"
#include "migrations/v28.sql.inc.cpp"
#include "migrations/v29.sql.inc.cpp"
#include "migrations/v30.sql.inc.cpp"
#include "migrations/v31.sql.inc.cpp"
#include "migrations/v32.sql.inc.cpp"
#include "migrations/v33.sql.inc.cpp"
#include "migrations/v34.sql.inc.cpp"
#include "migrations/v35.sql.inc.cpp"
#include "migrations/v36.sql.inc.cpp"
#include "migrations/v37.sql.inc.cpp"

using namespace NoobWarrior;

std::vector<unsigned char> EmuDb::RetrieveAssetTypeImageData(Roblox::AssetType type) {
	std::vector<unsigned char> imgData;
	switch (type) {
	default:
		imgData.assign(g_icon_content_deleted, g_icon_content_deleted + g_icon_content_deleted_size);
		break;
	case Roblox::AssetType::Model:
		imgData.assign(g_model_png, g_model_png + g_model_png_size);
		break;
	case Roblox::AssetType::Audio:
		imgData.assign(g_audio_png, g_audio_png + g_audio_png_size);
		break;
	case Roblox::AssetType::Animation:
		imgData.assign(g_animation_png, g_animation_png + g_animation_png_size);
		break;
	case Roblox::AssetType::Video:
		imgData.assign(g_animation_png, g_animation_png + g_animation_png_size);
		break;
	}
	return imgData;
}

bool EmuDb::IsZstdCompressed(const std::vector<unsigned char>& data) {
    if (data.size() < 4) return false;
    return data[0] == 0x28 && data[1] == 0xB5 && data[2] == 0x2F && data[3] == 0xFD;
}

EmuDb::EmuDb(const std::string &path, bool autocommit, OpenMode openMode) :
	SqlDb(path, "EmuDb", openMode),
	mAutoCommit(autocommit),
	mDirty(false),
	mMigrationFailMsg("no failure detected")
{
	if (Fail())
		return;

	bool fts5_enabled = false;
	SqlRows compileOptions = GetPragma("compile_options");
	for (SqlRow compileOption : compileOptions) {
		SqlColumn column = compileOption.at(0);
		const std::string *str = std::get_if<std::string>(&column.second);
		if (str != nullptr) {
			if (str->compare("ENABLE_FTS5") == 0)
				fts5_enabled = true;
		}
	}
	if (!fts5_enabled) {
		Out("Fatal error: FTS5 is not enabled! This is required for search indexing to work. Aborting!\nIf you are the developer, please include it in your build of SQLite.");
		mFailReason = FailReason::FeatureUnavailable;
		return;
	}

	if (IsReadOnly()) {
		if (!IsSchemaUpToDate()) {
			mMigrationFailMsg = "the database was opened read-only and its schema is out of date";
			Out("Refusing to open read-only: schema is out of date and migrations cannot run. "
			    "Open it once in noobWarrior to upgrade it, or mark it writable.");
			mFailReason = FailReason::ReadOnlyOutOfDate;
			return;
		}
		mFailReason = FailReason::None;
		return;
	}

	// if auto-commit is disabled, explicitly initiate a transaction
	if (!mAutoCommit && !ExecStatement("BEGIN TRANSACTION")) {
		Out("Failed to begin new transaction. Aborting!");
		mFailReason = FailReason::TransactionFailed;
		return;
	}

	if (!MigrateToLatestVersion()) {
		Out("Failed to migrate to latest version. The database has possibly been corrupted. Now aborting.");
		mFailReason = FailReason::MigrationFailed;
		return;
	}

	if (GetMetaKeyValue("Icon").empty())
		SetIcon(GetDefaultIconData());

	if (mThisIsANewFileOnDisk && !mAutoCommit) {
		// Remember that we just migrated the database and everything in this new file, so the DB is already dirty if auto-commit is disabled.
		// Since we have a new file it is currently at zero bytes.
		// We need to auto-save it for the user because they just created the file and it would be weird to have an unsaved zero byte file.
		WriteChangesToDisk();
	}

	mFailReason = FailReason::None;
};

bool EmuDb::VerifyIntegrityOfMigration() {
	Statement stmt = PrepareStatement("SELECT * FROM Migration");
	if (stmt.Fail()) {
		// and what do you do if you're the user? NOTHING
		mMigrationFailMsg = GetLastErrorMsg();
		Out("Failed to verify integrity of migration: select statement failed. The Migration table most likely does not exist. Fail message: {}", mMigrationFailMsg);
		return false;
	}

	int prevRowId = 0;
	int prevVer = 0;
	sqlite3_int64 prevTimestamp = 0;

	while (1) {
		int step = stmt.Step();
		if (step == SQLITE_ROW) {
			int rowId = sqlite3_column_int(stmt.Get(), 0);
			std::string version = (char*)sqlite3_column_text(stmt.Get(), 1);
			sqlite_int64 timestamp = sqlite3_column_int64(stmt.Get(), 2);

			int verToStr;
			try {
				if (version.starts_with("v")) // Cut out the "v" portion of "v1" because we want to make it a valid number.
					version = version.substr(1, std::string::npos);
				verToStr = std::stoi(version);
			} catch (std::exception &ex) {
				mMigrationFailMsg = "Failed to verify integrity of migration: cannot convert version string to number!";
				Out(mMigrationFailMsg);
				return false;
			}

			if (verToStr != rowId) {
				mMigrationFailMsg = std::format("Failed to verify integrity of migration: version {} does not match row ID {}. Did the developer order the versions wrong? Is there a gap?", version, rowId);
				Out(mMigrationFailMsg);
				return false;
			}

			if (rowId > prevRowId && prevVer > verToStr) {
				mMigrationFailMsg = std::format("Failed to verify integrity of migration: the newer version {} has a lower number than previous version {}. Did the developer order the versions wrong?", version, prevVer);
				Out(mMigrationFailMsg);
				return false;
			}

			prevRowId = rowId;
			prevVer = verToStr;
			prevTimestamp = timestamp;
		} else {
			if (step != SQLITE_DONE) {
				mMigrationFailMsg = GetLastErrorMsg();
				Out("Failed to verify integrity of migration: could not select from migration table. Maybe it doesn't exist?\nFull error: {}", mMigrationFailMsg);
			}
			return step == SQLITE_DONE;
		}
	}
}

bool EmuDb::MigrateToLatestVersion() {
	/* Do NOT begin a transaction if we are not in auto-commit mode because it's already in a transaction.
	   And plus, this happens automatically & we don't want to overwrite the file without user confirmation */
	if (mAutoCommit) {
		bool transactionStmt = ExecStatement("BEGIN TRANSACTION;");
		if (!transactionStmt) {
			mMigrationFailMsg = GetLastErrorMsg();
			Out("Failed to begin new transaction in order to perform migration: \"{}\"", mMigrationFailMsg);
			return false;
		}
	}

#define CREATE_TABLE(var) \
	if (!ExecStatement(var)) { \
		mMigrationFailMsg = std::format("Failed to create table from variable \"{}\"", #var); \
		Out(mMigrationFailMsg); \
		return false; \
	}

	CREATE_TABLE(schema_migration);

	if (!VerifyIntegrityOfMigration()) {
		Out("Failed to begin migration because the integrity check failed.");
		return false;
	}

	bool bindingsSet = false;
	Statement migrationStmt = PrepareStatement("SELECT RowId, Version FROM Migration WHERE Version = ?");
	if (migrationStmt.Fail()) {
		mMigrationFailMsg = GetLastErrorMsg();
		Out("Failed to prepare select statement for Migration table: \"{}\"", mMigrationFailMsg);
		return false;
	}

#define MIGRATE(migration) \
	if (bindingsSet) { \
		if (migrationStmt.Reset() != SQLITE_OK) { Out("Failed to reset selecting migration statement"); return false; } \
		if (migrationStmt.ClearBindings() != SQLITE_OK) { Out("Failed to clear bindings for selecting migration statement"); return false; } \
	} \
	if (migrationStmt.Bind(1, #migration) != SQLITE_OK) { Out("Failed to bind value to selecting migration statement"); return false; }; \
	bindingsSet = true; \
	if (migrationStmt.Step() == SQLITE_DONE) { \
		bool success = ExecStatement(migration_##migration); \
		if (success) { \
			Statement addToListStmt = PrepareStatement("INSERT INTO Migration (Version) VALUES (?)"); \
			addToListStmt.Bind(1, #migration); \
			if (addToListStmt.Step() == SQLITE_DONE) { \
				/* Out("Migrated to " #migration); */ \
				MarkDirty(); \
			} \
			else { Out("Failed to insert row into migraton table. Message: \"{}\"", GetLastErrorMsg()); return false; } \
		} else { \
			mMigrationFailMsg = std::format("Migration to " #migration " failed: \"{}\"", GetLastErrorMsg()); \
			Out(mMigrationFailMsg); \
			return false; \
		} \
	}

	/** All of this is done in order. DO IT IN THE RIGHT ORDER OR YOU'RE FUCKED!!!!!!! **/
	/* V1: Adds a few important tables like Meta, BlobStorage, and LoginSession */
	MIGRATE(v1)
	/* V2: Adds Transaction and FsNode table */
	MIGRATE(v2)
	/* V3: Adds all of the most important Roblox stuff, like Asset, Badge, Bundle, DevProduct, Group, Pass, etc. */
	MIGRATE(v3)
	/* V4: enables enforcement of foreign keys */
	MIGRATE(v4)
	/* V5: added search index for assets */
	MIGRATE(v5)
	/* V6: added outfits table */
	MIGRATE(v6)
	/* V7: merged AssetMisc table with Asset. Also added new character appearance system for users */
	MIGRATE(v7)
    /* V8: added tables for forums */
    MIGRATE(v8)
    /* V9: added UniversePlace table because that didn't exist before for some reason.
     * Also removed Description column from Universe table */
    MIGRATE(v9)
	/* V10: added Email and PasswordHash fields to User table */
	MIGRATE(v10)
	/* V11: dropped AssetPlaceThumbnail table and remade it with AutogeneratedThumbnailHash field */
	MIGRATE(v11)
	/* V12: added PasswordSalt field to User table */
	MIGRATE(v12)
	/* V13: Added ForumCategory table and made fields in Forum table able to be parented to it */
	MIGRATE(v13)
	/* V14: recreated AssetPlaceThumbnail with a composite key so a place can have multiple thumbnails */
	MIGRATE(v14)
	/* V15: recreated AssetPlaceGearType with a composite key so a place can permit multiple gear types */
	MIGRATE(v15)
	/* V16: recreated UniverseSocialLink keyed by (Id, LinkType) so a universe can have multiple social links */
	MIGRATE(v16)
	/* V17: added DataStore, DataStoreEntry and DataStoreVersion tables for DataStoreService persistence */
	MIGRATE(v17)
	/* V18: re-creates the v17 DataStore tables (IF NOT EXISTS) to repair databases that recorded an
	   earlier, incomplete v17 and therefore skipped it */
	MIGRATE(v18)
	/* V19: added Views counter to ForumThread for the forum thread listing */
	MIGRATE(v19)
	/* V20: added timestamps and shortcut target columns to FsNode for the file manager */
	MIGRATE(v20)
	/* V21: added AuthTicket table for the one-time game-join authentication ticket flow */
	MIGRATE(v21)
	/* V22: added the per-universe voice-chat opt-in to UniverseMisc */
	MIGRATE(v22)
	/* V23: added UserBan for banning accounts from the control panel */
	MIGRATE(v23)
	/* V24: added AuditLog for the control panel's record of moderation actions */
	MIGRATE(v24)
	/* V25: added Report for players reporting posts and users to moderators */
	MIGRATE(v25)
	/* V26: added EmailVerified, ProfilePictureHash and EmailToken for account emails and profile pictures */
	MIGRATE(v26)
	/* V27: added InviteKey, User.InvitedBy and User.CanInvite for invite-only registration */
	MIGRATE(v27)
	/* V28: added EngineDate and EngineEra to Universe and Asset, for which engine a game runs on */
	MIGRATE(v28)
	/* V29: added User.ProfileCss, UserProfilePanel and UserStatus for customizable user profiles */
	MIGRATE(v29)
	/* V30: added UserFriendRequest, UserMessage, GroupRole.Name and Group.PublicEntryAllowed */
	MIGRATE(v30)
	/* V31: added GameVote and GameComment for game likes, dislikes and comments */
	MIGRATE(v31)
	/* V32: added ChatConversation, ChatMember, ChatMessage and ChatMute for live chat */
	MIGRATE(v32)
	/* V33: added EmailToken.Payload, for a password change waiting on email confirmation */
	MIGRATE(v33)
	/* V34: added ChatConversation.Pinned, for chat rooms staff pin to the top */
	MIGRATE(v34)
	/* V35: added UserMessage.ArchivedFlag, for the Messages page's Archive */
	MIGRATE(v35)
	/* V36: added ChatMember.Pinned, for chats someone pins to the top of their own list */
	MIGRATE(v36)
	/* V37: added User.BirthDate, TosAcceptedVersion, PrivacyAcceptedVersion and LegalAcceptedAt for registration rules */
	MIGRATE(v37)

	/* !!! When you append a MIGRATE() above, bump kLatestMigrationName below to match. It is what
	   IsSchemaUpToDate() checks, and a read-only database is refused when it lacks that migration. !!! */

#undef MIGRATE
#undef CREATE_TABLE

	if (!VerifyIntegrityOfMigration()) {
		Out("Failed to finish migration because the integrity check failed. Changes will not be saved.");
		return false;
	}

	if (mAutoCommit) {
		bool commitStmt = ExecStatement("COMMIT;");
		if (!commitStmt) {
			Out("Failed to commit transaction in order to complete migration. Changes will not be saved.");
			return false;
		}
	}
	return true;
}

// The newest migration this build knows about. Kept beside the MIGRATE() list in
// MigrateToLatestVersion() so the two are edited together.
// Deliberately still v31: v32 to v37 only touch tables that are only read from the master database
// (always writable), and bumping this would refuse every read-only v31 database such as Workshop uploads.
static const char *kLatestMigrationName = "v31";

bool EmuDb::IsSchemaUpToDate() {
	Statement stmt(this, "SELECT 1 FROM Migration WHERE Version = ?;");
	if (stmt.Fail()) // no Migration table at all: this is not a database we have ever migrated
		return false;
	stmt.Bind(1, std::string(kLatestMigrationName));
	return stmt.Step() == SQLITE_ROW;
}

std::vector<unsigned char> EmuDb::GetDefaultIconData() {
	std::vector<unsigned char> imgData;
	imgData.assign(g_database_png, g_database_png + g_database_png_size);
	return imgData;
}

std::string EmuDb::ProbeMetaValue(const std::filesystem::path &path, const std::string &key) {
	// Deliberately its own throwaway connection. Callers need this before deciding how (or whether)
	// to open the database for real, so it must never create or modify the file.
	if (path.empty() || !std::filesystem::exists(path))
		return "";

	sqlite3 *db = nullptr;
	if (sqlite3_open_v2(path.string().c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
		sqlite3_close_v2(db);
		return "";
	}

	std::string result;
	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(db, "SELECT Value FROM Meta WHERE Key = ?;", -1, &stmt, nullptr) == SQLITE_OK) {
		sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
		if (sqlite3_step(stmt) == SQLITE_ROW) {
			const unsigned char *text = sqlite3_column_text(stmt, 0);
			if (text != nullptr)
				result = reinterpret_cast<const char*>(text);
		}
	}
	sqlite3_finalize(stmt);
	sqlite3_close_v2(db);
	return result;
}

std::string EmuDb::ProbeTitle(const std::filesystem::path &path) {
	return ProbeMetaValue(path, "Title");
}

std::vector<unsigned char> EmuDb::ProbeIcon(const std::filesystem::path &path) {
	return base64_decode(ProbeMetaValue(path, "Icon"));
}

bool EmuDb::ProbeIsMutable(const std::filesystem::path &path) {
	// Absent or unreadable counts as mutable, matching IsMutable(); the real open reports failures.
	if (!std::filesystem::exists(path))
		return true;
	return ProbeMetaValue(path, "Mutable") != "0";
}

int EmuDb::GetMigrationVersion() {
    int val = -1;
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(mDb, "PRAGMA user_version;", -1, &stmt, nullptr) != SQLITE_OK)
        goto cleanup;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        val = sqlite3_column_int(stmt, 0); // The first column is user_version.
cleanup:
    sqlite3_finalize(stmt);
    return val;
}

std::string EmuDb::GetMigrationFailMsg() {
	return mMigrationFailMsg;
}

bool EmuDb::IsMutable() {
	std::string value = GetMetaKeyValue("Mutable");
	return value != "0";
}

SqlDb::Response EmuDb::SetMutable(bool value) {
	return SetMetaKeyValue("Mutable", value ? "1" : "0");
}

bool EmuDb::AllowsRuntimeWrites() {
	return !IsReadOnly() && IsMutable();
}

SqlDb::Response EmuDb::SaveAs(const std::string &path) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;
	auto res = SqlDb::Response::Failed;
	sqlite3 *newDb;
	sqlite3_backup *backup;

	std::error_code ec;
	if (std::filesystem::equivalent(GetFilePath(), path, ec))
		return SqlDb::Response::Failed;
	if (sqlite3_txn_state(mDb, "main") == SQLITE_TXN_WRITE)
		return SqlDb::Response::Busy;

	FILE *file = fopen(path.c_str(), "w");
	if (file == nullptr)
		return SqlDb::Response::CantOpen;
	fclose(file);

	int val = sqlite3_open_v2(path.c_str(), &newDb, SQLITE_OPEN_READWRITE, nullptr);
	if (val != SQLITE_OK)
		goto cleanup;

	backup = sqlite3_backup_init(newDb, "main", mDb, "main");
	if (backup) {
		int backup_step_res = sqlite3_backup_step(backup, -1);
		if (backup_step_res == SQLITE_BUSY) res = SqlDb::Response::Busy;
		if (backup_step_res != SQLITE_DONE && backup_step_res != SQLITE_READONLY) goto cleanup;
		if (sqlite3_backup_finish(backup) != SQLITE_OK) goto cleanup;
		res = SqlDb::Response::Success;
	}
	cleanup:
		sqlite3_close_v2(newDb);
	return res;
}

SqlDb::Response EmuDb::WriteChangesToDisk() {
	if (mAutoCommit) return SqlDb::Response::DidNothing; // You don't have to save
	auto res = SqlDb::Response::Failed;

	sqlite3_stmt *stmt;

	sqlite3_prepare_v2(mDb, "COMMIT;", -1, &stmt, nullptr);
	int step_res = sqlite3_step(stmt);
	if (step_res == SQLITE_BUSY) res = SqlDb::Response::Busy;
	if (step_res == SQLITE_MISUSE) res = SqlDb::Response::Misuse;
	if (step_res != SQLITE_DONE) goto cleanup;
	sqlite3_finalize(stmt);

	sqlite3_prepare_v2(mDb, "BEGIN TRANSACTION;", -1, &stmt, nullptr);
	step_res = sqlite3_step(stmt);
	if (step_res == SQLITE_BUSY) res = SqlDb::Response::Busy;
	if (step_res == SQLITE_MISUSE) res = SqlDb::Response::Misuse;
	if (step_res != SQLITE_DONE) goto cleanup;

	res = SqlDb::Response::Success;
	UnmarkDirty();
cleanup:
	sqlite3_finalize(stmt);
    return res;
}

bool EmuDb::IsDirty() {
	if (mAutoCommit) return false;
    return mDirty;
}

void EmuDb::MarkDirty() {
	if (mAutoCommit) return; // every single thing is saved, it's never dirty
	mDirty = true;
}

void EmuDb::UnmarkDirty() {
	if (mAutoCommit) return;
	mDirty = false;
}

std::string EmuDb::GetMetaKeyValue(const std::string &key) {
	if (Fail()) return "";

	sqlite3_stmt *stmt;
	sqlite3_prepare_v2(mDb, "SELECT Value FROM Meta WHERE Key = ?;", -1, &stmt, nullptr);
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, nullptr);

	if (sqlite3_step(stmt) == SQLITE_ROW) {
		auto str = std::string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
		sqlite3_finalize(stmt);
		return str;
	}

	sqlite3_finalize(stmt);
	return "";
}

std::string EmuDb::GetTitle() { return GetMetaKeyValue("Title"); }
std::string EmuDb::GetDescription() { return GetMetaKeyValue("Description"); }
std::string EmuDb::GetVersion() { return GetMetaKeyValue("Version"); }
std::string EmuDb::GetAuthor() { return GetMetaKeyValue("Author"); }
std::vector<unsigned char> EmuDb::GetIcon() { return base64_decode(GetMetaKeyValue("Icon")); }
EmuDb::CompressionType EmuDb::GetCompressionType() {
    std::string str = GetMetaKeyValue("CompressionType");
    int val = strtol(str.c_str(), nullptr, 10);
    return static_cast<CompressionType>(val);
}

SqlDb::Response EmuDb::SetMetaKeyValue(const std::string &key, const std::string &value) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;
	Statement stmt(this, "UPDATE Meta SET Value = ? WHERE Key = ?;");
	stmt.Bind(1, value);
	stmt.Bind(2, key);
	auto res = stmt.Step() == SQLITE_DONE ? SqlDb::Response::Success : SqlDb::Response::Failed;
	MarkDirty();
	return res;
}

SqlDb::Response EmuDb::SetTitle(const std::string &title) {
	return SetMetaKeyValue("Title", title);
}

SqlDb::Response EmuDb::SetDescription(const std::string &desc) {
	return SetMetaKeyValue("Description", desc);
}

SqlDb::Response EmuDb::SetVersion(const std::string &ver) {
	return SetMetaKeyValue("Version", ver);
}

SqlDb::Response EmuDb::SetAuthor(const std::string &author) {
	return SetMetaKeyValue("Author", author);
}

SqlDb::Response EmuDb::SetIcon(const std::vector<unsigned char> &icon) {
	return SetMetaKeyValue("Icon", base64_encode(icon.data(), icon.size()));
}

int64_t EmuDb::CountItems(ItemType type) {
	if (Fail()) return 0;
	Statement stmt = PrepareStatement(std::format("SELECT COUNT(*) FROM \"{}\";", GetTableNameFromItemType(type)));
	if (stmt.Fail()) return 0;
	if (stmt.Step() != SQLITE_ROW) return 0;
	return stmt.GetInt64FromColumnIndex(0);
}

static int64_t ReadIntPragma(EmuDb *db, const std::string &name, int64_t fallback = 0) {
	Statement stmt = db->PrepareStatement("PRAGMA " + name + ";");
	if (stmt.Fail() || stmt.Step() != SQLITE_ROW)
		return fallback;
	return stmt.GetInt64FromColumnIndex(0);
}

EmuDb::StorageStats EmuDb::GetStorageStats() {
	StorageStats stats;
	if (Fail()) return stats;

	stats.PageSize = ReadIntPragma(this, "page_size");
	stats.PageCount = ReadIntPragma(this, "page_count");
	stats.FreePages = ReadIntPragma(this, "freelist_count");

	Statement stmt = PrepareStatement("SELECT COUNT(*), COALESCE(SUM(LENGTH(Blob)), 0) FROM BlobStorage;");
	if (!stmt.Fail() && stmt.Step() == SQLITE_ROW) {
		stats.BlobCount = stmt.GetInt64FromColumnIndex(0);
		stats.BlobBytes = stmt.GetInt64FromColumnIndex(1);
	}
	return stats;
}

EmuDb::AutoVacuumMode EmuDb::GetAutoVacuumMode() {
	int64_t mode = ReadIntPragma(this, "auto_vacuum", 0);
	if (mode == 1) return AutoVacuumMode::Full;
	if (mode == 2) return AutoVacuumMode::Incremental;
	return AutoVacuumMode::None;
}

SqlDb::Response EmuDb::SetAutoVacuumMode(AutoVacuumMode mode) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;
	if (IsReadOnly()) return SqlDb::Response::Failed;
	if (GetAutoVacuumMode() == mode) return SqlDb::Response::DidNothing;
	
	if (!ExecStatement(std::format("PRAGMA auto_vacuum = {};", static_cast<int>(mode))))
		return SqlDb::Response::Failed;

	return Vacuum();
}

SqlDb::Response EmuDb::Vacuum() {
	if (Fail()) return SqlDb::Response::DatabaseFailed;
	if (IsReadOnly()) return SqlDb::Response::Failed;

	// VACUUM refuses to run inside a transaction, and a non-autocommit EmuDb has held one open since
	// it was constructed. Commit it, vacuum outside any transaction, then put the session's
	// transaction back so the caller's editing model is exactly as it was.
	if (!mAutoCommit) {
		if (!ExecStatement("COMMIT;"))
			return SqlDb::Response::Failed;
		UnmarkDirty();
	}

	bool vacuumed = ExecStatement("VACUUM;");
	if (!vacuumed)
		Out("Failed to vacuum database: \"{}\"", GetLastErrorMsg());

	if (!mAutoCommit && !ExecStatement("BEGIN TRANSACTION;")) {
		// Losing the session transaction would silently turn every later edit into its own
		// autocommitted write, so this is worth shouting about even though the vacuum itself worked.
		Out("Failed to reopen the session transaction after vacuuming: \"{}\"", GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}

	return vacuumed ? SqlDb::Response::Success : SqlDb::Response::Failed;
}

SqlDb::Response EmuDb::TrimFreePages(int pages) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;
	if (IsReadOnly()) return SqlDb::Response::Failed;

	// SQLite silently ignores this outside incremental mode. Saying so is more useful than reporting
	// a success that freed nothing.
	if (GetAutoVacuumMode() != AutoVacuumMode::Incremental)
		return SqlDb::Response::DidNothing;

	// Trimming inside the session's transaction would only move pages within it: the file does not
	// actually shrink until that transaction commits, so a caller measuring the database before and
	// after would be told nothing had happened. Commit first for the same reason Vacuum() does.
	if (!mAutoCommit) {
		if (!ExecStatement("COMMIT;"))
			return SqlDb::Response::Failed;
		UnmarkDirty();
	}

	const std::string stmtStr = pages > 0
		? std::format("PRAGMA incremental_vacuum({});", pages)
		: std::string("PRAGMA incremental_vacuum;");

	bool trimmed = ExecStatement(stmtStr);
	if (!trimmed)
		Out("Failed to trim free pages: \"{}\"", GetLastErrorMsg());

	if (!mAutoCommit && !ExecStatement("BEGIN TRANSACTION;")) {
		Out("Failed to reopen the session transaction after trimming: \"{}\"", GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}

	return trimmed ? SqlDb::Response::Success : SqlDb::Response::Failed;
}

bool EmuDb::CheckIntegrity(std::string *messageOutput) {
	if (Fail()) {
		if (messageOutput != nullptr) *messageOutput = "The database is not open.";
		return false;
	}

	// integrity_check answers with the single row "ok", or one row per problem it found.
	Statement stmt = PrepareStatement("PRAGMA integrity_check;");
	if (stmt.Fail()) {
		if (messageOutput != nullptr) *messageOutput = GetLastErrorMsg();
		return false;
	}

	std::vector<std::string> lines;
	while (stmt.Step() == SQLITE_ROW)
		lines.push_back(stmt.GetStringFromColumnIndex(0));

	bool ok = lines.size() == 1 && lines[0] == "ok";
	if (messageOutput != nullptr) {
		*messageOutput = lines.empty() ? "SQLite returned no result." : "";
		for (std::size_t i = 0; i < lines.size(); i++) {
			if (i) *messageOutput += "\n";
			*messageOutput += lines[i];
		}
	}
	return ok;
}

int64_t EmuDb::GarbageCollectOrphanedBlobs() {
	if (Fail() || IsReadOnly()) return 0;

	// Every column that can hold a BlobStorage key, discovered from the schema's foreign keys rather
	// than listed here, so a migration that adds one is picked up without touching this code.
	std::string referenced;
	for (const std::string &table : GetTableNames()) {
		if (table == "BlobStorage") continue;
		for (const std::string &column : GetBlobHashColumns(table)) {
			if (!referenced.empty()) referenced += " UNION ";
			referenced += std::format("SELECT \"{}\" FROM \"{}\" WHERE \"{}\" IS NOT NULL", column, table, column);
		}
	}

	// No column references blobs at all. Deleting everything not in an empty set would wipe the
	// table, so treat this as "nothing is known to be orphaned" instead.
	if (referenced.empty())
		return 0;

	Statement del = PrepareStatement(std::format("DELETE FROM BlobStorage WHERE Hash NOT IN ({});", referenced));
	if (del.Fail()) {
		Out("Failed to prepare the orphaned blob sweep: \"{}\"", GetLastErrorMsg());
		return 0;
	}
	if (del.Step() != SQLITE_DONE) {
		Out("Failed to sweep orphaned blobs: \"{}\"", GetLastErrorMsg());
		return 0;
	}

	int64_t removed = sqlite3_changes64(mDb);
	if (removed > 0)
		MarkDirty();
	return removed;
}

#define CHECK_STMT(stmt) \
	if (stmt.Fail()) { \
		Out("Failed to prepare SQL statement. Message: \"{}\"", GetLastErrorMsg()); \
		return SqlDb::Response::Failed; \
	}

/* Note: This just adds it to the storage. */
std::optional<EmuDb::PreparedBlob> EmuDb::PrepareBlob(const std::vector<unsigned char> &data, CompressionType compression) {
    if (data.size() >= 2147483648)
        return std::nullopt;

	unsigned char hash[SHA256_DIGEST_LENGTH];
	SHA256(data.data(), data.size(), hash);

	PreparedBlob blob;
	blob.Hash.reserve(SHA256_DIGEST_LENGTH * 2);
	for (int i = 0; i < SHA256_DIGEST_LENGTH; i++)
		blob.Hash += std::format("{:02x}", hash[i]);

    if (compression == CompressionType::ZStandard) {
		size_t bufSize = ZSTD_compressBound(data.size());
		blob.Stored.resize(bufSize);
		size_t newSize = ZSTD_compress(blob.Stored.data(), bufSize, data.data(), data.size(), 3);
		if (ZSTD_isError(newSize)) {
			NoobWarrior::Out("EmuDb", "ZSTD compression failed: {}", ZSTD_getErrorName(newSize));
			return std::nullopt;
		}
		blob.Stored.resize(newSize);
	} else {
		blob.Stored = data;
	}
	return blob;
}

SqlDb::Response EmuDb::AddPreparedBlob(const PreparedBlob &blob) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	Statement checkStmt = PrepareStatement("SELECT 1 FROM BlobStorage WHERE Hash = ?;");
	CHECK_STMT(checkStmt)
	checkStmt.Bind(1, blob.Hash);
	if (checkStmt.Step() == SQLITE_ROW)
		return SqlDb::Response::DidNothing;

	Statement stmt = PrepareStatement("INSERT INTO BlobStorage (Hash, Blob) VALUES (?, ?);");
	CHECK_STMT(stmt)
	stmt.Bind(1, blob.Hash);
	stmt.Bind(2, blob.Stored);

	switch (stmt.Step()) {
	default: return SqlDb::Response::Failed;
	case SQLITE_DONE: return SqlDb::Response::Success;
	case SQLITE_BUSY: return SqlDb::Response::Busy;
	case SQLITE_MISUSE: return SqlDb::Response::Misuse;
	case SQLITE_CONSTRAINT: return SqlDb::Response::ConstraintViolation;
	}
}

SqlDb::Response EmuDb::AddBlob(const std::vector<unsigned char> &data, std::string *hashOutput) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;
    if (data.size() >= 2147483648)
        return SqlDb::Response::BlobTooLarge;

	std::optional<PreparedBlob> blob = PrepareBlob(data, GetCompressionType());
	if (!blob.has_value())
		return SqlDb::Response::Failed;
	SqlDb::Response res = AddPreparedBlob(*blob);
	if (hashOutput != nullptr && (res == SqlDb::Response::Success || res == SqlDb::Response::DidNothing))
		*hashOutput = blob->Hash;
	return res;
}

SqlDb::Response EmuDb::AddBlob(const std::filesystem::path &path, std::string *hashOutput) {
    if (Fail()) return SqlDb::Response::DatabaseFailed;

    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) return SqlDb::Response::CantOpen;

    uintmax_t fileSize = 0;
    try {
        fileSize = std::filesystem::file_size(path);
        if (fileSize >= 2147483648) return SqlDb::Response::BlobTooLarge;
    } catch (std::filesystem::filesystem_error &) {
        return SqlDb::Response::CantOpen;
    }

    std::vector<unsigned char> rawData(fileSize);
    if (!file.read(reinterpret_cast<char*>(rawData.data()), fileSize))
        return SqlDb::Response::CantOpen;

    return AddBlob(rawData, hashOutput);
}

SqlDb::Response EmuDb::AddItem(ItemType type, SqlRow row) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	std::string tableName = GetTableNameFromItemType(type);

	// Drop columns the table doesn't actually have so a schema-drifted database (an older file missing
	// a column a newer build expects) doesn't fail the whole insert. If the schema can't be read, keep
	// the row as-is rather than discarding everything.
	std::set<std::string> existingColumns = GetColumnNames(tableName);
	if (!existingColumns.empty()) {
		SqlRow kept;
		for (const SqlColumn &col : row) {
			if (existingColumns.count(col.first))
				kept.push_back(col);
			else
				Out("Skipping column \"{}\" not present in table {} (schema drift?)", col.first, tableName);
		}
		row = std::move(kept);
	}
	if (row.empty())
		return SqlDb::Response::DidNothing;

	std::string stmtStr = "INSERT INTO \"" + tableName + "\" (";

	int values = 0;
	for (int i = 0; i < row.size(); i++) {
		SqlColumn column = row.at(i);
		std::string columnName = column.first;
		stmtStr += columnName + (i != row.size() - 1 ? ", " : "");
		values++;
	}

	stmtStr += ") VALUES (";
	for (int i = 0; i < values; i++)
		stmtStr += std::string("?") + (i != values - 1 ? ", " : ");");

	Out("Adding item using statement \"{}\"", stmtStr);
	Statement stmt = PrepareStatement(stmtStr);
	if (stmt.Fail()) {
		Out("Failed to prepare statement");
		return SqlDb::Response::Failed;
	}

	for (int i = 0; i < row.size(); i++) {
		SqlColumn column = row.at(i);
		SqlValue columnValue = column.second;
		stmt.Bind(i + 1, columnValue);
	}

	switch (stmt.Step()) {
	default:
		return SqlDb::Response::Failed;
	case SQLITE_DONE:
		return SqlDb::Response::Success;
	case SQLITE_BUSY:
		return SqlDb::Response::Busy;
	case SQLITE_MISUSE:
		return SqlDb::Response::Misuse;
	case SQLITE_CONSTRAINT:
		return SqlDb::Response::ConstraintViolation;
	}
}

SqlDb::Response EmuDb::UpdateItem(ItemType type, int64_t id, SqlRow row) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	std::string tableName = GetTableNameFromItemType(type);

	// Skip columns the table doesn't have (schema drift), mirroring AddItem.
	std::set<std::string> existingColumns = GetColumnNames(tableName);
	if (!existingColumns.empty()) {
		SqlRow kept;
		for (const SqlColumn &col : row) {
			if (existingColumns.count(col.first))
				kept.push_back(col);
			else
				Out("Skipping column \"{}\" not present in table {} (schema drift?)", col.first, tableName);
		}
		row = std::move(kept);
	}
	if (row.empty())
		return SqlDb::Response::DidNothing;

	std::string stmtStr = "UPDATE \"" + tableName + "\" SET ";

	for (int i = 0; i < row.size(); i++) {
		SqlColumn column = row.at(i);
		std::string columnName = column.first;
		stmtStr += columnName + " = ?" + (i != row.size() - 1 ? ", " : "");
	}

	stmtStr += " WHERE Id = ?;";

	Out("Updating item using statement \"{}\"", stmtStr);
	Statement stmt = PrepareStatement(stmtStr);
	if (stmt.Fail()) {
		Out("Failed to prepare statement");
		return SqlDb::Response::Failed;
	}

	int i = 0;
	for (i = 0; i < row.size(); i++) {
		SqlColumn column = row.at(i);
		SqlValue columnValue = column.second;
		stmt.Bind(i + 1, columnValue);
	}
	stmt.Bind(i + 1, id);

	switch (stmt.Step()) {
	default:
		return SqlDb::Response::Failed;
	case SQLITE_DONE:
		// An UPDATE that matched no row "succeeds" as far as SQLite cares; report NotFound so
		// callers can tell a real write from a no-op on a vanished id (DeleteItem's convention).
		return sqlite3_changes(mDb) > 0 ? SqlDb::Response::Success : SqlDb::Response::NotFound;
	case SQLITE_BUSY:
		return SqlDb::Response::Busy;
	case SQLITE_MISUSE:
		return SqlDb::Response::Misuse;
	case SQLITE_CONSTRAINT:
		return SqlDb::Response::ConstraintViolation;
	}
}

std::vector<std::string> EmuDb::GetTableNames() {
	std::vector<std::string> names;
	Statement stmt = PrepareStatement("SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%';");
	if (stmt.Fail()) return names;
	while (stmt.Step() == SQLITE_ROW)
		names.push_back(stmt.GetStringFromColumnIndex(0));
	return names;
}

std::set<std::string> EmuDb::GetColumnNames(const std::string &table) {
	std::set<std::string> cols;
	// PRAGMA table_info columns: 0=cid 1=name 2=type 3=notnull 4=dflt_value 5=pk
	Statement stmt = PrepareStatement(std::format("PRAGMA table_info(\"{}\");", table));
	if (stmt.Fail()) return cols;
	while (stmt.Step() == SQLITE_ROW)
		cols.insert(stmt.GetStringFromColumnIndex(1));
	return cols;
}

std::vector<std::string> EmuDb::GetBlobHashColumns(const std::string &table) {
	std::vector<std::string> cols;
	// PRAGMA foreign_key_list columns: 0=id 1=seq 2=table(referenced) 3=from 4=to 5=on_update 6=on_delete 7=match
	Statement stmt = PrepareStatement(std::format("PRAGMA foreign_key_list(\"{}\");", table));
	if (stmt.Fail()) return cols;
	while (stmt.Step() == SQLITE_ROW) {
		if (stmt.GetStringFromColumnIndex(2) == "BlobStorage")
			cols.push_back(stmt.GetStringFromColumnIndex(3));
	}
	return cols;
}

void EmuDb::CollectRowBlobHashes(const std::string &table, const std::string &whereColumn, int64_t id,
                                 std::set<std::string> &out) {
	std::vector<std::string> blobCols = GetBlobHashColumns(table);
	if (blobCols.empty()) return;

	std::string cols;
	for (size_t i = 0; i < blobCols.size(); i++) {
		if (i) cols += ", ";
		cols += std::format("\"{}\"", blobCols[i]);
	}

	Statement stmt = PrepareStatement(std::format("SELECT {} FROM \"{}\" WHERE \"{}\" = ?;", cols, table, whereColumn));
	if (stmt.Fail()) return;
	stmt.Bind(1, id);
	while (stmt.Step() == SQLITE_ROW) {
		for (int i = 0; i < static_cast<int>(blobCols.size()); i++) {
			if (stmt.IsColumnIndexNull(i)) continue;
			std::string hash = stmt.GetStringFromColumnIndex(i);
			if (!hash.empty()) out.insert(hash);
		}
	}
}

SqlDb::Response EmuDb::DeleteItem(ItemType type, int64_t id) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	const std::string parentTable = GetTableNameFromItemType(type);

	// Foreign keys aren't enforced on this connection and none declare ON DELETE CASCADE, so a bare
	// DELETE on the parent table would orphan every dependent row (AssetData versions, the place
	// detail tables, junction rows like OwnedItem/BundleAsset/Transaction) and leak the
	// content-addressed blobs those rows kept alive. Discover dependents from the live schema's
	// foreign keys and remove them ourselves, then garbage-collect any blob that is now unreferenced.

	// Collect the (table, column) pairs that reference the parent before touching any data, so the
	// PRAGMA cursors are fully consumed before we start issuing DELETEs.
	struct Dependent { std::string table; std::string column; };
	std::vector<Dependent> dependents;
	for (const std::string &childTable : GetTableNames()) {
		if (childTable == parentTable) continue;
		Statement fkStmt = PrepareStatement(std::format("PRAGMA foreign_key_list(\"{}\");", childTable));
		if (fkStmt.Fail()) continue;
		while (fkStmt.Step() == SQLITE_ROW) {
			if (fkStmt.GetStringFromColumnIndex(2) == parentTable)
				dependents.push_back({childTable, fkStmt.GetStringFromColumnIndex(3)});
		}
	}

	if (!ExecStatement("SAVEPOINT DeleteItemCascade")) {
		Out("Failed to open savepoint while deleting {} id {}", parentTable, id);
		return SqlDb::Response::Failed;
	}

	// Hashes of blobs the deleted rows referenced; GC'd only after every delete lands so the orphan
	// check in GarbageCollectBlobIfOrphaned sees the final state of the database.
	std::set<std::string> touchedBlobHashes;
	CollectRowBlobHashes(parentTable, "Id", id, touchedBlobHashes);

	bool ok = true;

	// Delete dependents first (one level deep, which covers the current schema: all dependents are
	// leaf detail/junction tables). A self-referencing or many-column dependent simply yields several
	// entries here and each is cleared independently.
	for (const Dependent &dep : dependents) {
		CollectRowBlobHashes(dep.table, dep.column, id, touchedBlobHashes);

		Statement del = PrepareStatement(std::format("DELETE FROM \"{}\" WHERE \"{}\" = ?;", dep.table, dep.column));
		if (del.Fail()) { ok = false; break; }
		del.Bind(1, id);
		if (del.Step() != SQLITE_DONE) {
			Out("Failed to delete dependents from {} for {} id {}: \"{}\"", dep.table, parentTable, id, GetLastErrorMsg());
			ok = false;
			break;
		}
	}

	if (ok) {
		Statement del = PrepareStatement(std::format("DELETE FROM \"{}\" WHERE Id = ?;", parentTable));
		if (del.Fail()) {
			ok = false;
		} else {
			del.Bind(1, id);
			if (del.Step() != SQLITE_DONE) {
				Out("Failed to delete {} id {}: \"{}\"", parentTable, id, GetLastErrorMsg());
				ok = false;
			}
		}
	}

	if (!ok) {
		ExecStatement("ROLLBACK TO DeleteItemCascade");
		ExecStatement("RELEASE DeleteItemCascade");
		return SqlDb::Response::Failed;
	}

	if (!ExecStatement("RELEASE DeleteItemCascade")) {
		Out("Failed to release savepoint after deleting {} id {}", parentTable, id);
		return SqlDb::Response::Failed;
	}

	for (const std::string &hash : touchedBlobHashes)
		GarbageCollectBlobIfOrphaned(hash);

	MarkDirty();
	return SqlDb::Response::Success;
}

bool EmuDb::DoesItemExist(ItemType type, int64_t id) {
    if (Fail()) return false;

    std::string tableName = GetTableNameFromItemType(type);

    Statement stmt = PrepareStatement("SELECT Id FROM \"" + tableName + "\" WHERE Id = ?;");
    stmt.Bind(1, id);
    return stmt.Step() == SQLITE_ROW;
}

SqlDb::Response EmuDb::ExportItem(ItemType type, int64_t id, ItemSnapshot *out) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;
	if (out == nullptr) return SqlDb::Response::Failed;

	const std::string parentTable = GetTableNameFromItemType(type);
	if (!DoesItemExist(type, id))
		return SqlDb::Response::NotFound;

	ItemSnapshot snap;
	snap.Type = type;
	snap.Id = id;

	// The parent row (Tables[0]).
	{
		Statement stmt = PrepareStatement(std::format("SELECT * FROM \"{}\" WHERE Id = ?;", parentTable));
		if (stmt.Fail()) return SqlDb::Response::Failed;
		stmt.Bind(1, id);
		ItemSnapshot::TableData td;
		td.Table = parentTable;
		while (stmt.Step() == SQLITE_ROW)
			td.Rows.push_back(stmt.GetColumns());
		snap.Tables.push_back(std::move(td));
	}

	// Dependent rows, discovered from the live schema's foreign keys exactly like DeleteItem's
	// cascade (one level deep, which covers every detail/junction table in the current schema).
	struct Dependent { std::string table; std::string column; };
	std::vector<Dependent> dependents;
	for (const std::string &childTable : GetTableNames()) {
		if (childTable == parentTable) continue;
		Statement fkStmt = PrepareStatement(std::format("PRAGMA foreign_key_list(\"{}\");", childTable));
		if (fkStmt.Fail()) continue;
		while (fkStmt.Step() == SQLITE_ROW) {
			if (fkStmt.GetStringFromColumnIndex(2) == parentTable)
				dependents.push_back({childTable, fkStmt.GetStringFromColumnIndex(3)});
		}
	}

	for (const Dependent &dep : dependents) {
		Statement stmt = PrepareStatement(std::format("SELECT * FROM \"{}\" WHERE \"{}\" = ?;", dep.table, dep.column));
		if (stmt.Fail()) continue;
		stmt.Bind(1, id);
		ItemSnapshot::TableData td;
		td.Table = dep.table;
		while (stmt.Step() == SQLITE_ROW)
			td.Rows.push_back(stmt.GetColumns());
		if (!td.Rows.empty())
			snap.Tables.push_back(std::move(td));
	}

	// Gather every content-addressed blob the captured rows reference, then read its raw stored
	// bytes so the copy is fully self-contained.
	std::set<std::string> hashes;
	for (const ItemSnapshot::TableData &td : snap.Tables) {
		std::vector<std::string> blobCols = GetBlobHashColumns(td.Table);
		if (blobCols.empty()) continue;
		for (const SqlRow &row : td.Rows) {
			for (const SqlColumn &col : row) {
				if (std::find(blobCols.begin(), blobCols.end(), col.first) == blobCols.end()) continue;
				if (const auto *hash = std::get_if<std::string>(&col.second)) {
					if (!hash->empty()) hashes.insert(*hash);
				}
			}
		}
	}

	for (const std::string &hash : hashes) {
		Statement stmt = PrepareStatement("SELECT Blob FROM BlobStorage WHERE Hash = ?;");
		if (stmt.Fail()) return SqlDb::Response::Failed;
		stmt.Bind(1, hash);
		if (stmt.Step() == SQLITE_ROW)
			snap.Blobs.push_back({hash, stmt.GetBlobFromColumnIndex(0)});
	}

	*out = std::move(snap);
	return SqlDb::Response::Success;
}

bool EmuDb::InsertRawRow(const std::string &table, const SqlRow &row, const std::set<std::string> &existingColumns) {
	SqlRow kept;
	if (!existingColumns.empty()) {
		for (const SqlColumn &col : row)
			if (existingColumns.count(col.first))
				kept.push_back(col);
	} else {
		kept = row;
	}
	if (kept.empty())
		return true;

	std::string stmtStr = "INSERT INTO \"" + table + "\" (";
	for (size_t i = 0; i < kept.size(); i++)
		stmtStr += "\"" + kept[i].first + "\"" + (i + 1 != kept.size() ? ", " : "");
	stmtStr += ") VALUES (";
	for (size_t i = 0; i < kept.size(); i++)
		stmtStr += std::string("?") + (i + 1 != kept.size() ? ", " : ")");
	stmtStr += ";";

	Statement stmt = PrepareStatement(stmtStr);
	if (stmt.Fail())
		return false;
	for (size_t i = 0; i < kept.size(); i++)
		stmt.Bind(static_cast<int>(i + 1), kept[i].second);
	return stmt.Step() == SQLITE_DONE;
}

SqlDb::Response EmuDb::ImportItem(const ItemSnapshot &snapshot, bool overwrite) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;
	if (snapshot.Tables.empty())
		return SqlDb::Response::DidNothing;

	if (DoesItemExist(snapshot.Type, snapshot.Id)) {
		if (!overwrite)
			return SqlDb::Response::ConstraintViolation;
		SqlDb::Response del = DeleteItem(snapshot.Type, snapshot.Id);
		if (del != SqlDb::Response::Success)
			return del;
	}

	if (!ExecStatement("SAVEPOINT ImportItem")) {
		Out("Failed to open savepoint while importing item id {}", snapshot.Id);
		return SqlDb::Response::Failed;
	}

	bool ok = true;

	// Blobs first so the row hash references resolve. INSERT OR IGNORE because the target may
	// already hold a blob with the same content-addressed hash.
	for (const auto &[hash, bytes] : snapshot.Blobs) {
		Statement stmt = PrepareStatement("INSERT OR IGNORE INTO BlobStorage (Hash, Blob) VALUES (?, ?);");
		if (stmt.Fail()) { ok = false; break; }
		stmt.Bind(1, hash);
		stmt.Bind(2, bytes);
		if (stmt.Step() != SQLITE_DONE) { ok = false; break; }
	}

	if (ok) {
		for (const ItemSnapshot::TableData &td : snapshot.Tables) {
			std::set<std::string> existing = GetColumnNames(td.Table);
			for (const SqlRow &row : td.Rows) {
				if (!InsertRawRow(td.Table, row, existing)) { ok = false; break; }
			}
			if (!ok) break;
		}
	}

	if (!ok) {
		ExecStatement("ROLLBACK TO ImportItem");
		ExecStatement("RELEASE ImportItem");
		Out("Failed to import item id {}: \"{}\"", snapshot.Id, GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}

	if (!ExecStatement("RELEASE ImportItem")) {
		Out("Failed to release savepoint after importing item id {}", snapshot.Id);
		return SqlDb::Response::Failed;
	}

	MarkDirty();
	return SqlDb::Response::Success;
}

void EmuDb::ReassignSnapshotId(ItemSnapshot &snapshot, int64_t newId) {
	if (snapshot.Tables.empty() || newId == snapshot.Id)
		return;

	const int64_t oldId = snapshot.Id;
	const std::string parentTable = snapshot.Tables.front().Table;

	// A SqlValue carrying the id may be stored as int or int64; treat both as the same id.
	auto holdsOldId = [oldId](const SqlValue &value) {
		if (const auto *v = std::get_if<int64_t>(&value)) return *v == oldId;
		if (const auto *v = std::get_if<int>(&value)) return static_cast<int64_t>(*v) == oldId;
		return false;
	};

	// Parent row: its primary key Id column.
	for (SqlRow &row : snapshot.Tables.front().Rows) {
		for (SqlColumn &col : row) {
			if (col.first == "Id" && holdsOldId(col.second))
				col.second = newId;
		}
	}

	// Dependent rows: only the columns the live schema declares as foreign keys onto the parent
	// table (so e.g. a junction row's other foreign key is left untouched).
	for (size_t i = 1; i < snapshot.Tables.size(); i++) {
		ItemSnapshot::TableData &td = snapshot.Tables[i];

		std::set<std::string> refCols;
		Statement fkStmt = PrepareStatement(std::format("PRAGMA foreign_key_list(\"{}\");", td.Table));
		if (!fkStmt.Fail()) {
			while (fkStmt.Step() == SQLITE_ROW) {
				if (fkStmt.GetStringFromColumnIndex(2) == parentTable)
					refCols.insert(fkStmt.GetStringFromColumnIndex(3));
			}
		}
		if (refCols.empty())
			continue;

		for (SqlRow &row : td.Rows) {
			for (SqlColumn &col : row) {
				if (refCols.count(col.first) && holdsOldId(col.second))
					col.second = newId;
			}
		}
	}

	snapshot.Id = newId;
}

SqlDb::Response EmuDb::AttachDataToAsset(int64_t id, int version, const std::vector<unsigned char> &data) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	std::string hashStr;
	SqlDb::Response res = AddBlob(data, &hashStr);
	if (res != SqlDb::Response::Success && res != SqlDb::Response::DidNothing) {
		Out("Failed to attach data to asset id {} because the blob could not be added to the database", id);
		return SqlDb::Response::Failed;
	}

    return AttachBlobHashToAsset(id, version,  hashStr);
}

void EmuDb::GarbageCollectBlobIfOrphaned(const std::string &hash) {
	if (hash.empty()) return;

	static constexpr const char* kRefs[][2] = {
		{"AssetData", "DataHash"},
		{"AssetData", "AutogeneratedThumbnailHash"},
		{"AssetPlaceThumbnail", "AutogeneratedThumbnailHash"},
		{"User", "HeadshotThumbnailHash"},
		{"User", "BustThumbnailHash"},
		{"User", "ProfilePictureHash"},
	};
	for (const auto &ref : kRefs) {
		Statement stmt = PrepareStatement(std::format("SELECT 1 FROM {} WHERE {} = ? LIMIT 1;", ref[0], ref[1]));
		if (stmt.Fail()) return;
		stmt.Bind(1, hash);
		if (stmt.Step() == SQLITE_ROW)
			return;
	}

	Statement del = PrepareStatement("DELETE FROM BlobStorage WHERE Hash = ?;");
	if (del.Fail()) return;
	del.Bind(1, hash);
	del.Step();
}

SqlDb::Response EmuDb::DetachDataFromAsset(int64_t id, int version) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	if (version <= 0) {
		Statement maxStmt = PrepareStatement("SELECT MAX(Version) FROM AssetData WHERE Id = ?;");
		CHECK_STMT(maxStmt)
		maxStmt.Bind(1, id);
		if (maxStmt.Step() != SQLITE_ROW || maxStmt.IsColumnIndexNull(0))
			return SqlDb::Response::NotFound;
		version = maxStmt.GetIntFromColumnIndex(0);
	}

	std::string hash;
	{
		Statement hashStmt = PrepareStatement("SELECT DataHash FROM AssetData WHERE Id = ? AND Version = ?;");
		CHECK_STMT(hashStmt)
		hashStmt.Bind(1, id);
		hashStmt.Bind(2, version);
		if (hashStmt.Step() != SQLITE_ROW)
			return SqlDb::Response::NotFound;
		hash = hashStmt.GetStringFromColumnIndex(0);
	}

	Statement delStmt = PrepareStatement("DELETE FROM AssetData WHERE Id = ? AND Version = ?;");
	CHECK_STMT(delStmt)
	delStmt.Bind(1, id);
	delStmt.Bind(2, version);
	if (delStmt.Step() != SQLITE_DONE) {
		Out("Failed to detach data v{} from asset id {}. Message: \"{}\"", version, id, GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}

	GarbageCollectBlobIfOrphaned(hash);
	MarkDirty();
	return SqlDb::Response::Success;
}

static std::function<void(EmuDb *, int64_t)> sAssetDataAttachedHook;
static std::function<SqlDb::Response(EmuDb *, int64_t)> sThumbnailRenderer;

void EmuDb::SetAssetDataAttachedHook(std::function<void(EmuDb *, int64_t)> hook) {
    sAssetDataAttachedHook = std::move(hook);
}

void EmuDb::SetThumbnailRenderer(std::function<SqlDb::Response(EmuDb *, int64_t)> renderer) {
    sThumbnailRenderer = std::move(renderer);
}

SqlDb::Response EmuDb::AttachBlobHashToAsset(int64_t id, int version, const std::string &hash) {
    const SqlDb::Response res = AttachBlobHashToAssetUnhooked(id, version, hash);
    if (res == SqlDb::Response::Success && sAssetDataAttachedHook)
        sAssetDataAttachedHook(this, id);
    return res;
}

bool EmuDb::HasThumbnail(int64_t id) {
    if (Fail()) return false;
    static constexpr const char *kQueries[] = {
        "SELECT 1 FROM Asset WHERE Id = ? AND ImageId IS NOT NULL AND ImageId != 0 LIMIT 1;",
        "SELECT 1 FROM AssetData WHERE Id = ? AND AutogeneratedThumbnailHash IS NOT NULL LIMIT 1;",
        "SELECT 1 FROM AssetPlaceThumbnail WHERE Id = ? LIMIT 1;",
    };
    for (const char *query : kQueries) {
        Statement stmt = PrepareStatement(query);
        if (stmt.Fail())
            continue;
        stmt.Bind(1, id);
        if (stmt.Step() == SQLITE_ROW)
            return true;
    }
    return false;
}

SqlDb::Response EmuDb::AttachBlobHashToAssetUnhooked(int64_t id, int version, const std::string &hash) {
    if (version > 0) {
		Statement checkStmt = PrepareStatement("SELECT * FROM AssetData WHERE Id = ? AND Version = ?;");
		CHECK_STMT(checkStmt)
		checkStmt.Bind(1, id);
		checkStmt.Bind(2, version);
		int checkStmtRes = checkStmt.Step();
		if (checkStmtRes == SQLITE_ROW) {
			Statement updateStmt = PrepareStatement("UPDATE AssetData SET DataHash = ? WHERE Id = ? AND Version = ?;");
			CHECK_STMT(updateStmt)
			updateStmt.Bind(1, hash);
			updateStmt.Bind(2, id);
			updateStmt.Bind(3, version);
			if (updateStmt.Step() != SQLITE_DONE) {
				Out("Failed to attach data to asset id {} because updating the hash {} failed. Message: \"{}\"", id, hash, GetLastErrorMsg());
				return SqlDb::Response::Failed;
			}
			return SqlDb::Response::Success;
		} else if (checkStmtRes != SQLITE_DONE) {
			Out("Failed to attach data to asset id {} because checking the hash {} failed. Message: \"{}\"", id, hash, GetLastErrorMsg());
			return SqlDb::Response::Failed;
		}
	}

	// if version is set to 0 or lower, this means that the guy who ran the function wants to create a newer version instead of overwriting an existing one.
	// so get the maximum version that is in the database and increment it by 1 to get a newer version.
	if (version <= 0) {
		Statement highestVerStmt = PrepareStatement("SELECT MAX(Version) FROM AssetData WHERE Id = ?;");
		CHECK_STMT(highestVerStmt)
		highestVerStmt.Bind(1, id);
		if (highestVerStmt.Step() == SQLITE_ROW) {
			version = highestVerStmt.GetIntFromColumnIndex(0) + 1;
		} else {
			Out("Failed to attach data to asset id {} because the latest version could not be retrieved.", id);
			return SqlDb::Response::Failed;
		}
	}

	// if an entry does not exist in database, just insert a new one
	Statement stmt = PrepareStatement("INSERT INTO AssetData (Id, Version, DataHash) VALUES (?, ?, ?);");
	CHECK_STMT(stmt)
	stmt.Bind(1, id);
	stmt.Bind(2, version);
	stmt.Bind(3, hash);
	if (stmt.Step() != SQLITE_DONE) {
		Out("Failed to attach data to asset id {} because inserting the hash {} failed. Message: \"{}\"", id, hash, GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}
	return SqlDb::Response::Success;
}

SqlDb::Response EmuDb::DetachBlobHashFromAsset(int64_t id, int version, const std::string &hash) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	// version > 0 detaches that specific version; version <= 0 detaches every version of this
	// asset that points at the given hash.
	std::string stmtStr = "DELETE FROM AssetData WHERE Id = ? AND DataHash = ?";
	if (version > 0) stmtStr += " AND Version = ?;";
	else stmtStr += ";";

	Statement stmt = PrepareStatement(stmtStr);
	CHECK_STMT(stmt)
	stmt.Bind(1, id);
	stmt.Bind(2, hash);
	if (version > 0) stmt.Bind(3, version);

	if (stmt.Step() != SQLITE_DONE) {
		Out("Failed to detach hash {} from asset id {}. Message: \"{}\"", hash, id, GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}
	if (sqlite3_changes(mDb) == 0)
		return SqlDb::Response::NotFound;

	GarbageCollectBlobIfOrphaned(hash);
	MarkDirty();
	return SqlDb::Response::Success;
}

SqlDb::Response EmuDb::AttachThumbnailDataToAsset(int64_t id, const std::vector<unsigned char> &data) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	std::string hashStr;
	SqlDb::Response res = AddBlob(data, &hashStr);
	if (res != SqlDb::Response::Success && res != SqlDb::Response::DidNothing) {
		Out("Failed to attach thumbnail to asset id {} because the blob could not be added", id);
		return SqlDb::Response::Failed;
	}

	// Attach to the latest data version so RetrieveImageData (which reads the newest version) finds it.
	Statement stmt = PrepareStatement(
		"UPDATE AssetData SET AutogeneratedThumbnailHash = ? "
		"WHERE Id = ? AND Version = (SELECT MAX(Version) FROM AssetData WHERE Id = ?);");
	CHECK_STMT(stmt)
	stmt.Bind(1, hashStr);
	stmt.Bind(2, id);
	stmt.Bind(3, id);
	if (stmt.Step() != SQLITE_DONE) {
		Out("Failed to attach thumbnail to asset id {}. Message: \"{}\"", id, GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}

	// The UPDATE matches nothing when the asset has no data version yet (a metadata-only backup, or
	// the asset binary couldn't be downloaded). Create a thumbnail-only version so previews still
	// resolve through RetrieveImageData's AutogeneratedThumbnailHash lookup.
	if (sqlite3_changes(mDb) == 0) {
		Statement ins = PrepareStatement(
			"INSERT INTO AssetData (Id, Version, AutogeneratedThumbnailHash) VALUES (?, 1, ?);");
		CHECK_STMT(ins)
		ins.Bind(1, id);
		ins.Bind(2, hashStr);
		if (ins.Step() != SQLITE_DONE) {
			Out("Failed to create thumbnail-only data row for asset id {}. Message: \"{}\"", id, GetLastErrorMsg());
			return SqlDb::Response::Failed;
		}
	}
	return SqlDb::Response::Success;
}

SqlDb::Response EmuDb::UpsertAuxAssetRow(const std::string &table, int64_t id, const SqlRow &row) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	std::string columns = "Id";
	std::string placeholders = "?";
	std::string updates;
	SqlRow fields;
	for (const auto &col : row) {
		if (col.first == "Id") continue; // Id always comes from the id parameter
		fields.push_back(col);
		columns += ", " + col.first;
		placeholders += ", ?";
		if (!updates.empty()) updates += ", ";
		updates += col.first + " = excluded." + col.first;
	}

	// Nothing but the key to write: just make sure the record exists.
	if (fields.empty()) {
		Statement stmt = PrepareStatement(std::format("INSERT OR IGNORE INTO {} (Id) VALUES (?);", table));
		CHECK_STMT(stmt)
		stmt.Bind(1, id);
		if (stmt.Step() != SQLITE_DONE) return SqlDb::Response::Failed;
		MarkDirty();
		return SqlDb::Response::Success;
	}

	// UPSERT: insert a fresh row, or fold the new values into the existing one (keyed by Id).
	std::string stmtStr = std::format(
		"INSERT INTO {} ({}) VALUES ({}) ON CONFLICT(Id) DO UPDATE SET {};",
		table, columns, placeholders, updates);

	Statement stmt = PrepareStatement(stmtStr);
	CHECK_STMT(stmt)
	stmt.Bind(1, id);
	for (size_t i = 0; i < fields.size(); i++)
		stmt.Bind(static_cast<int>(i) + 2, fields.at(i).second);

	switch (stmt.Step()) {
	default: return SqlDb::Response::Failed;
	case SQLITE_DONE: MarkDirty(); return SqlDb::Response::Success;
	case SQLITE_BUSY: return SqlDb::Response::Busy;
	case SQLITE_MISUSE: return SqlDb::Response::Misuse;
	case SQLITE_CONSTRAINT: return SqlDb::Response::ConstraintViolation;
	}
}

SqlDb::Response EmuDb::RetrieveDecodedAssetData(int64_t id, int version, std::vector<unsigned char> *dataOutput, std::string *hashOutput) {
	SqlDb::Response res = RetrieveAssetData(id, version, dataOutput, hashOutput);
	if (res == SqlDb::Response::Success && dataOutput != nullptr)
		GunzipIfNeeded(*dataOutput);
	return res;
}

SqlDb::Response EmuDb::DetachAuxAssetRow(const std::string &table, int64_t id, const SqlRow &row) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	// An empty row removes the whole auxiliary record; a non-empty row instead blanks just the
	// named columns (leaving the record and its other fields intact).
	std::string sets;
	for (const auto &col : row) {
		if (col.first == "Id") continue;
		if (!sets.empty()) sets += ", ";
		sets += col.first + " = NULL";
	}

	std::string stmtStr = sets.empty()
		? std::format("DELETE FROM {} WHERE Id = ?;", table)
		: std::format("UPDATE {} SET {} WHERE Id = ?;", table, sets);

	Statement stmt = PrepareStatement(stmtStr);
	CHECK_STMT(stmt)
	stmt.Bind(1, id);

	switch (stmt.Step()) {
	default: return SqlDb::Response::Failed;
	case SQLITE_DONE:
		MarkDirty();
		return sqlite3_changes(mDb) > 0 ? SqlDb::Response::Success : SqlDb::Response::NotFound;
	case SQLITE_BUSY: return SqlDb::Response::Busy;
	case SQLITE_MISUSE: return SqlDb::Response::Misuse;
	}
}

SqlDb::Response EmuDb::AttachHistoricalDataToAsset(int64_t id, SqlRow row) {
	return UpsertAuxAssetRow("AssetHistorical", id, row);
}

SqlDb::Response EmuDb::DetachHistoricalDataFromAsset(int64_t id, SqlRow row) {
	return DetachAuxAssetRow("AssetHistorical", id, row);
}

SqlDb::Response EmuDb::AttachMicrotransactionDataToAsset(int64_t id, SqlRow row) {
	return UpsertAuxAssetRow("AssetMicrotransaction", id, row);
}

SqlDb::Response EmuDb::DetachMicrotransactionDataFromAsset(int64_t id, SqlRow row) {
	return DetachAuxAssetRow("AssetMicrotransaction", id, row);
}

SqlDb::Response EmuDb::AddThumbnailToPlace(int64_t id, int64_t imageId) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	// (Id, Thumbnail) is the composite key (v14); OR IGNORE makes re-adding the same thumbnail a
	// no-op. A bad imageId trips the Thumbnail->Asset(Id) foreign key (FKs ignore OR IGNORE).
	Statement stmt = PrepareStatement("INSERT OR IGNORE INTO AssetPlaceThumbnail (Id, Thumbnail) VALUES (?, ?);");
	CHECK_STMT(stmt)
	stmt.Bind(1, id);
	stmt.Bind(2, imageId);

	switch (stmt.Step()) {
	default: return SqlDb::Response::Failed;
	case SQLITE_DONE:
		MarkDirty();
		return sqlite3_changes(mDb) > 0 ? SqlDb::Response::Success : SqlDb::Response::DidNothing;
	case SQLITE_BUSY: return SqlDb::Response::Busy;
	case SQLITE_MISUSE: return SqlDb::Response::Misuse;
	case SQLITE_CONSTRAINT: return SqlDb::Response::ConstraintViolation;
	}
}

SqlDb::Response EmuDb::AddPlaceholderThumbnailToPlace(int64_t id, const std::vector<unsigned char> &data) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	std::string hashStr;
	SqlDb::Response res = AddBlob(data, &hashStr);
	if (res != SqlDb::Response::Success && res != SqlDb::Response::DidNothing) {
		Out("Failed to store placeholder carousel thumbnail for place id {} because the blob could not be added", id);
		return SqlDb::Response::Failed;
	}

	// A default placeholder carousel image has no backing Image asset, so it can't sit in the Thumbnail
	// column. Store the blob in AutogeneratedThumbnailHash and key the row on the place's own id, so
	// there is exactly one placeholder row per place (OR REPLACE keeps it fresh on re-backup). The
	// place-thumbnail reader treats any row with AutogeneratedThumbnailHash set as a wide placeholder.
	Statement stmt = PrepareStatement(
		"INSERT OR REPLACE INTO AssetPlaceThumbnail (Id, Thumbnail, AutogeneratedThumbnailHash) VALUES (?, ?, ?);");
	CHECK_STMT(stmt)
	stmt.Bind(1, id);
	stmt.Bind(2, id);
	stmt.Bind(3, hashStr);
	if (stmt.Step() != SQLITE_DONE) {
		Out("Failed to store placeholder carousel thumbnail for place id {}. Message: \"{}\"", id, GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}
	MarkDirty();
	return SqlDb::Response::Success;
}

SqlDb::Response EmuDb::RemoveThumbnailFromPlace(int64_t id, int64_t imageId) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	Statement stmt = PrepareStatement("DELETE FROM AssetPlaceThumbnail WHERE Id = ? AND Thumbnail = ?;");
	CHECK_STMT(stmt)
	stmt.Bind(1, id);
	stmt.Bind(2, imageId);

	switch (stmt.Step()) {
	default: return SqlDb::Response::Failed;
	case SQLITE_DONE:
		MarkDirty();
		return sqlite3_changes(mDb) > 0 ? SqlDb::Response::Success : SqlDb::Response::NotFound;
	case SQLITE_BUSY: return SqlDb::Response::Busy;
	case SQLITE_MISUSE: return SqlDb::Response::Misuse;
	}
}

SqlDb::Response EmuDb::RenderThumbnailForAsset(int64_t id, int version) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	if (!DoesItemExist(ItemType::Asset, id)) {
		Out("Cannot render thumbnail for asset id {}: asset does not exist", id);
		return SqlDb::Response::NotFound;
	}

	if (!sThumbnailRenderer) {
		Out("Cannot render thumbnail for asset id {}: no renderer is installed", id);
		return SqlDb::Response::Failed;
	}
	(void)version; // the renderer always draws the latest version, which is what thumbnails show
	return sThumbnailRenderer(this, id);
}

SqlDb::Response EmuDb::RetrieveAssetDataHash(int64_t id, int version,
                                             std::string *hashOutput) {
    if (Fail()) return SqlDb::Response::DatabaseFailed;
    if (hashOutput == nullptr)
        return SqlDb::Response::Misuse;
    hashOutput->clear();

    Statement checkAssetExistsStmt = PrepareStatement("SELECT Id FROM Asset WHERE Id = ?;");
    CHECK_STMT(checkAssetExistsStmt);
    checkAssetExistsStmt.Bind(1, id);
    if (checkAssetExistsStmt.Step() != SQLITE_ROW)
        return SqlDb::Response::NotFound;

    std::string stmtStr = "SELECT DataHash FROM AssetData WHERE Id = ?";
    if (version > 0)
        stmtStr += " AND Version = ?;";
    else
        stmtStr += " ORDER BY Version DESC LIMIT 1;";

    Statement getHashStmt = PrepareStatement(stmtStr);
    CHECK_STMT(getHashStmt)
    getHashStmt.Bind(1, id);
    if (version > 0)
        getHashStmt.Bind(2, version);

    const int result = getHashStmt.Step();
    if (result != SQLITE_ROW && result != SQLITE_DONE)
        return SqlDb::Response::Failed;
    if (result != SQLITE_ROW)
        return SqlDb::Response::MissingBlob;

    *hashOutput = getHashStmt.GetStringFromColumnIndex(0);
    if (hashOutput->empty())
        return SqlDb::Response::MissingBlob;

    Statement blobExistsStmt =
        PrepareStatement("SELECT 1 FROM BlobStorage WHERE Hash = ? LIMIT 1;");
    CHECK_STMT(blobExistsStmt)
    blobExistsStmt.Bind(1, *hashOutput);
    const int blobExistsResult = blobExistsStmt.Step();
    if (blobExistsResult == SQLITE_ROW)
        return SqlDb::Response::Success;
    return blobExistsResult == SQLITE_DONE
        ? SqlDb::Response::MissingBlob
        : SqlDb::Response::Failed;
}

SqlDb::Response EmuDb::RetrieveAssetData(int64_t id, int version,
                                         std::vector<unsigned char> *dataOutput,
                                         std::string *hashOutput) {
    std::string hash;
    const SqlDb::Response hashResult = RetrieveAssetDataHash(id, version, &hash);
    if (hashResult != SqlDb::Response::Success)
        return hashResult;
    if (hashOutput != nullptr)
        *hashOutput = hash;

    Statement blobStmt = PrepareStatement("SELECT Blob FROM BlobStorage WHERE Hash = ?");
    CHECK_STMT(blobStmt)
    blobStmt.Bind(1, hash);

    const int blobResult = blobStmt.Step();
    if (blobResult != SQLITE_ROW && blobResult != SQLITE_DONE)
        return SqlDb::Response::Failed;
    if (blobResult != SQLITE_ROW)
        return SqlDb::Response::MissingBlob;

    std::vector<unsigned char> data = blobStmt.GetBlobFromColumnIndex(0);
    if (IsZstdCompressed(data)) {
        const unsigned long long decompressedSize =
            ZSTD_getFrameContentSize(data.data(), data.size());
        if (decompressedSize == ZSTD_CONTENTSIZE_ERROR ||
            decompressedSize == ZSTD_CONTENTSIZE_UNKNOWN ||
            decompressedSize >= 2147483648ULL ||
            decompressedSize > std::numeric_limits<size_t>::max()) {
            return SqlDb::Response::BlobDecompressionFailed;
        }

        std::vector<unsigned char> decompressed(decompressedSize);
        const size_t result = ZSTD_decompress(
            decompressed.data(), decompressed.size(), data.data(), data.size());
        if (ZSTD_isError(result) || result != decompressed.size())
            return SqlDb::Response::BlobDecompressionFailed;
        data = std::move(decompressed);
    }

    if (dataOutput != nullptr)
        *dataOutput = std::move(data);
    return SqlDb::Response::Success;
}

SqlDb::Response EmuDb::AddPlaceToUniverse(int64_t universeId, int64_t placeId) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	Statement stmt = PrepareStatement("INSERT OR IGNORE INTO UniversePlace (Id, PlaceId) VALUES (?, ?);");
	CHECK_STMT(stmt)
	stmt.Bind(1, universeId);
	stmt.Bind(2, placeId);

	switch (stmt.Step()) {
	default: return SqlDb::Response::Failed;
	case SQLITE_DONE:
		MarkDirty();
		return sqlite3_changes(mDb) > 0 ? SqlDb::Response::Success : SqlDb::Response::DidNothing;
	case SQLITE_BUSY: return SqlDb::Response::Busy;
	case SQLITE_MISUSE: return SqlDb::Response::Misuse;
	case SQLITE_CONSTRAINT: return SqlDb::Response::ConstraintViolation;
	}
}

SqlDb::Response EmuDb::RemovePlaceFromUniverse(int64_t universeId, int64_t placeId) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	Statement stmt = PrepareStatement("DELETE FROM UniversePlace WHERE Id = ? AND PlaceId = ?;");
	CHECK_STMT(stmt)
	stmt.Bind(1, universeId);
	stmt.Bind(2, placeId);

	switch (stmt.Step()) {
	default: return SqlDb::Response::Failed;
	case SQLITE_DONE:
		MarkDirty();
		return sqlite3_changes(mDb) > 0 ? SqlDb::Response::Success : SqlDb::Response::NotFound;
	case SQLITE_BUSY: return SqlDb::Response::Busy;
	case SQLITE_MISUSE: return SqlDb::Response::Misuse;
	}
}

std::optional<int> EmuDb::GetLatestAssetVersion(int64_t id) {
    if (Fail()) return std::nullopt;
    Statement stmt = PrepareStatement("SELECT MAX(Version) FROM AssetData WHERE Id = ?;");
    if (stmt.Fail()) return std::nullopt;
    stmt.Bind(1, id);
    if (stmt.Step() != SQLITE_ROW || stmt.IsColumnIndexNull(0))
        return std::nullopt;
    return stmt.GetIntFromColumnIndex(0);
}

std::optional<int64_t> EmuDb::GetUniverseIdForPlace(int64_t placeId) {
	if (Fail()) return std::nullopt;

	// A place can belong to a universe explicitly, via the UniversePlace junction table...
	{
		Statement stmt = PrepareStatement("SELECT Id FROM UniversePlace WHERE PlaceId = ? LIMIT 1;");
		if (!stmt.Fail()) {
			stmt.Bind(1, placeId);
			if (stmt.Step() == SQLITE_ROW)
				return stmt.GetInt64FromColumnIndex(0);
		}
	}

	// ...or by being the start (root) place of a universe.
	{
		Statement stmt = PrepareStatement("SELECT Id FROM Universe WHERE StartPlaceId = ? LIMIT 1;");
		if (!stmt.Fail()) {
			stmt.Bind(1, placeId);
			if (stmt.Step() == SQLITE_ROW)
				return stmt.GetInt64FromColumnIndex(0);
		}
	}

	return std::nullopt;
}

std::optional<int64_t> EmuDb::GetStartPlaceIdForUniverse(int64_t universeId) {
	if (Fail()) return std::nullopt;

	Statement stmt = PrepareStatement("SELECT StartPlaceId FROM Universe WHERE Id = ?;");
	if (stmt.Fail()) return std::nullopt;
	stmt.Bind(1, universeId);
	if (stmt.Step() == SQLITE_ROW && !stmt.IsColumnIndexNull(0))
		return stmt.GetInt64FromColumnIndex(0);
	return std::nullopt;
}

std::optional<int> EmuDb::GetUniverseAvatarType(int64_t universeId) {
	if (Fail()) return std::nullopt;
	
	Statement stmt = PrepareStatement("SELECT AvatarType FROM UniverseMisc WHERE Id = ?;");
	if (stmt.Fail()) return std::nullopt;
	stmt.Bind(1, universeId);
	if (stmt.Step() == SQLITE_ROW && !stmt.IsColumnIndexNull(0))
		return stmt.GetIntFromColumnIndex(0);
	return std::nullopt;
}

std::optional<bool> EmuDb::GetUniverseVoiceChatEnabled(int64_t universeId) {
	if (Fail()) return std::nullopt;
	Statement stmt = PrepareStatement(R"(
		SELECT COALESCE(UniverseMisc.VoiceChatEnabled, 1)
		FROM Universe
		LEFT JOIN UniverseMisc ON UniverseMisc.Id = Universe.Id
		WHERE Universe.Id = ?;
	)");
	if (stmt.Fail()) return std::nullopt;
	stmt.Bind(1, universeId);
	if (stmt.Step() == SQLITE_ROW)
		return stmt.GetIntFromColumnIndex(0) != 0;
	return std::nullopt;
}

std::optional<std::string> EmuDb::GetItemName(ItemType type, int64_t id) {
	if (Fail()) return std::nullopt;

	Statement stmt = PrepareStatement(std::format("SELECT Name FROM \"{}\" WHERE Id = ?;", GetTableNameFromItemType(type)));
	if (stmt.Fail()) return std::nullopt;
	stmt.Bind(1, id);
	if (stmt.Step() == SQLITE_ROW && !stmt.IsColumnIndexNull(0))
		return stmt.GetStringFromColumnIndex(0);
	return std::nullopt;
}

std::optional<int64_t> EmuDb::GetCreatorUserId(ItemType type, int64_t id) {
	if (Fail()) return std::nullopt;

	Statement stmt = PrepareStatement(std::format("SELECT UserId FROM \"{}\" WHERE Id = ?;", GetTableNameFromItemType(type)));
	if (stmt.Fail()) return std::nullopt;
	stmt.Bind(1, id);
	if (stmt.Step() == SQLITE_ROW && !stmt.IsColumnIndexNull(0))
		return stmt.GetInt64FromColumnIndex(0);
	return std::nullopt;
}

std::vector<int64_t> EmuDb::SearchAssetIds(Roblox::AssetType type, const std::string &keyword, int limit, int offset) {
	std::vector<int64_t> ids;
	if (Fail()) return ids;
	if (limit <= 0) limit = 30;
	if (offset < 0) offset = 0;

	std::string sql = "SELECT Id FROM Asset WHERE 1=1";
	if (type != Roblox::AssetType::None) sql += " AND Type = ?";
	if (!keyword.empty()) sql += " AND Name LIKE ?";
	sql += " ORDER BY Id DESC LIMIT ? OFFSET ?;";

	Statement stmt = PrepareStatement(sql);
	if (stmt.Fail()) return ids;

	int idx = 1;
	if (type != Roblox::AssetType::None) stmt.Bind(idx++, static_cast<int>(type));
	if (!keyword.empty()) stmt.Bind(idx++, "%" + keyword + "%");
	stmt.Bind(idx++, limit);
	stmt.Bind(idx++, offset);

	while (stmt.Step() == SQLITE_ROW)
		ids.push_back(stmt.GetInt64FromColumnIndex(0));
	return ids;
}

std::optional<EmuDb::AssetSummary> EmuDb::GetAssetSummary(int64_t id) {
	if (Fail()) return std::nullopt;

	Statement stmt = PrepareStatement("SELECT Id, Name, Description, Type, UserId, GroupId, Created, Updated FROM Asset WHERE Id = ?;");
	if (stmt.Fail()) return std::nullopt;
	stmt.Bind(1, id);
	if (stmt.Step() != SQLITE_ROW)
		return std::nullopt;

	AssetSummary summary;
	summary.Id = stmt.GetInt64FromColumnIndex(0);
	summary.Name = stmt.GetStringFromColumnIndex(1);
	summary.Description = stmt.IsColumnIndexNull(2) ? "" : stmt.GetStringFromColumnIndex(2);
	summary.Type = stmt.GetIntFromColumnIndex(3);
	if (!stmt.IsColumnIndexNull(4)) summary.UserId = stmt.GetInt64FromColumnIndex(4);
	if (!stmt.IsColumnIndexNull(5)) summary.GroupId = stmt.GetInt64FromColumnIndex(5);
	if (!stmt.IsColumnIndexNull(6)) summary.Created = stmt.GetInt64FromColumnIndex(6);
	if (!stmt.IsColumnIndexNull(7)) summary.Updated = stmt.GetInt64FromColumnIndex(7);
	return summary;
}

std::optional<EmuDb::AssetProductInfo> EmuDb::GetAssetProductInfo(int64_t id) {
	if (Fail()) return std::nullopt;

	Statement stmt = PrepareStatement(
		"SELECT a.Id, a.Name, a.Description, a.Type, a.UserId, a.GroupId, a.Created, a.Updated, "
		"a.ImageId, a.Public, h.IsNew, h.Sales, m.CurrencyType, m.Price, m.LimitedType, "
		"m.Remaining, a.MinimumMembershipLevel, a.ContentRatingTypeId "
		"FROM Asset a "
		"LEFT JOIN AssetHistorical h ON h.Id = a.Id "
		"LEFT JOIN AssetMicrotransaction m ON m.Id = a.Id "
		"WHERE a.Id = ?;");
	if (stmt.Fail()) return std::nullopt;
	stmt.Bind(1, id);
	if (stmt.Step() != SQLITE_ROW)
		return std::nullopt;

	AssetProductInfo info;
	info.Summary.Id = stmt.GetInt64FromColumnIndex(0);
	info.Summary.Name = stmt.GetStringFromColumnIndex(1);
	info.Summary.Description = stmt.IsColumnIndexNull(2) ? "" : stmt.GetStringFromColumnIndex(2);
	info.Summary.Type = stmt.GetIntFromColumnIndex(3);
	if (!stmt.IsColumnIndexNull(4)) info.Summary.UserId = stmt.GetInt64FromColumnIndex(4);
	if (!stmt.IsColumnIndexNull(5)) info.Summary.GroupId = stmt.GetInt64FromColumnIndex(5);
	if (!stmt.IsColumnIndexNull(6)) info.Summary.Created = stmt.GetInt64FromColumnIndex(6);
	if (!stmt.IsColumnIndexNull(7)) info.Summary.Updated = stmt.GetInt64FromColumnIndex(7);
	if (!stmt.IsColumnIndexNull(8)) info.ImageId = stmt.GetInt64FromColumnIndex(8);
	if (!stmt.IsColumnIndexNull(9)) info.Public = stmt.GetIntFromColumnIndex(9) != 0;
	if (!stmt.IsColumnIndexNull(10)) info.IsNew = stmt.GetIntFromColumnIndex(10) != 0;
	if (!stmt.IsColumnIndexNull(11)) info.Sales = stmt.GetInt64FromColumnIndex(11);
	if (!stmt.IsColumnIndexNull(12)) info.CurrencyType = stmt.GetIntFromColumnIndex(12);
	if (!stmt.IsColumnIndexNull(13)) info.Price = stmt.GetInt64FromColumnIndex(13);
	if (!stmt.IsColumnIndexNull(14)) info.LimitedType = stmt.GetIntFromColumnIndex(14);
	if (!stmt.IsColumnIndexNull(15)) info.Remaining = stmt.GetInt64FromColumnIndex(15);
	if (!stmt.IsColumnIndexNull(16)) info.MinimumMembershipLevel = stmt.GetIntFromColumnIndex(16);
	if (!stmt.IsColumnIndexNull(17)) info.ContentRatingTypeId = stmt.GetIntFromColumnIndex(17);
	return info;
}

std::vector<int64_t> EmuDb::ListUniverseIds(bool groupOwned, int limit, int offset) {
	std::vector<int64_t> ids;
	if (Fail()) return ids;
	if (limit <= 0) limit = 50;
	if (offset < 0) offset = 0;

	// No group (GroupId NULL or 0) => user-owned (creator:User); a real GroupId => group-owned
	// (creator:Team). Most preserved universes store 0 rather than NULL, so 0 must count as "no group".
	std::string sql = "SELECT Id FROM Universe WHERE ";
	sql += groupOwned ? "(GroupId IS NOT NULL AND GroupId <> 0)" : "(GroupId IS NULL OR GroupId = 0)";
	sql += " ORDER BY COALESCE(Created, 0) DESC, Id DESC LIMIT ? OFFSET ?;";

	Statement stmt = PrepareStatement(sql);
	if (stmt.Fail()) return ids;
	stmt.Bind(1, limit);
	stmt.Bind(2, offset);

	while (stmt.Step() == SQLITE_ROW)
		ids.push_back(stmt.GetInt64FromColumnIndex(0));
	return ids;
}

std::optional<EmuDb::UniverseSummary> EmuDb::GetUniverseSummary(int64_t id) {
	if (Fail()) return std::nullopt;

	// NB: the Universe table has no Description column (Id, Name, Created, Updated, StartPlaceId,
	// UserId, GroupId, Active, ...), so it isn't selected here.
	Statement stmt = PrepareStatement("SELECT Id, Name, StartPlaceId, UserId, GroupId, Created, Updated, Active FROM Universe WHERE Id = ?;");
	if (stmt.Fail()) return std::nullopt;
	stmt.Bind(1, id);
	if (stmt.Step() != SQLITE_ROW)
		return std::nullopt;

	UniverseSummary summary;
	summary.Id = stmt.GetInt64FromColumnIndex(0);
	if (!stmt.IsColumnIndexNull(1)) summary.Name = stmt.GetStringFromColumnIndex(1);
	if (!stmt.IsColumnIndexNull(2)) summary.StartPlaceId = stmt.GetInt64FromColumnIndex(2);
	if (!stmt.IsColumnIndexNull(3)) summary.UserId = stmt.GetInt64FromColumnIndex(3);
	if (!stmt.IsColumnIndexNull(4)) summary.GroupId = stmt.GetInt64FromColumnIndex(4);
	if (!stmt.IsColumnIndexNull(5)) summary.Created = stmt.GetInt64FromColumnIndex(5);
	if (!stmt.IsColumnIndexNull(6)) summary.Updated = stmt.GetInt64FromColumnIndex(6);
	if (!stmt.IsColumnIndexNull(7)) summary.Active = stmt.GetIntFromColumnIndex(7) != 0;
	return summary;
}

std::vector<int64_t> EmuDb::ListUniversePlaceIds(int64_t universeId) {
	std::vector<int64_t> ids;
	if (Fail()) return ids;

	// A stored 0 means "unset" here, same as NULL, so it is not a place id.
	{
		Statement stmt = PrepareStatement("SELECT StartPlaceId FROM Universe WHERE Id = ?;");
		if (!stmt.Fail()) {
			stmt.Bind(1, universeId);
			if (stmt.Step() == SQLITE_ROW && !stmt.IsColumnIndexNull(0)) {
				int64_t startPlaceId = stmt.GetInt64FromColumnIndex(0);
				if (startPlaceId != 0)
					ids.push_back(startPlaceId);
			}
		}
	}

	Statement stmt = PrepareStatement("SELECT PlaceId FROM UniversePlace WHERE Id = ? ORDER BY PlaceId;");
	if (stmt.Fail()) return ids;
	stmt.Bind(1, universeId);
	while (stmt.Step() == SQLITE_ROW) {
		if (stmt.IsColumnIndexNull(0)) continue;
		int64_t placeId = stmt.GetInt64FromColumnIndex(0);
		if (placeId == 0) continue;
		if (std::find(ids.begin(), ids.end(), placeId) == ids.end())
			ids.push_back(placeId);
	}
	return ids;
}

SqlDb::Response EmuDb::AddAssetLink(const std::string &table, int64_t ownerId, int64_t assetId) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	// BundleAsset, OutfitItem, and UserCharacterItem all share the (Id, AssetId) shape with a
	// composite primary key, so re-linking is a harmless no-op under OR IGNORE. A bad assetId (or
	// ownerId) trips the table's foreign keys, which OR IGNORE does not suppress.
	Statement stmt = PrepareStatement(std::format("INSERT OR IGNORE INTO {} (Id, AssetId) VALUES (?, ?);", table));
	CHECK_STMT(stmt)
	stmt.Bind(1, ownerId);
	stmt.Bind(2, assetId);

	switch (stmt.Step()) {
	default: return SqlDb::Response::Failed;
	case SQLITE_DONE:
		MarkDirty();
		return sqlite3_changes(mDb) > 0 ? SqlDb::Response::Success : SqlDb::Response::DidNothing;
	case SQLITE_BUSY: return SqlDb::Response::Busy;
	case SQLITE_MISUSE: return SqlDb::Response::Misuse;
	case SQLITE_CONSTRAINT: return SqlDb::Response::ConstraintViolation;
	}
}

SqlDb::Response EmuDb::RemoveAssetLink(const std::string &table, int64_t ownerId, int64_t assetId) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	Statement stmt = PrepareStatement(std::format("DELETE FROM {} WHERE Id = ? AND AssetId = ?;", table));
	CHECK_STMT(stmt)
	stmt.Bind(1, ownerId);
	stmt.Bind(2, assetId);

	switch (stmt.Step()) {
	default: return SqlDb::Response::Failed;
	case SQLITE_DONE:
		MarkDirty();
		return sqlite3_changes(mDb) > 0 ? SqlDb::Response::Success : SqlDb::Response::NotFound;
	case SQLITE_BUSY: return SqlDb::Response::Busy;
	case SQLITE_MISUSE: return SqlDb::Response::Misuse;
	}
}

SqlDb::Response EmuDb::AddAssetToBundle(int64_t bundleId, int64_t assetId) {
	return AddAssetLink("BundleAsset", bundleId, assetId);
}

SqlDb::Response EmuDb::RemoveAssetFromBundle(int64_t bundleId, int64_t assetId) {
	return RemoveAssetLink("BundleAsset", bundleId, assetId);
}

SqlDb::Response EmuDb::AddAssetToOutfit(int64_t outfitId, int64_t assetId) {
	return AddAssetLink("OutfitItem", outfitId, assetId);
}

SqlDb::Response EmuDb::RemoveAssetFromOutfit(int64_t outfitId, int64_t assetId) {
	return RemoveAssetLink("OutfitItem", outfitId, assetId);
}

SqlDb::Response EmuDb::AddAssetToUserCharacter(int64_t userId, int64_t assetId) {
	return AddAssetLink("UserCharacterItem", userId, assetId);
}

SqlDb::Response EmuDb::RemoveAssetFromUserCharacter(int64_t userId, int64_t assetId) {
	return RemoveAssetLink("UserCharacterItem", userId, assetId);
}

SqlDb::Response EmuDb::SetUserCharacterBodyColor(int64_t userId, int bodyPart, int color3) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	// (Id, BodyPart) is the composite primary key, so OR REPLACE updates an existing part's color.
	Statement stmt = PrepareStatement("INSERT OR REPLACE INTO UserCharacterBodyColor (Id, BodyPart, Color3) VALUES (?, ?, ?);");
	CHECK_STMT(stmt)
	stmt.Bind(1, userId);
	stmt.Bind(2, bodyPart);
	stmt.Bind(3, color3);

	switch (stmt.Step()) {
	default: return SqlDb::Response::Failed;
	case SQLITE_DONE:
		MarkDirty();
		return SqlDb::Response::Success;
	case SQLITE_BUSY: return SqlDb::Response::Busy;
	case SQLITE_MISUSE: return SqlDb::Response::Misuse;
	case SQLITE_CONSTRAINT: return SqlDb::Response::ConstraintViolation;
	}
}

std::vector<unsigned char> EmuDb::RetrieveUserHeadshotData(int64_t userId) {
    Statement stmt = PrepareStatement("SELECT HeadshotThumbnailHash FROM User WHERE Id = ? AND HeadshotThumbnailHash IS NOT NULL;");
    if (!stmt.Fail()) {
        stmt.Bind(1, userId);
        if (stmt.Step() == SQLITE_ROW) {
            std::vector<unsigned char> img = DecodeImageBlob(stmt.GetStringFromColumnIndex(0));
            if (!img.empty())
                return img;
        }
    }
    return {};
}

SqlDb::Response EmuDb::AttachHeadshotToUser(int64_t userId, const std::vector<unsigned char> &data) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	std::string hashStr;
	SqlDb::Response res = AddBlob(data, &hashStr);
	if (res != SqlDb::Response::Success && res != SqlDb::Response::DidNothing) {
		Out("Failed to attach headshot to user id {} because the blob could not be added", userId);
		return SqlDb::Response::Failed;
	}

	Statement stmt = PrepareStatement("UPDATE User SET HeadshotThumbnailHash = ? WHERE Id = ?;");
	CHECK_STMT(stmt)
	stmt.Bind(1, hashStr);
	stmt.Bind(2, userId);
	if (stmt.Step() != SQLITE_DONE) {
		Out("Failed to attach headshot to user id {}. Message: \"{}\"", userId, GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}
	MarkDirty();
	return SqlDb::Response::Success;
}

SqlDb::Response EmuDb::AttachBodyShotToUser(int64_t userId, const std::vector<unsigned char> &data) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	std::string hashStr;
	SqlDb::Response res = AddBlob(data, &hashStr);
	if (res != SqlDb::Response::Success && res != SqlDb::Response::DidNothing) {
		Out("Failed to attach body shot to user id {} because the blob could not be added", userId);
		return SqlDb::Response::Failed;
	}

	Statement stmt = PrepareStatement("UPDATE User SET BustThumbnailHash = ? WHERE Id = ?;");
	CHECK_STMT(stmt)
	stmt.Bind(1, hashStr);
	stmt.Bind(2, userId);
	if (stmt.Step() != SQLITE_DONE) {
		Out("Failed to attach body shot to user id {}. Message: \"{}\"", userId, GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}
	MarkDirty();
	return SqlDb::Response::Success;
}

SqlDb::Response EmuDb::SetUserProfilePicture(int64_t userId, const std::vector<unsigned char> &data) {
	if (Fail()) return SqlDb::Response::DatabaseFailed;

	std::string oldHash;
	{
		Statement old = PrepareStatement("SELECT ProfilePictureHash FROM User WHERE Id = ?;");
		CHECK_STMT(old)
		old.Bind(1, userId);
		if (old.Step() != SQLITE_ROW)
			return SqlDb::Response::Failed;
		if (!old.IsColumnIndexNull(0))
			oldHash = old.GetStringFromColumnIndex(0);
	}

	std::string hashStr;
	if (!data.empty()) {
		SqlDb::Response res = AddBlob(data, &hashStr);
		if (res != SqlDb::Response::Success && res != SqlDb::Response::DidNothing) {
			Out("Failed to set the profile picture of user id {} because the blob could not be added", userId);
			return SqlDb::Response::Failed;
		}
	}

	Statement stmt = PrepareStatement("UPDATE User SET ProfilePictureHash = ? WHERE Id = ?;");
	CHECK_STMT(stmt)
	if (hashStr.empty())
		stmt.Bind(1);
	else
		stmt.Bind(1, hashStr);
	stmt.Bind(2, userId);
	if (stmt.Step() != SQLITE_DONE) {
		Out("Failed to set the profile picture of user id {}. Message: \"{}\"", userId, GetLastErrorMsg());
		return SqlDb::Response::Failed;
	}
	if (!oldHash.empty() && oldHash != hashStr)
		GarbageCollectBlobIfOrphaned(oldHash);
	MarkDirty();
	return SqlDb::Response::Success;
}

std::vector<unsigned char> EmuDb::RetrieveUserProfilePicture(int64_t userId) {
	Statement stmt = PrepareStatement("SELECT ProfilePictureHash FROM User WHERE Id = ? AND ProfilePictureHash IS NOT NULL;");
	if (stmt.Fail())
		return {};
	stmt.Bind(1, userId);
	if (stmt.Step() != SQLITE_ROW)
		return {};
	return DecodeImageBlob(stmt.GetStringFromColumnIndex(0));
}

std::vector<unsigned char> EmuDb::DecodeImageBlob(const std::string &hash) {
	if (hash.empty()) return {};

	Statement blobStmt = PrepareStatement("SELECT Blob FROM BlobStorage WHERE Hash = ?;");
	if (blobStmt.Fail()) return {};
	blobStmt.Bind(1, hash);
	if (blobStmt.Step() != SQLITE_ROW) return {};

	std::vector<unsigned char> blob = blobStmt.GetBlobFromColumnIndex(0);
	if (blob.empty()) return {};

	if (IsZstdCompressed(blob)) {
		unsigned long long decompSize = ZSTD_getFrameContentSize(blob.data(), blob.size());
		if (decompSize == ZSTD_CONTENTSIZE_ERROR || decompSize == ZSTD_CONTENTSIZE_UNKNOWN) return {};
		std::vector<unsigned char> decompressed(decompSize);
		size_t result = ZSTD_decompress(decompressed.data(), decompSize, blob.data(), blob.size());
		if (ZSTD_isError(result)) return {};
		GunzipIfNeeded(decompressed);
		return decompressed;
	}

	GunzipIfNeeded(blob);
	return blob;
}

std::vector<unsigned char> EmuDb::RetrievePlaceThumbnailData(int64_t placeId) {
	if (Fail()) return {};

	// Prefer a creator-supplied carousel image over Roblox's wide default. The latter is represented
	// by a self-keyed row whose bytes live directly in AutogeneratedThumbnailHash.
	Statement stmt = PrepareStatement(
		"SELECT Thumbnail, AutogeneratedThumbnailHash FROM AssetPlaceThumbnail WHERE Id = ? "
		"ORDER BY CASE WHEN AutogeneratedThumbnailHash IS NULL THEN 0 ELSE 1 END, Thumbnail;");
	if (stmt.Fail()) return {};
	stmt.Bind(1, placeId);

	while (stmt.Step() == SQLITE_ROW) {
		if (!stmt.IsColumnIndexNull(1)) {
			std::vector<unsigned char> image = DecodeImageBlob(stmt.GetStringFromColumnIndex(1));
			if (!image.empty())
				return image;
			continue;
		}

		const int64_t thumbnailId = stmt.GetInt64FromColumnIndex(0);
		if (thumbnailId != 0 && thumbnailId != placeId) {
			std::vector<unsigned char> image;
			if (RetrieveDecodedAssetData(thumbnailId, 0, &image) == SqlDb::Response::Success && !image.empty())
				return image;
		}
	}

	return {};
}

std::vector<unsigned char> EmuDb::RetrieveImageData(NoobWarrior::ItemType itemType, int64_t id) {
    auto faily = [&](const std::string &reason) {
        Out(std::format("Failed to retrieve image data for ID {}: {}", id, reason));
        return std::vector<unsigned char>(g_icon_content_deleted, g_icon_content_deleted + g_icon_content_deleted_size);
    };

    if (Fail()) return faily("Database initialization failed");

    // NB: must be 64-bit. Modern Roblox asset/universe IDs exceed 2^31, so a plain int truncates the
    // id, the row lookup misses, and every large-id item falls back to the placeholder image.
    int64_t currentId = id;
    NoobWarrior::ItemType currentType = itemType;

    for (int i = 0; i < 10; ++i) {
		if (currentType == NoobWarrior::ItemType::Universe) {
			Statement typeStmt = PrepareStatement("SELECT StartPlaceId FROM Universe WHERE Id = ?;");
			if (typeStmt.Fail()) return faily("Failed to retrieve asset type");
            typeStmt.Bind(1, currentId);

			if (typeStmt.Step() != SQLITE_ROW)
                break;

			int64_t startPlaceId = typeStmt.GetInt64FromColumnIndex(0);
			if (startPlaceId == 0)
				break;
			
			return RetrieveImageData(NoobWarrior::ItemType::Asset, startPlaceId);
		}
        if (currentType == NoobWarrior::ItemType::User) {
            Statement stmt = PrepareStatement("SELECT BustThumbnailHash, HeadshotThumbnailHash FROM User WHERE Id = ?;");
            if (stmt.Fail()) return faily("Failed to prepare user thumbnail statement");
            stmt.Bind(1, currentId);
            if (stmt.Step() == SQLITE_ROW) {
                for (int col : {0, 1}) {
                    if (stmt.IsColumnIndexNull(col))
                        continue;
                    std::vector<unsigned char> img = DecodeImageBlob(stmt.GetStringFromColumnIndex(col));
                    if (!img.empty())
                        return img;
                }
            }
            break;
        }
        if (currentType == NoobWarrior::ItemType::Asset) {
            Statement typeStmt = PrepareStatement("SELECT Type, ImageId FROM Asset WHERE Id = ?;");
            if (typeStmt.Fail()) return faily("Failed to retrieve asset type");
            typeStmt.Bind(1, currentId);

            if (typeStmt.Step() != SQLITE_ROW)
                return faily("Asset not found");

            int type = typeStmt.GetIntFromColumnIndex(0);
            int64_t imageId = typeStmt.GetInt64FromColumnIndex(1);

            if (type != static_cast<int>(Roblox::AssetType::Image) && imageId != 0)
                return RetrieveImageData(NoobWarrior::ItemType::Asset, imageId);

            // An Image asset's own data IS the picture, so use it when present. If the binary was
            // never downloaded (e.g. assetdelivery requires auth/ownership), fall through to the
            // autogenerated thumbnail below instead of giving up.
            if (type == static_cast<int>(Roblox::AssetType::Image)) {
                Statement hashStmt = PrepareStatement("SELECT DataHash FROM AssetData WHERE Id = ? AND DataHash IS NOT NULL ORDER BY Version DESC LIMIT 1;");
                if (!hashStmt.Fail()) {
                    hashStmt.Bind(1, currentId);
                    if (hashStmt.Step() == SQLITE_ROW) {
                        std::string hash = hashStmt.GetStringFromColumnIndex(0);
                        Statement blobStmt = PrepareStatement("SELECT Blob FROM BlobStorage WHERE Hash = ?;");
                        if (!hash.empty() && !blobStmt.Fail()) {
                            blobStmt.Bind(1, hash);
                            if (blobStmt.Step() == SQLITE_ROW) {
                                std::vector<unsigned char> blob = blobStmt.GetBlobFromColumnIndex(0);
                                if (!blob.empty()) {
                                    if (IsZstdCompressed(blob)) {
                                        unsigned long long decompSize = ZSTD_getFrameContentSize(blob.data(), blob.size());
                                        if (decompSize != ZSTD_CONTENTSIZE_ERROR && decompSize != ZSTD_CONTENTSIZE_UNKNOWN) {
                                            std::vector<unsigned char> decompressed(decompSize);
                                            size_t result = ZSTD_decompress(decompressed.data(), decompSize, blob.data(), blob.size());
                                            if (!ZSTD_isError(result)) {
                                                GunzipIfNeeded(decompressed); // older backups stored gzip'd asset bytes
                                                return decompressed;
                                            }
                                        }
                                    } else {
                                        GunzipIfNeeded(blob);
                                        return blob;
                                    }
                                }
                            }
                        }
                    }
                }
                // No usable raw image data, so fall through to the autogenerated thumbnail.
            }

            {
                Statement thumbStmt = PrepareStatement("SELECT AutogeneratedThumbnailHash FROM AssetData WHERE Id = ? AND AutogeneratedThumbnailHash IS NOT NULL ORDER BY Version DESC LIMIT 1;");
                if (!thumbStmt.Fail()) {
                    thumbStmt.Bind(1, currentId);
                    if (thumbStmt.Step() == SQLITE_ROW) {
                    std::string thumbHash = thumbStmt.GetStringFromColumnIndex(0);
                    if (!thumbHash.empty()) {
                        Statement blobStmt = PrepareStatement("SELECT Blob FROM BlobStorage WHERE Hash = ?;");
                        if (!blobStmt.Fail()) {
                            blobStmt.Bind(1, thumbHash);
                            if (blobStmt.Step() == SQLITE_ROW) {
                                std::vector<unsigned char> blob = blobStmt.GetBlobFromColumnIndex(0);
                                if (!blob.empty()) {
                                    if (IsZstdCompressed(blob)) {
                                        unsigned long long decompSize = ZSTD_getFrameContentSize(blob.data(), blob.size());
                                        if (decompSize != ZSTD_CONTENTSIZE_ERROR && decompSize != ZSTD_CONTENTSIZE_UNKNOWN) {
                                            std::vector<unsigned char> decompressed(decompSize);
                                            size_t result = ZSTD_decompress(decompressed.data(), decompSize, blob.data(), blob.size());
                                            if (!ZSTD_isError(result)) {
                                                GunzipIfNeeded(decompressed); // older backups stored gzip'd asset bytes
                                                return decompressed;
                                            }
                                        }
                                    } else {
                                        GunzipIfNeeded(blob);
                                        return blob;
                                    }
                                }
                            }
                        }
                    }
                    }
                }
            }

            return RetrieveAssetTypeImageData(static_cast<Roblox::AssetType>(type));
        }

        // Follow ImageId redirect into Asset table
        std::string tableName = GetTableNameFromItemType(currentType);
        Statement imgIdStmt = PrepareStatement(std::format("SELECT ImageId FROM \"{}\" WHERE Id = ?;", tableName));
        if (imgIdStmt.Fail()) return faily("Failed to prepare ImageId statement");
        imgIdStmt.Bind(1, currentId);

        if (imgIdStmt.Step() != SQLITE_ROW)
            break;

        currentId = imgIdStmt.GetInt64FromColumnIndex(0);
        currentType = NoobWarrior::ItemType::Asset;

        if (i == 9)
            Out(std::format("ImageId redirect loop limit reached for ID {}", id));
    }

    return std::vector<unsigned char>(g_icon_content_deleted, g_icon_content_deleted + g_icon_content_deleted_size);
}

std::vector<unsigned char> EmuDb::RetrieveBlobFromTableName(int64_t id, const std::string &tableName,
	const std::string &columnName) {
	if (Fail()) return {};

	std::string stmtStr = std::format("SELECT * FROM \"{}\" WHERE Id = ? ORDER BY Snapshot DESC LIMIT 1;", tableName);

	Statement stmt(this, stmtStr);
	stmt.Bind(1, id);

	if (stmt.Step() == SQLITE_ROW) {
		const auto data = GetValueFromColumnName<std::vector<unsigned char>>(stmt.Get(), columnName);
		return data;
	}
    return {};
}
