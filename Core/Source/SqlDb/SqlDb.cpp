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
// File: SqlDb.cpp
// Started by: Hattozo
// Started on: 1/31/2026
// Description:
#include "NoobWarrior/SqlDb/Statement.h"
#include <NoobWarrior/SqlDb/SqlDb.h>

#include <format>
#include <fstream>

using namespace NoobWarrior;

SqlDb::SqlDb(const std::string &path, const std::string &logName, OpenMode openMode) :
    mLogName(logName),
    mDb(nullptr),
    mFailReason(FailReason::Uninitialized),
    mPath(path),
    mOpenMode(openMode),
    mThisIsANewFileOnDisk(false)
{
    if (!IsMemory() && !std::filesystem::exists(path)) {
        if (mOpenMode == OpenMode::ReadOnly) {
            Out("Failed to open: file does not exist and the database was opened read-only");
            mFailReason = FailReason::CantOpen;
            return;
        }
        std::ofstream out(path, std::ios::app); // create dummy file
        if (out.is_open()) {
            mThisIsANewFileOnDisk = true;
            out.close();
        }
    }
    
    int val = sqlite3_open_v2(path.c_str(), &mDb,
        mOpenMode == OpenMode::ReadOnly ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE, nullptr);

    switch (val) {
    // case SQLITE_OK: Out("Opened"); break;
    case SQLITE_OK: break;
    case SQLITE_CANTOPEN: Out("Failed to open: {}", GetLastErrorMsg()); mFailReason = FailReason::CantOpen; return;
    default: Out("Failed to open: {}", GetLastErrorMsg()); mFailReason = FailReason::Unknown; return;
    }
    
    sqlite3_busy_timeout(mDb, 5000);
    if (mOpenMode == OpenMode::ReadOnly) {
        // Read-only opens may inspect untrusted databases (e.g. workshop scans, archive reads).
        sqlite3_db_config(mDb, SQLITE_DBCONFIG_ENABLE_TRIGGER, 0, nullptr);
        sqlite3_db_config(mDb, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr);
        sqlite3_db_config(mDb, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
    }

    mFailReason = FailReason::None;
}

SqlDb::~SqlDb() {
    if (mDb != nullptr) {
        sqlite3_close_v2(mDb);
        // Out("Closed");
    }
}

bool SqlDb::Fail() {
    return mFailReason != FailReason::None;
}

void SqlDb::Close() {
    if (mDb != nullptr) {
        sqlite3_close_v2(mDb);
        mDb = nullptr;
    }
    mFailReason = FailReason::Uninitialized;
}

bool SqlDb::ExecStatement(const std::string &stmtStr) {
	int res = sqlite3_exec(mDb, stmtStr.c_str(), nullptr, nullptr, nullptr);
	return res == SQLITE_OK;
}

bool SqlDb::SetPragma(const std::string &key, const std::string &val) {
    return ExecStatement(std::format("PRAGMA {}={};", key, val));
}

bool SqlDb::IsMemory() {
	return mPath.compare(":memory:") == 0;
}

bool SqlDb::IsReadOnly() {
    return mOpenMode == OpenMode::ReadOnly;
}

int SqlDb::GetLastError() {
    return sqlite3_errcode(mDb);
}

std::string SqlDb::GetFileName() {
	if (mPath.compare(":memory:") == 0)
		return "Unsaved Database";
    std::string::size_type last_slash = mPath.find_last_of("/");
    std::string::size_type last_slash_win = mPath.find_last_of("\\");
	return last_slash != std::string::npos ? mPath.substr(last_slash + 1) : (last_slash_win != std::string::npos ? mPath.substr(last_slash_win + 1) : mPath);
}

std::filesystem::path SqlDb::GetFilePath() {
    if (mPath.compare(":memory:") == 0)
        return "";
    return mPath;
}

std::string SqlDb::GetLastErrorMsg() {
    return sqlite3_errmsg(mDb);
}

SqlDb::FailReason SqlDb::GetFailReason() {
    return mFailReason;
}

Statement SqlDb::PrepareStatement(const std::string &stmtStr) {
	return Statement(this, stmtStr);
}

SqlRows SqlDb::GetPragma(const std::string &key) {
    return Query("PRAGMA " + key + ";");
}

SqlRows SqlDb::Query(const std::string &stmtStr, bool* failed) {
    SqlRows rows;
    Statement stmt = PrepareStatement(stmtStr);
    if (failed != nullptr)
        *failed = stmt.Fail();
    if (stmt.Fail())
        return {};
    while (stmt.Step() == SQLITE_ROW) {
        rows.push_back(stmt.GetColumns());
    }
    return rows;
}