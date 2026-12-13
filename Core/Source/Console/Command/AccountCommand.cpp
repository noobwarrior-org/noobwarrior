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
// File: AccountCommand.cpp
// Started by: Hattozo
// Started on: 12/12/2026
// Description: Manages accounts in the master database from the shell.
#include <NoobWarrior/Console/Command/AccountCommand.h>
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/NoobWarrior.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <ctime>
#include <format>

using namespace NoobWarrior;

namespace {
struct Role {
    std::string Name;
    int64_t Rank;
};

struct Target {
    int64_t Id {0};
    std::string Name;
    std::string DisplayName;
    int64_t Rank {kUserRankDefault};
    int64_t JoinDate {0};
};

std::string Lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

std::optional<int64_t> ParseInt(const std::string &s) {
    int64_t value {};
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc() || ptr != s.data() + s.size())
        return std::nullopt;
    return value;
}

std::vector<Role> GetRoles(Registry *reg) {
    std::vector<Role> roles;
    auto tbl = reg->GetKeyValue<sol::table>("emu.roles");
    if (!tbl.has_value())
        return roles;
    for (auto &[_, entry] : *tbl) {
        if (entry.get_type() != sol::type::table)
            continue;
        sol::table role = entry.as<sol::table>();
        std::optional<int64_t> rank = role.get<std::optional<int64_t>>("rank");
        if (rank.has_value())
            roles.push_back({ role.get_or<std::string>("name", "Unnamed"), *rank });
    }
    std::ranges::sort(roles, {}, &Role::Rank);
    return roles;
}

std::string RoleName(Registry *reg, int64_t rank) {
    for (const Role &role : GetRoles(reg)) {
        if (role.Rank == rank)
            return role.Name;
    }
    return "Unnamed";
}

std::optional<int64_t> ParseRank(Registry *reg, const std::string &text) {
    if (std::optional<int64_t> number = ParseInt(text))
        return IsValidUserRank(*number) ? number : std::nullopt;
    std::string wanted = Lower(text);
    std::vector<Role> roles = GetRoles(reg);
    for (const Role &role : roles) {
        if (Lower(role.Name) == wanted)
            return role.Rank;
    }
    std::optional<int64_t> match;
    for (const Role &role : roles) {
        if (Lower(role.Name).starts_with(wanted)) {
            if (match.has_value())
                return std::nullopt;
            match = role.Rank;
        }
    }
    return match;
}

std::optional<Target> FindAccount(EmuDb *db, const std::string &who) {
    bool byId = who.size() > 1 && who[0] == '#';
    Statement stmt = db->PrepareStatement(byId
        ? "SELECT Id, Name, DisplayName, COALESCE(Rank, -1), COALESCE(JoinDate, 0) FROM User WHERE Id = ?;"
        : "SELECT Id, Name, DisplayName, COALESCE(Rank, -1), COALESCE(JoinDate, 0) FROM User WHERE Name = ? COLLATE NOCASE;");
    if (byId) {
        std::optional<int64_t> id = ParseInt(who.substr(1));
        if (!id.has_value())
            return std::nullopt;
        stmt.Bind(1, *id);
    } else
        stmt.Bind(1, who);
    if (stmt.Step() != SQLITE_ROW)
        return std::nullopt;
    Target t;
    t.Id = stmt.GetInt64FromColumnIndex(0);
    t.Name = stmt.GetStringFromColumnIndex(1);
    t.DisplayName = stmt.GetStringFromColumnIndex(2);
    int64_t stored = stmt.GetInt64FromColumnIndex(3);
    t.Rank = stored < kUserRankMin ? kUserRankDefault : ClampUserRank(stored);
    t.JoinDate = stmt.GetInt64FromColumnIndex(4);
    return t;
}

std::string FormatDate(int64_t timestamp) {
    if (timestamp <= 0)
        return "unknown";
    std::time_t t = static_cast<std::time_t>(timestamp);
    char buf[32] {};
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", std::localtime(&t));
    return buf;
}

// Ban lengths like 12h, 7d, 2w or a bare number of hours. 0 is permanent.
std::optional<int64_t> ParseDurationHours(const std::string &text) {
    std::string s = Lower(text);
    if (s == "permanent" || s == "perm" || s == "forever")
        return 0;
    int64_t unit = 1;
    if (!s.empty() && (s.back() == 'h' || s.back() == 'd' || s.back() == 'w')) {
        unit = s.back() == 'h' ? 1 : s.back() == 'd' ? 24 : 24 * 7;
        s.pop_back();
    }
    std::optional<int64_t> n = ParseInt(s);
    if (!n.has_value() || *n <= 0)
        return std::nullopt;
    return *n * unit;
}

std::string Join(const std::vector<std::string> &args, size_t from) {
    std::string out;
    for (size_t i = from; i < args.size(); i++)
        out += (out.empty() ? "" : " ") + args[i];
    return out;
}

class AccountActions {
public:
    AccountActions(CommandContext &ctx) :
        mCtx(ctx),
        mConsole(ctx.GetConsole()),
        mReg(ctx.GetCore()->GetRegistry()),
        mDb(ctx.GetCore()->GetEmuDbManager()->GetMasterDatabase())
    {}

    void Run() {
        const auto &args = mCtx.Args;
        std::string sub = args.empty() ? "" : Lower(args[0]);
        if (sub.empty() || sub == "help") return Usage();
        if (sub == "ranks" || sub == "roles") return Ranks();
        if (mDb == nullptr || mDb->Fail())
            return Fail("No master database is mounted.");
        if (mDb->IsReadOnly())
            return Fail("The master database is read-only.");
        if (sub == "list" || sub == "ls") return List();
        if (sub == "info") return Info();
        if (sub == "create" || sub == "add") return Create();
        if (sub == "delete" || sub == "remove" || sub == "rm") return Delete();
        if (sub == "rank" || sub == "setrank") return SetRank();
        if (sub == "password" || sub == "passwd") return Password();
        if (sub == "ban") return Ban();
        if (sub == "unban") return Unban();
        if (sub == "logout" || sub == "signout") return Logout();
        Fail("Unknown subcommand \"" + args[0] + "\". Type \"account help\" for a list.");
    }

private:
    void Usage() {
        mCtx.Reply("\x1b[32mUsage:\x1b[0m account <subcommand> ...  (accounts can be named by name or by #id)\n"
                   "  list [filter]                        Lists accounts.\n"
                   "  info <account>                       Shows an account's rank, join date and ban.\n"
                   "  create <name> [password|-] [rank]    Makes an account. \"-\" or no password generates one.\n"
                   "  delete <account>                     Deletes an account and signs it out.\n"
                   "  rank <account> <rank>                Gives an account a rank, by number or name (admin, mod...).\n"
                   "  password <account> [password]        Sets a new password, generating one if none is given.\n"
                   "  password <account> --blank|--none    Gives a blank password, or takes it away so they can't log in.\n"
                   "  ban <account> [12h|7d|2w|permanent] [reason]\n"
                   "  unban <account>\n"
                   "  logout <account>                     Signs an account out everywhere.\n"
                   "  ranks                                Lists the ranks in emu.roles.");
    }

    void Fail(const std::string &msg) {
        mCtx.Reply("\x1b[31m" + msg + "\x1b[0m");
        mConsole->MarkFailed();
    }

    void Ok(const std::string &msg) {
        mCtx.Reply("\x1b[32m" + msg + "\x1b[0m");
    }

    bool Require(const std::string &permission) {
        if (mConsole->HasPermission(permission))
            return true;
        Fail("Your rank isn't high enough to do that (emu.permissions." + permission + ").");
        return false;
    }

    bool NeedArgs(size_t count, const std::string &usage) {
        if (mCtx.Args.size() >= count)
            return true;
        Fail("Usage: account " + usage);
        return false;
    }

    int64_t ActorRank() {
        const auto &user = mConsole->GetUser();
        return user.has_value() ? AuthUtil::EffectiveRank(mReg, user->id, user->rank) : kUserRankMax;
    }

    bool CanManage(const Target &t) {
        const auto &user = mConsole->GetUser();
        if (!user.has_value())
            return true;
        if (user->id == t.Id) {
            Fail("You can't do that to your own account.");
            return false;
        }
        int64_t mine = ActorRank();
        if (mine >= kUserRankMax || AuthUtil::EffectiveRank(mReg, t.Id, t.Rank) < mine)
            return true;
        Fail(t.Name + "'s rank is too high for you to do that.");
        return false;
    }

    bool CanGrant(int64_t rank) {
        int64_t mine = ActorRank();
        if (mine >= kUserRankMax || rank < mine)
            return true;
        Fail("You can only give out ranks below your own.");
        return false;
    }

    std::optional<Target> Lookup(const std::string &who) {
        std::optional<Target> t = FindAccount(mDb, who);
        if (!t.has_value())
            Fail("No account named \"" + who + "\".");
        return t;
    }

    std::optional<int64_t> LookupRank(const std::string &text) {
        std::optional<int64_t> rank = ParseRank(mReg, text);
        if (!rank.has_value())
            Fail("\"" + text + "\" isn't a rank from 0 to 255 or the name of one. Type \"account ranks\" to see them.");
        return rank;
    }

    void Audit(const std::string &action, const std::string &target, const std::string &summary) {
        const auto &user = mConsole->GetUser();
        Statement stmt = mDb->PrepareStatement(
            "INSERT INTO AuditLog (ActorId, ActorName, Action, TargetName, Summary) VALUES (?, ?, ?, ?, ?);");
        if (user.has_value())
            stmt.Bind(1, user->id);
        else
            stmt.Bind(1);
        stmt.Bind(2, user.has_value() ? user->name : std::string("Shell"));
        stmt.Bind(3, action);
        stmt.Bind(4, target);
        stmt.Bind(5, summary);
        stmt.Step();
        mDb->MarkDirty();
    }

    std::string Describe(int64_t rank) {
        return std::format("{} ({})", RoleName(mReg, rank), rank);
    }

    void Ranks() {
        mCtx.Reply("\x1b[32mRanks:\x1b[0m");
        for (const Role &role : GetRoles(mReg))
            mCtx.Reply(std::format("  {:>3}  {}", role.Rank, role.Name));
    }

    void List() {
        if (!Require("access.control_panel"))
            return;
        std::string filter = mCtx.Args.size() > 1 ? Lower(mCtx.Args[1]) : "";
        Statement stmt = mDb->PrepareStatement(
            "SELECT u.Id, u.Name, COALESCE(u.Rank, -1), "
            "EXISTS (SELECT 1 FROM UserBan b WHERE b.UserId = u.Id AND b.LiftedAt IS NULL "
            "AND (b.ExpiresAt IS NULL OR b.ExpiresAt > unixepoch())), "
            "(u.PasswordHash IS NULL OR u.PasswordHash = '') "
            "FROM User u ORDER BY u.Id ASC;");
        int shown = 0;
        mCtx.Reply(std::format("\x1b[32m{:>8}  {:<24} {}\x1b[0m", "Id", "Name", "Rank"));
        while (stmt.Step() == SQLITE_ROW) {
            std::string name = stmt.GetStringFromColumnIndex(1);
            if (!filter.empty() && Lower(name).find(filter) == std::string::npos)
                continue;
            int64_t stored = stmt.GetInt64FromColumnIndex(2);
            int64_t rank = AuthUtil::EffectiveRank(mReg, stmt.GetInt64FromColumnIndex(0),
                                                   stored < kUserRankMin ? kUserRankDefault : stored);
            bool banned = stmt.GetIntFromColumnIndex(3) != 0;
            bool noPassword = stmt.GetIntFromColumnIndex(4) != 0;
            mCtx.Reply(std::format("{:>8}  {:<24} {}{}{}", stmt.GetInt64FromColumnIndex(0), name, Describe(rank),
                                   banned ? "  \x1b[31m[banned]\x1b[0m" : "", noPassword ? "  \x1b[33m[no password]\x1b[0m" : ""));
            shown++;
        }
        mCtx.Reply(std::format("{} account(s).", shown));
    }

    void Info() {
        if (!Require("access.control_panel") || !NeedArgs(2, "info <account>"))
            return;
        std::optional<Target> t = Lookup(mCtx.Args[1]);
        if (!t.has_value())
            return;
        int64_t effective = AuthUtil::EffectiveRank(mReg, t->Id, t->Rank);
        mCtx.Reply(std::format("Id:           {}", t->Id));
        mCtx.Reply(std::format("Name:         {}", t->Name));
        mCtx.Reply(std::format("Display name: {}", t->DisplayName));
        mCtx.Reply(std::format("Rank:         {}{}", Describe(effective),
                               effective != t->Rank ? " (emu.ranks.owner_user_id)" : ""));
        mCtx.Reply(std::format("Joined:       {}", FormatDate(t->JoinDate)));
        if (std::optional<AuthUtil::UserBan> ban = AuthUtil::GetActiveBan(mDb, t->Id))
            mCtx.Reply("Banned:       " + AuthUtil::BanMessage(*ban));
    }

    void Create() {
        if (!Require("control_panel.execute") || !NeedArgs(2, "create <name> [password|-] [rank]"))
            return;
        const std::string &name = mCtx.Args[1];
        if (AuthUtil::LocalAccountExists(mDb, name))
            return Fail("An account named \"" + name + "\" already exists.");

        std::string password = mCtx.Args.size() > 2 ? mCtx.Args[2] : "-";
        bool generated = password == "-";
        if (generated)
            password = AuthUtil::RandomHex(8);

        std::optional<int64_t> rank;
        if (mCtx.Args.size() > 3) {
            rank = LookupRank(mCtx.Args[3]);
            if (!rank.has_value() || !CanGrant(*rank))
                return;
        }

        std::optional<int64_t> id = AuthUtil::CreateLocalAccount(mDb, name, password);
        if (!id.has_value())
            return Fail("Couldn't create the account: " + mDb->GetLastErrorMsg());

        int64_t finalRank = rank.value_or(mReg->GetKeyValue<int64_t>("emu.ranks.default_rank").value_or(kUserRankDefault));
        Statement stmt = mDb->PrepareStatement("UPDATE User SET Rank = ? WHERE Id = ?;");
        stmt.Bind(1, ClampUserRank(finalRank));
        stmt.Bind(2, *id);
        stmt.Step();

        Audit("user.create", name, std::format("Created {} as {}.", name, Describe(finalRank)));
        Ok(std::format("Created {} (#{}) as {}.", name, *id, Describe(finalRank)));
        if (generated)
            mCtx.Reply("Password: " + password);
    }

    void Delete() {
        if (!Require("control_panel.execute") || !NeedArgs(2, "delete <account>"))
            return;
        std::optional<Target> t = Lookup(mCtx.Args[1]);
        if (!t.has_value() || !CanManage(*t))
            return;
        AuthUtil::DeleteLocalAccount(mDb, t->Id);
        Audit("user.delete", t->Name, std::format("Deleted {}.", t->Name));
        Ok("Deleted " + t->Name + ".");
    }

    void SetRank() {
        if (!Require("users.rank") || !NeedArgs(3, "rank <account> <rank>"))
            return;
        std::optional<Target> t = Lookup(mCtx.Args[1]);
        if (!t.has_value() || !CanManage(*t))
            return;
        std::optional<int64_t> rank = LookupRank(mCtx.Args[2]);
        if (!rank.has_value() || !CanGrant(*rank))
            return;
        Statement stmt = mDb->PrepareStatement("UPDATE User SET Rank = ? WHERE Id = ?;");
        stmt.Bind(1, *rank);
        stmt.Bind(2, t->Id);
        if (stmt.Step() != SQLITE_DONE)
            return Fail("Couldn't change the rank: " + mDb->GetLastErrorMsg());
        mDb->MarkDirty();
        Audit("user.rank", t->Name, std::format("Changed {}'s rank from {} to {}.", t->Name, Describe(t->Rank), Describe(*rank)));
        Ok(std::format("{} is now {}.", t->Name, Describe(*rank)));
        if (AuthUtil::EffectiveRank(mReg, t->Id, *rank) != *rank)
            mCtx.Reply("Note: emu.ranks.owner_user_id still makes this account rank 255.");
    }

    void Password() {
        if (!Require("control_panel.execute") || !NeedArgs(2, "password <account> [password|--blank|--none]"))
            return;
        std::optional<Target> t = Lookup(mCtx.Args[1]);
        if (!t.has_value() || !CanManage(*t))
            return;
        std::string password = mCtx.Args.size() > 2 ? mCtx.Args[2] : "-";
        if (password == "--none") {
            for (const char *sql : {"UPDATE User SET PasswordHash = NULL, PasswordSalt = NULL WHERE Id = ?;",
                                    "DELETE FROM LoginSession WHERE UserId = ?;", "DELETE FROM AuthTicket WHERE UserId = ?;"}) {
                Statement stmt = mDb->PrepareStatement(sql);
                stmt.Bind(1, t->Id);
                stmt.Step();
            }
            mDb->MarkDirty();
            Audit("user.password", t->Name, std::format("Removed {}'s password.", t->Name));
            return Ok("Removed " + t->Name + "'s password. They can't log in until they're given a new one.");
        }
        bool blank = password == "--blank";
        bool generated = password == "-";
        if (blank)
            password.clear();
        else if (generated)
            password = AuthUtil::RandomHex(8);
        if (!AuthUtil::SetLocalAccountPassword(mDb, t->Id, password))
            return Fail("Couldn't set the password.");
        Audit("user.password", t->Name, blank ? std::format("Gave {} a blank password.", t->Name) : std::format("Reset {}'s password.", t->Name));
        Ok((blank ? "Gave " + t->Name + " a blank password" : "Set " + t->Name + "'s password") + " and signed them out everywhere.");
        if (generated)
            mCtx.Reply("Password: " + password);
    }

    void Ban() {
        if (!Require("ban") || !NeedArgs(2, "ban <account> [12h|7d|2w|permanent] [reason]"))
            return;
        std::optional<Target> t = Lookup(mCtx.Args[1]);
        if (!t.has_value() || !CanManage(*t))
            return;

        int64_t hours = 0;
        size_t reasonFrom = 2;
        if (mCtx.Args.size() > 2) {
            if (std::optional<int64_t> parsed = ParseDurationHours(mCtx.Args[2])) {
                hours = *parsed;
                reasonFrom = 3;
            }
        }
        std::string reason = Join(mCtx.Args, reasonFrom);
        if (reason.size() > 300)
            return Fail("Keep the reason under 300 characters.");

        const auto &user = mConsole->GetUser();
        const int64_t now = std::time(nullptr);
        std::optional<int64_t> actorId = user.has_value() ? std::optional(user->id) : std::nullopt;
        auto bindActor = [&](Statement &stmt, int pos) {
            if (actorId.has_value()) stmt.Bind(pos, *actorId); else stmt.Bind(pos);
        };

        Statement lift = mDb->PrepareStatement("UPDATE UserBan SET LiftedAt = ?, LiftedBy = ? WHERE UserId = ? AND LiftedAt IS NULL;");
        lift.Bind(1, now);
        bindActor(lift, 2);
        lift.Bind(3, t->Id);
        lift.Step();

        Statement insert = mDb->PrepareStatement(
            "INSERT INTO UserBan (UserId, Reason, CreatedAt, ExpiresAt, BannedBy) VALUES (?, ?, ?, ?, ?);");
        insert.Bind(1, t->Id);
        insert.Bind(2, reason);
        insert.Bind(3, now);
        if (hours > 0)
            insert.Bind(4, now + hours * 3600);
        else
            insert.Bind(4);
        bindActor(insert, 5);
        if (insert.Step() != SQLITE_DONE)
            return Fail("Couldn't ban: " + mDb->GetLastErrorMsg());

        for (const char *sql : {"DELETE FROM LoginSession WHERE UserId = ?;", "DELETE FROM AuthTicket WHERE UserId = ?;"}) {
            Statement clear = mDb->PrepareStatement(sql);
            clear.Bind(1, t->Id);
            clear.Step();
        }
        mDb->MarkDirty();

        std::string summary = hours > 0 ? std::format("Banned {} for {} hour{}.", t->Name, hours, hours == 1 ? "" : "s")
                                        : std::format("Banned {} permanently.", t->Name);
        Audit("user.ban", t->Name, reason.empty() ? summary : summary + " Reason: " + reason);
        Ok(summary);
    }

    void Unban() {
        if (!Require("ban") || !NeedArgs(2, "unban <account>"))
            return;
        std::optional<Target> t = Lookup(mCtx.Args[1]);
        if (!t.has_value() || !CanManage(*t))
            return;
        if (!AuthUtil::GetActiveBan(mDb, t->Id).has_value())
            return Fail(t->Name + " isn't banned.");
        const auto &user = mConsole->GetUser();
        Statement stmt = mDb->PrepareStatement("UPDATE UserBan SET LiftedAt = ?, LiftedBy = ? WHERE UserId = ? AND LiftedAt IS NULL;");
        stmt.Bind(1, static_cast<int64_t>(std::time(nullptr)));
        if (user.has_value()) stmt.Bind(2, user->id); else stmt.Bind(2);
        stmt.Bind(3, t->Id);
        stmt.Step();
        mDb->MarkDirty();
        Audit("user.unban", t->Name, std::format("Unbanned {}.", t->Name));
        Ok("Unbanned " + t->Name + ".");
    }

    void Logout() {
        if (!Require("emergency") || !NeedArgs(2, "logout <account>"))
            return;
        std::optional<Target> t = Lookup(mCtx.Args[1]);
        if (!t.has_value() || !CanManage(*t))
            return;
        Statement stmt = mDb->PrepareStatement("DELETE FROM LoginSession WHERE UserId = ?;");
        stmt.Bind(1, t->Id);
        stmt.Step();
        int signedOut = sqlite3_changes(mDb->Get());
        mDb->MarkDirty();
        Ok(std::format("Ended {} session(s) for {}.", signedOut, t->Name));
    }

    CommandContext &mCtx;
    Console *mConsole;
    Registry *mReg;
    EmuDb *mDb;
};
}

void AccountCommand::Main(CommandContext& ctx) {
    AccountActions(ctx).Run();
}
