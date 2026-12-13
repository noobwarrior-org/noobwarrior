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
// File: DbCommand.cpp
// Started by: Hattozo
// Started on: 12/12/2026
// Description: Lists, mounts and maintains databases from the shell.
#include <NoobWarrior/Console/Command/DbCommand.h>
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/NoobWarrior.h>

#include <algorithm>
#include <charconv>
#include <format>

using namespace NoobWarrior;

namespace {
std::string HumanSize(int64_t bytes) {
    const char *units[] = { "B", "KB", "MB", "GB", "TB" };
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024 && unit < 4) {
        value /= 1024;
        unit++;
    }
    return unit == 0 ? std::format("{} B", bytes) : std::format("{:.1f} {}", value, units[unit]);
}

std::optional<size_t> ParseIndex(const std::string &s) {
    size_t value {};
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc() || ptr != s.data() + s.size())
        return std::nullopt;
    return value;
}

std::string FailReasonText(SqlDb::FailReason reason) {
    switch (reason) {
    case SqlDb::FailReason::CantOpen: return "the file can't be opened";
    case SqlDb::FailReason::TransactionFailed: return "a transaction failed";
    case SqlDb::FailReason::MigrationFailed: return "its schema couldn't be upgraded";
    case SqlDb::FailReason::ReadOnlyOutOfDate: return "it's read-only and its schema is out of date";
    default: return "unknown error";
    }
}

class DbActions {
public:
    DbActions(CommandContext &ctx) :
        mCtx(ctx),
        mCore(ctx.GetCore()),
        mMgr(ctx.GetCore()->GetEmuDbManager())
    {}

    void Run() {
        const auto &args = mCtx.Args;
        std::string sub = args.empty() ? "" : args[0];
        if (sub.empty() || sub == "help") return Usage();
        if (sub == "list" || sub == "ls") return List();
        if (sub == "available") return Available();
        if (sub == "mount" || sub == "create") return Mount();
        if (sub == "unmount") return Unmount();
        if (sub == "move") return Move();
        if (sub == "info") return Info();
        if (sub == "vacuum") return Vacuum();
        Fail("Unknown subcommand \"" + sub + "\". Type \"db help\" for a list.");
    }

private:
    void Usage() {
        mCtx.Reply("\x1b[32mUsage:\x1b[0m db <subcommand> ...  (a database is named by its list index or file name)\n"
                   "  list                       Lists mounted databases. Index 0 is the master database.\n"
                   "  available                  Lists .nwdb files in the databases folders that aren't mounted.\n"
                   "  mount <name|path> [index]  Mounts a database, creating <userdata>/databases/<name>.nwdb if needed.\n"
                   "  unmount <db>               Unmounts a database.\n"
                   "  move <db> <index>          Changes a database's priority; move it to 0 to make it the master.\n"
                   "  info <db>                  Shows a database's metadata, contents and size.\n"
                   "  vacuum <db>                Rebuilds a database to reclaim free space.");
    }

    void Fail(const std::string &msg) {
        mCtx.Reply("\x1b[31m" + msg + "\x1b[0m");
        mCtx.GetConsole()->MarkFailed();
    }

    void Ok(const std::string &msg) {
        mCtx.Reply("\x1b[32m" + msg + "\x1b[0m");
    }

    bool NeedArgs(size_t count, const std::string &usage) {
        if (mCtx.Args.size() >= count)
            return true;
        Fail("Usage: db " + usage);
        return false;
    }

    EmuDb *Find(const std::string &which) {
        std::vector<EmuDb*> dbs = mMgr->GetMountedDatabases();
        if (std::optional<size_t> index = ParseIndex(which); index.has_value() && *index < dbs.size())
            return dbs[*index];
        for (EmuDb *db : dbs) {
            std::string file = db->GetFileName();
            if (file == which || db->GetFilePath().stem().string() == which || db->GetFilePath().string() == which)
                return db;
        }
        Fail("No mounted database \"" + which + "\". Type \"db list\" to see them.");
        return nullptr;
    }

    void List() {
        std::vector<EmuDb*> dbs = mMgr->GetMountedDatabases();
        if (dbs.empty())
            return mCtx.Reply("No databases are mounted.");
        for (size_t i = 0; i < dbs.size(); i++) {
            EmuDb *db = dbs[i];
            const EmuDbManager::MountInfo *info = mMgr->GetMountInfo(db);
            std::string flags;
            if (i == 0) flags += " [master]";
            if (db->IsReadOnly()) flags += " [read-only]";
            else if (!db->IsMutable()) flags += " [immutable]";
            if (info != nullptr && !info->OwnerPluginId.empty())
                flags += std::format(" [plugin {}{}]", info->OwnerPluginId, info->Locked ? ", required" : "");
            mCtx.Reply(std::format("\x1b[35m{:>2}\x1b[0m  {}\x1b[33m{}\x1b[0m\n    {}", i, db->GetTitle(), flags,
                                   db->GetFilePath().string()));
        }
    }

    void Available() {
        std::vector<std::filesystem::path> files = mMgr->GetAvailableDatabaseFiles();
        if (files.empty())
            return mCtx.Reply("Every database in the databases folders is mounted.");
        for (const auto &file : files)
            mCtx.Reply(file.string());
    }

    void Mount() {
        if (!NeedArgs(2, "mount <name|path> [index]"))
            return;
        const std::string &what = mCtx.Args[1];
        size_t count = mMgr->GetMountedDatabases().size();
        size_t priority = count;
        if (mCtx.Args.size() > 2) {
            std::optional<size_t> index = ParseIndex(mCtx.Args[2]);
            if (!index.has_value())
                return Fail("The index must be a number.");
            priority = std::min(*index, count);
        }

        std::filesystem::path path(what);
        bool isPath = what.find('/') != std::string::npos || what.find('\\') != std::string::npos || path.has_extension();
        if (!isPath)
            path = mCore->GetUserDataDir() / NW_PATH_DATABASES / (what + ".nwdb");
        std::error_code ec;
        path = std::filesystem::absolute(path, ec);
        if (mMgr->GetDbFromFilePath(path) != nullptr)
            return Fail("That database is already mounted.");
        bool existed = std::filesystem::exists(path, ec);

        SqlDb::FailReason reason = mMgr->Mount(path, static_cast<unsigned int>(priority));
        if (reason != SqlDb::FailReason::None)
            return Fail(std::format("Couldn't mount {}: {}.", path.string(), FailReasonText(reason)));
        mMgr->SaveMountsToRegistry();
        Ok(std::format("{} {} at index {}{}.", existed ? "Mounted" : "Created and mounted", path.string(), priority,
                       priority == 0 ? ", as the master database" : ""));
    }

    void Unmount() {
        if (!NeedArgs(2, "unmount <db>"))
            return;
        EmuDb *db = Find(mCtx.Args[1]);
        if (db == nullptr)
            return;
        if (mMgr->IsLocked(db))
            return Fail("A plugin requires this database, so it can't be unmounted.");
        bool wasMaster = db == mMgr->GetMasterDatabase();
        std::string name = db->GetFileName();
        if (!mMgr->Unmount(db))
            return Fail(mMgr->IsHeld(db) ? name + " is open in the SDK. Close it there first." : "Couldn't unmount " + name + ".");
        delete db;
        mMgr->SaveMountsToRegistry();
        Ok("Unmounted " + name + ".");
        if (wasMaster) {
            EmuDb *master = mMgr->GetMasterDatabase();
            mCtx.Reply(master != nullptr ? "The master database is now " + master->GetFileName() + "."
                                         : "No database is mounted, so there are no accounts until one is.");
        }
    }

    void Move() {
        if (!NeedArgs(3, "move <db> <index>"))
            return;
        EmuDb *db = Find(mCtx.Args[1]);
        if (db == nullptr)
            return;
        std::optional<size_t> index = ParseIndex(mCtx.Args[2]);
        if (!index.has_value())
            return Fail("The index must be a number.");
        std::vector<EmuDb*> order = mMgr->GetMountedDatabases();
        order.erase(std::ranges::find(order, db));
        size_t to = std::min(*index, order.size());
        order.insert(order.begin() + static_cast<std::ptrdiff_t>(to), db);
        mMgr->SetMountOrder(order);
        mMgr->SaveMountsToRegistry();
        Ok(std::format("Moved {} to index {}{}.", db->GetFileName(), to, to == 0 ? ", making it the master database" : ""));
    }

    void Info() {
        if (!NeedArgs(2, "info <db>"))
            return;
        EmuDb *db = Find(mCtx.Args[1]);
        if (db == nullptr)
            return;
        mCtx.Reply("Title:       " + db->GetTitle());
        mCtx.Reply("Author:      " + db->GetAuthor());
        mCtx.Reply("Version:     " + db->GetVersion());
        mCtx.Reply("File:        " + db->GetFilePath().string());
        mCtx.Reply(std::format("Writable:    {}", db->IsReadOnly() ? "no (read-only)" : db->IsMutable() ? "yes" : "no (immutable)"));
        std::string desc = db->GetDescription();
        if (!desc.empty())
            mCtx.Reply("Description: " + desc);
        std::string counts;
        for (int i = 0; i < ItemTypeCount; i++) {
            auto type = static_cast<ItemType>(i);
            int64_t n = db->CountItems(type);
            if (n > 0)
                counts += std::format("{}{} {}", counts.empty() ? "" : ", ", n, GetTableNameFromItemType(type));
        }
        mCtx.Reply("Contents:    " + (counts.empty() ? std::string("empty") : counts));
        EmuDb::StorageStats stats = db->GetStorageStats();
        mCtx.Reply(std::format("Size:        {} ({} free, {} in {} blobs)", HumanSize(stats.TotalBytes()),
                               HumanSize(stats.FreeBytes()), HumanSize(stats.BlobBytes), stats.BlobCount));
    }

    void Vacuum() {
        if (!NeedArgs(2, "vacuum <db>"))
            return;
        EmuDb *db = Find(mCtx.Args[1]);
        if (db == nullptr)
            return;
        if (db->IsReadOnly())
            return Fail(db->GetFileName() + " is read-only.");
        int64_t before = db->GetStorageStats().TotalBytes();
        if (db->Vacuum() != SqlDb::Response::Success)
            return Fail("Vacuum failed: " + db->GetLastErrorMsg());
        int64_t after = db->GetStorageStats().TotalBytes();
        Ok(std::format("Vacuumed {}: {} -> {}.", db->GetFileName(), HumanSize(before), HumanSize(after)));
    }

    CommandContext &mCtx;
    Core *mCore;
    EmuDbManager *mMgr;
};
}

void DbCommand::Main(CommandContext& ctx) {
    DbActions(ctx).Run();
}
