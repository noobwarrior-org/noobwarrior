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
// File: TaskScheduler.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Runs shell commands, Luau and noobWarrior's own upkeep on a schedule.
#include <NoobWarrior/TaskScheduler.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/Console/Command/LuaCommand.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/FileSystem/FileBrowser.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>

#include <event2/event.h>
#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using namespace NoobWarrior;
using Task = TaskScheduler::Task;
using Trigger = TaskScheduler::Trigger;

namespace {
constexpr int kTickSeconds = 10;

int64_t Now() {
    return static_cast<int64_t>(std::time(nullptr));
}

std::tm LocalTime(int64_t when) {
    const time_t t = static_cast<time_t>(when);
    std::tm out {};
#ifdef _WIN32
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

// The day `offset` days from `when`, at the trigger's time, in local time. mktime sorts out month
// ends and daylight saving.
int64_t AtTimeOnDay(const Trigger &trigger, int64_t when, int offset) {
    std::tm tm = LocalTime(when);
    tm.tm_mday += offset;
    tm.tm_hour = trigger.Hour;
    tm.tm_min = trigger.Minute;
    tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return static_cast<int64_t>(std::mktime(&tm));
}

bool OnDay(const Trigger &trigger, int64_t when) {
    return (trigger.Days >> LocalTime(when).tm_wday) & 1;
}

// The latest time at or before `now` a daily trigger fired, or 0.
int64_t PreviousDailyTime(const Trigger &trigger, int64_t now) {
    for (int offset = 0; offset >= -8; offset--) {
        const int64_t when = AtTimeOnDay(trigger, now, offset);
        if (when <= now && OnDay(trigger, when))
            return when;
    }
    return 0;
}

std::string TwoDigits(int value) {
    return (value < 10 ? "0" : "") + std::to_string(value);
}

std::string FileStamp(int64_t when) {
    const std::tm tm = LocalTime(when);
    return std::to_string(tm.tm_year + 1900) + "-" + TwoDigits(tm.tm_mon + 1) + "-" + TwoDigits(tm.tm_mday) + " " +
           TwoDigits(tm.tm_hour) + "-" + TwoDigits(tm.tm_min) + "-" + TwoDigits(tm.tm_sec);
}

std::string ToUtf8(const fs::path &path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

const char *KindName(TaskScheduler::TriggerKind kind) {
    switch (kind) {
    case TaskScheduler::TriggerKind::Interval: return "interval";
    case TaskScheduler::TriggerKind::Daily: return "daily";
    case TaskScheduler::TriggerKind::Startup: return "startup";
    case TaskScheduler::TriggerKind::Manual: default: return "manual";
    }
}

std::optional<TaskScheduler::TriggerKind> ParseKind(const std::string &name) {
    if (name == "interval") return TaskScheduler::TriggerKind::Interval;
    if (name == "daily") return TaskScheduler::TriggerKind::Daily;
    if (name == "startup") return TaskScheduler::TriggerKind::Startup;
    if (name == "manual") return TaskScheduler::TriggerKind::Manual;
    return std::nullopt;
}

const char *ActionName(TaskScheduler::ActionKind action) {
    switch (action) {
    case TaskScheduler::ActionKind::Command: return "command";
    case TaskScheduler::ActionKind::Luau: return "luau";
    case TaskScheduler::ActionKind::Builtin: default: return "builtin";
    }
}

std::optional<TaskScheduler::ActionKind> ParseAction(const std::string &name) {
    if (name == "command") return TaskScheduler::ActionKind::Command;
    if (name == "luau") return TaskScheduler::ActionKind::Luau;
    if (name == "builtin") return TaskScheduler::ActionKind::Builtin;
    return std::nullopt;
}

struct BuiltinInfo {
    const char *Id;
    const char *Name;
    const char *Description;
    bool Enabled;
    Trigger When;
    int Option;
};

// noobWarrior's own upkeep. These can be turned off or rescheduled, but not deleted.
const std::vector<BuiltinInfo> &Builtins() {
    static const std::vector<BuiltinInfo> list = {
        { "sessions", "Clear expired logins",
          "Deletes login sessions that have gone unused for longer than emu.auth.session_ttl_days, from every database that can be written to. Expired sessions already can't be used, so this only keeps the table small.",
          true, { TaskScheduler::TriggerKind::Interval, 60 }, 0 },
        { "temp", "Clear temporary files",
          "Deletes the zips the file browser made for downloads once they're an hour old.",
          true, { TaskScheduler::TriggerKind::Interval, 60 }, 0 },
        { "logs", "Delete old log files",
          "Deletes log files older than the number of days below. The log for the current session is always kept.",
          false, { TaskScheduler::TriggerKind::Daily, 60, 4, 0, 0x7F }, 30 },
        { "backup", "Back up databases",
          "Copies every database you mounted, and the master database, into a dated folder under backups. It's safe to run while the server is in use. Only the number of backups below is kept, oldest deleted first.",
          false, { TaskScheduler::TriggerKind::Daily, 60, 3, 0, 0x7F }, 7 },
    };
    return list;
}

const BuiltinInfo *FindBuiltin(const std::string &id) {
    for (const BuiltinInfo &info : Builtins())
        if (id == std::string("builtin.") + info.Id)
            return &info;
    return nullptr;
}

std::string RandomId() {
    return "task." + AuthUtil::RandomHex(6);
}

// Reads a whole tasks.luau. It runs with nothing in scope, so the file can only describe data.
std::optional<sol::table> LoadLuauData(sol::state_view lua, const fs::path &path, std::string &error) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return std::nullopt;
    std::stringstream text;
    text << file.rdbuf();
    sol::load_result chunk = lua.load(text.str(), "=tasks.luau", sol::load_mode::text);
    if (!chunk.valid()) {
        sol::error err = chunk;
        error = err.what();
        return std::nullopt;
    }
    sol::protected_function function = chunk;
    sol::environment empty(lua, sol::create);
    sol::set_environment(empty, function);
    sol::protected_function_result result = function();
    if (!result.valid()) {
        sol::error err = result;
        error = err.what();
        return std::nullopt;
    }
    sol::object value = result;
    if (value.get_type() != sol::type::table) {
        error = "it doesn't return a table";
        return std::nullopt;
    }
    return value.as<sol::table>();
}
}

/////////////////////// Luau tables ///////////////////////

sol::table TaskScheduler::ToTable(sol::state_view lua, const Task &task, bool withRuns) {
    sol::table days = lua.create_table();
    for (int day = 0, n = 1; day < 7; day++)
        if ((task.When.Days >> day) & 1)
            days[n++] = day;
    sol::table out = lua.create_table();
    out["id"] = task.Id;
    out["name"] = task.Name;
    out["description"] = task.Description;
    out["enabled"] = task.Enabled;
    sol::table trigger = lua.create_table_with("kind", KindName(task.When.Kind));
    if (task.When.Kind == TriggerKind::Interval) {
        trigger["minutes"] = task.When.Minutes;
    } else if (task.When.Kind == TriggerKind::Daily) {
        trigger["hour"] = task.When.Hour;
        trigger["minute"] = task.When.Minute;
        trigger["days"] = days;
    }
    out["trigger"] = trigger;
    out["action"] = ActionName(task.Action);
    if (!task.Script.empty())
        out["script"] = task.Script;
    if (!task.Builtin.empty())
        out["builtin"] = task.Builtin;
    if (task.Option != 0)
        out["option"] = task.Option;
    if (task.OwnerId != 0)
        out["owner_id"] = task.OwnerId;
    out["created"] = task.Created;
    if (task.LastRun != 0)
        out["last_run"] = task.LastRun;
    if (task.LastOk.has_value())
        out["last_ok"] = *task.LastOk;
    if (withRuns && !task.Runs.empty()) {
        sol::table runs = lua.create_table();
        int n = 1;
        for (const Run &run : task.Runs) {
            runs[n++] = lua.create_table_with("started", run.Started, "duration_ms", run.DurationMs, "ok", run.Ok,
                                              "reason", run.Reason, "output", run.Output);
        }
        out["runs"] = runs;
    }
    return out;
}

std::optional<Task> TaskScheduler::FromTable(sol::table table) {
    Task task;
    task.Id = table.get_or<std::string>("id", "");
    task.Name = table.get_or<std::string>("name", "");
    task.Description = table.get_or<std::string>("description", "");
    task.Enabled = table.get_or("enabled", true);
    std::optional<ActionKind> action = ParseAction(table.get_or<std::string>("action", ""));
    if (!action.has_value())
        return std::nullopt;
    task.Action = *action;
    task.Script = table.get_or<std::string>("script", "");
    task.Builtin = table.get_or<std::string>("builtin", "");
    task.Option = table.get_or("option", 0);
    task.OwnerId = table.get_or<int64_t>("owner_id", 0);
    task.Created = table.get_or<int64_t>("created", 0);
    task.LastRun = table.get_or<int64_t>("last_run", 0);
    sol::object lastOk = table["last_ok"];
    if (lastOk.is<bool>())
        task.LastOk = lastOk.as<bool>();

    sol::object trigger = table["trigger"];
    if (trigger.is<sol::table>()) {
        sol::table when = trigger.as<sol::table>();
        std::optional<TriggerKind> kind = ParseKind(when.get_or<std::string>("kind", ""));
        if (!kind.has_value())
            return std::nullopt;
        task.When.Kind = *kind;
        task.When.Minutes = when.get_or("minutes", 60);
        task.When.Hour = when.get_or("hour", 3);
        task.When.Minute = when.get_or("minute", 0);
        sol::object days = when["days"];
        if (days.is<sol::table>()) {
            task.When.Days = 0;
            for (auto &[key, value] : days.as<sol::table>())
                if (value.is<int>() && value.as<int>() >= 0 && value.as<int>() <= 6)
                    task.When.Days |= static_cast<uint8_t>(1 << value.as<int>());
        }
    }

    sol::object runs = table["runs"];
    if (runs.is<sol::table>()) {
        for (auto &[key, value] : runs.as<sol::table>()) {
            if (!value.is<sol::table>())
                continue;
            sol::table entry = value.as<sol::table>();
            Run run;
            run.Started = entry.get_or<int64_t>("started", 0);
            run.DurationMs = entry.get_or<int64_t>("duration_ms", 0);
            run.Ok = entry.get_or("ok", false);
            run.Reason = entry.get_or<std::string>("reason", "");
            run.Output = entry.get_or<std::string>("output", "");
            task.Runs.push_back(std::move(run));
            if (task.Runs.size() >= kMaxRuns)
                break;
        }
    }
    return task;
}

/////////////////////// Scheduling ///////////////////////

int64_t TaskScheduler::NextTime(const Trigger &trigger, int64_t after, int64_t lastRun) {
    switch (trigger.Kind) {
    case TriggerKind::Interval: {
        const int64_t step = static_cast<int64_t>(std::max(1, trigger.Minutes)) * 60;
        int64_t next = (lastRun > 0 ? lastRun : after) + step;
        // Overdue, say because noobWarrior was closed: run soon rather than all the missed times.
        if (next <= after)
            next = after + 30;
        return next;
    }
    case TriggerKind::Daily:
        if ((trigger.Days & 0x7F) == 0)
            return 0;
        for (int offset = 0; offset <= 8; offset++) {
            const int64_t when = AtTimeOnDay(trigger, after, offset);
            if (when > after && OnDay(trigger, when))
                return when;
        }
        return 0;
    default:
        return 0;
    }
}

std::string TaskScheduler::Describe(const Trigger &trigger) {
    switch (trigger.Kind) {
    case TriggerKind::Interval: {
        const int minutes = std::max(1, trigger.Minutes);
        if (minutes == 60) return "Every hour";
        if (minutes % 60 == 0) return "Every " + std::to_string(minutes / 60) + " hours";
        if (minutes == 1) return "Every minute";
        return "Every " + std::to_string(minutes) + " minutes";
    }
    case TriggerKind::Daily: {
        static const char *names[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
        const std::string at = " at " + std::to_string(trigger.Hour) + ":" + TwoDigits(trigger.Minute);
        const uint8_t days = trigger.Days & 0x7F;
        if (days == 0x7F) return "Every day" + at;
        if (days == 0x3E) return "Weekdays" + at;
        if (days == 0x41) return "Weekends" + at;
        if (days == 0) return "Never (no days picked)";
        std::string list;
        for (int day = 0; day < 7; day++) {
            if (!((days >> day) & 1))
                continue;
            if (!list.empty())
                list += ", ";
            list += names[day];
        }
        return list + at;
    }
    case TriggerKind::Startup:
        return "When noobWarrior starts";
    case TriggerKind::Manual:
    default:
        return "Only when run by hand";
    }
}

std::string TaskScheduler::Describe(SaveResult result) {
    switch (result) {
    case SaveResult::Saved: return "";
    case SaveResult::NotFound: return "That task doesn't exist any more.";
    case SaveResult::BadName: return "Give the task a name, up to 100 characters.";
    case SaveResult::BadSchedule: return "That schedule isn't valid. Intervals are 1 minute to 30 days, times are 0:00 to 23:59, and a daily task needs at least one day.";
    case SaveResult::BadAction: default: return "Give the task something to run.";
    }
}

/////////////////////// TaskScheduler ///////////////////////

TaskScheduler::TaskScheduler(Core *core) : mCore(core) {
    AddBuiltins();
}

TaskScheduler::~TaskScheduler() {
    if (mTimer != nullptr)
        event_free(mTimer);
}

fs::path TaskScheduler::GetFilePath() const {
    return mCore->GetUserDataDir() / "tasks.luau";
}

void TaskScheduler::AddBuiltins() {
    for (const BuiltinInfo &info : Builtins()) {
        auto task = std::make_unique<Task>();
        task->Id = std::string("builtin.") + info.Id;
        task->Name = info.Name;
        task->Description = info.Description;
        task->Enabled = info.Enabled;
        task->When = info.When;
        task->Action = ActionKind::Builtin;
        task->Builtin = info.Id;
        task->Option = info.Option;
        mTasks.push_back(std::move(task));
    }
}

void TaskScheduler::Load() {
    std::string error;
    std::optional<sol::table> data = LoadLuauData(*mCore->GetLuaState(), GetFilePath(), error);
    if (!data.has_value()) {
        if (!error.empty())
            mCore->Out("TaskScheduler", "Couldn't read tasks.luau, so no saved tasks were loaded: {}", error);
        return;
    }
    sol::object list = (*data)["tasks"];
    if (!list.is<sol::table>())
        return;
    for (auto &[key, value] : list.as<sol::table>()) {
        if (!value.is<sol::table>())
            continue;
        std::optional<Task> loaded = FromTable(value.as<sol::table>());
        if (!loaded.has_value() || loaded->Id.empty())
            continue;
        if (Task *existing = FindMutable(loaded->Id); existing != nullptr && existing->IsBuiltin()) {
            // What a built-in does comes from the code. Only its settings and history are saved.
            existing->Enabled = loaded->Enabled;
            existing->When = loaded->When;
            existing->Option = loaded->Option;
            existing->LastRun = loaded->LastRun;
            existing->LastOk = loaded->LastOk;
            existing->Runs = std::move(loaded->Runs);
            continue;
        }
        if (loaded->IsBuiltin() || FindMutable(loaded->Id) != nullptr)
            continue;
        mTasks.push_back(std::make_unique<Task>(std::move(*loaded)));
    }
}

void TaskScheduler::Persist() {
    sol::state_view lua = *mCore->GetLuaState();
    sol::table list = lua.create_table();
    int n = 1;
    for (const auto &task : mTasks) {
        sol::table entry = ToTable(lua, *task, true);
        if (task->IsBuiltin()) {
            // A built-in's name and description come from the code, so only its settings are kept.
            entry["name"] = sol::lua_nil;
            entry["description"] = sol::lua_nil;
            entry["created"] = sol::lua_nil;
        }
        list[n++] = entry;
    }
    sol::table root = lua.create_table_with("tasks", list);

    sol::object serpentObject = lua["serpent"];
    if (!serpentObject.is<sol::table>())
        return;
    sol::protected_function block = serpentObject.as<sol::table>()["block"];
    sol::table options = lua.create_table_with("indent", "    ", "comment", false);
    sol::protected_function_result result = block(root, options);
    if (!result.valid()) {
        sol::error err = result;
        mCore->Out("TaskScheduler", "Couldn't save tasks.luau: {}", err.what());
        return;
    }

    // Written beside it and moved into place, so a crash mid-write can't leave half a file.
    const fs::path path = GetFilePath();
    const fs::path temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << "-- noobWarrior's scheduled tasks. Edit them in the control panel's Task Scheduler.\n";
        file << "return " << result.get<std::string>() << "\n";
        if (!file.good()) {
            mCore->Out("TaskScheduler", "Couldn't save tasks.luau");
            return;
        }
    }
    std::error_code ec;
    fs::rename(temporary, path, ec);
    if (ec)
        mCore->Out("TaskScheduler", "Couldn't save tasks.luau: {}", ec.message());
}

namespace {
void OnSchedulerTimer(evutil_socket_t, short, void *self) {
    static_cast<TaskScheduler *>(self)->Tick();
}
}

void TaskScheduler::Start() {
    if (mTimer != nullptr)
        return;
    Load();

    const int64_t now = Now();
    std::vector<std::pair<std::string, std::string>> due;
    for (const auto &task : mTasks) {
        task->NextRun = NextTime(task->When, now, task->LastRun);
        if (!task->Enabled)
            continue;
        if (task->When.Kind == TriggerKind::Startup) {
            due.emplace_back(task->Id, "startup");
        } else if (task->When.Kind == TriggerKind::Daily && task->LastRun > 0) {
            // Like Windows' "run as soon as possible after a missed start": noobWarrior was closed
            // at the time, so run it now instead of waiting a whole day.
            const int64_t previous = PreviousDailyTime(task->When, now);
            if (previous > task->LastRun)
                due.emplace_back(task->Id, "missed");
        }
    }

    mTimer = event_new(mCore->GetEventBase(), -1, EV_PERSIST, OnSchedulerTimer, this);
    timeval interval { kTickSeconds, 0 };
    event_add(mTimer, &interval);

    for (const auto &[id, reason] : due)
        if (Task *task = FindMutable(id))
            Execute(*task, reason);
    if (due.empty())
        Persist();
}

bool TaskScheduler::IsStarted() const {
    return mTimer != nullptr;
}

void TaskScheduler::Tick() {
    const int64_t now = Now();
    // Collected first, since a task's own commands can add or change tasks.
    std::vector<std::string> due;
    for (const auto &task : mTasks)
        if (task->Enabled && !task->Running && task->NextRun > 0 && task->NextRun <= now)
            due.push_back(task->Id);
    for (const std::string &id : due) {
        Task *task = FindMutable(id);
        if (task == nullptr)
            continue;
        Execute(*task, "schedule");
    }
}

std::vector<const Task *> TaskScheduler::GetTasks() const {
    std::vector<const Task *> out;
    for (const auto &task : mTasks)
        out.push_back(task.get());
    return out;
}

const Task *TaskScheduler::Find(const std::string &id) const {
    for (const auto &task : mTasks)
        if (task->Id == id)
            return task.get();
    return nullptr;
}

Task *TaskScheduler::FindMutable(const std::string &id) {
    return const_cast<Task *>(Find(id));
}

TaskScheduler::SaveResult TaskScheduler::Save(const Task &input, std::string *id) {
    const Trigger &when = input.When;
    if (when.Kind == TriggerKind::Interval && (when.Minutes < 1 || when.Minutes > 60 * 24 * 30))
        return SaveResult::BadSchedule;
    if (when.Kind == TriggerKind::Daily &&
        (when.Hour < 0 || when.Hour > 23 || when.Minute < 0 || when.Minute > 59 || (when.Days & 0x7F) == 0))
        return SaveResult::BadSchedule;

    Task *task = input.Id.empty() ? nullptr : FindMutable(input.Id);
    if (!input.Id.empty() && task == nullptr)
        return SaveResult::NotFound;

    if (task != nullptr && task->IsBuiltin()) {
        task->Enabled = input.Enabled;
        task->When = input.When;
        if (input.Option > 0)
            task->Option = std::min(input.Option, 3650);
    } else {
        if (input.Name.empty() || input.Name.size() > 100)
            return SaveResult::BadName;
        if (input.Action == ActionKind::Builtin || input.Script.find_first_not_of(" \t\r\n") == std::string::npos)
            return SaveResult::BadAction;
        if (task == nullptr) {
            mTasks.push_back(std::make_unique<Task>());
            task = mTasks.back().get();
            task->Id = RandomId();
            task->Created = Now();
        }
        task->Name = input.Name;
        task->Description = input.Description;
        task->Enabled = input.Enabled;
        task->When = input.When;
        task->Action = input.Action;
        task->Script = input.Script;
        task->OwnerId = input.OwnerId;
    }
    task->NextRun = NextTime(task->When, Now(), task->LastRun);
    if (id != nullptr)
        *id = task->Id;
    Persist();
    return SaveResult::Saved;
}

bool TaskScheduler::Delete(const std::string &id) {
    auto it = std::find_if(mTasks.begin(), mTasks.end(), [&](const auto &task) { return task->Id == id; });
    if (it == mTasks.end() || (*it)->IsBuiltin() || (*it)->Running)
        return false;
    mTasks.erase(it);
    Persist();
    return true;
}

std::optional<TaskScheduler::Run> TaskScheduler::RunNow(const std::string &id) {
    Task *task = FindMutable(id);
    if (task == nullptr || task->Running)
        return std::nullopt;
    return Execute(*task, "manual");
}

TaskScheduler::Run TaskScheduler::Execute(Task &task, const std::string &reason) {
    Run run;
    run.Started = Now();
    run.Reason = reason;
    task.Running = true;
    const auto start = std::chrono::steady_clock::now();
    std::string output;
    bool ok = false;
    try {
        ok = task.IsBuiltin() ? RunBuiltin(task, output) : RunConsole(task, output);
    } catch (const std::exception &e) {
        output += std::string("\nIt stopped with an error: ") + e.what();
        ok = false;
    }
    task.Running = false;
    run.DurationMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    run.Ok = ok;
    if (output.size() > kMaxOutput) {
        output.resize(kMaxOutput);
        output += "\n[The rest of the output was cut off.]";
    }
    run.Output = output;

    task.LastRun = run.Started;
    task.LastOk = ok;
    task.Runs.push_front(run);
    while (task.Runs.size() > kMaxRuns)
        task.Runs.pop_back();
    task.NextRun = NextTime(task.When, Now(), task.LastRun);
    mCore->Out("TaskScheduler", "\"{}\" {} in {} ms", task.Name, ok ? "finished" : "failed", run.DurationMs);
    Persist();
    return run;
}

bool TaskScheduler::RunConsole(Task &task, std::string &output) {
    std::ostringstream out;
    Console console(mCore, &out, nullptr);
    console.SetInteractive(false);

    // Commands run with the rank of whoever saved the task, as it is now, so taking someone's rank
    // away or banning them also stops their tasks.
    if (task.OwnerId != 0) {
        EmuDb *db = mCore->GetEmuDbManager()->GetMasterDatabase();
        std::optional<AuthUtil::SessionUser> owner = AuthUtil::GetAccount(db, task.OwnerId);
        if (!owner.has_value()) {
            output = "The account this task runs as doesn't exist any more, so it didn't run.";
            return false;
        }
        if (AuthUtil::GetActiveBan(db, owner->id).has_value()) {
            output = "The account this task runs as (" + owner->name + ") is banned, so it didn't run.";
            return false;
        }
        console.SetUser(*owner);
    }

    std::vector<std::string> lines;
    std::istringstream script(task.Script);
    for (std::string line; std::getline(script, line);) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        lines.push_back(line);
    }

    if (task.Action == ActionKind::Luau) {
        // One chunk, not line by line like the prompt, so locals reach the whole script.
        auto command = console.GetCommands().find("lua");
        auto *lua = command != console.GetCommands().end() ? dynamic_cast<LuaCommand *>(command->second.get()) : nullptr;
        if (lua == nullptr || !console.CanUse("lua")) {
            output = "The account this task runs as isn't allowed to run Luau (it needs emu.permissions.control_panel.execute).";
            return false;
        }
        const bool finished = lua->RunScript(&console, task.Script, task.Name);
        output = out.str();
        return finished && console.GetFailedCount() == 0;
    }

    for (const std::string &line : lines) {
        const size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '#')
            continue;
        console.SubmitLine(line.substr(first));
        if (!console.IsRunning())
            break;
    }
    // A command like "lua" with nothing after it opens a prompt that the rest of the lines then
    // feed. Left open at the end, its last part never ran.
    const bool unfinished = console.InMode();
    output = out.str();
    if (unfinished)
        output += "\nThe task ended with a prompt still open, like \"lua\" without \"exit\", so its last part didn't run.";
    return console.GetFailedCount() == 0 && !unfinished;
}

bool TaskScheduler::RunBuiltin(Task &task, std::string &output) {
    if (task.Builtin == "sessions") {
        Registry *reg = mCore->GetRegistry();
        const int64_t ttl = (reg != nullptr ? reg->GetKeyValue<int64_t>("emu.auth.session_ttl_days").value_or(30) : 30) * 86400;
        if (ttl <= 0) {
            output = "Logins never expire, because emu.auth.session_ttl_days is 0, so there's nothing to clear.";
            return true;
        }
        int removed = 0;
        for (EmuDb *db : mCore->GetEmuDbManager()->GetMountedDatabases())
            if (db != nullptr && !db->Fail() && db->AllowsRuntimeWrites())
                removed += AuthUtil::ReapExpiredSessions(db, ttl);
        output = "Removed " + std::to_string(removed) + (removed == 1 ? " expired login." : " expired logins.");
        return true;
    }

    if (task.Builtin == "temp") {
        const int removed = FileBrowser::ClearOldZips(mCore, std::chrono::hours(1));
        output = "Removed " + std::to_string(removed) + (removed == 1 ? " old download zip." : " old download zips.");
        return true;
    }

    if (task.Builtin == "logs") {
        const int days = std::max(1, task.Option);
        const auto cutoff = fs::file_time_type::clock::now() - std::chrono::hours(24 * days);
        std::error_code ec;
        const fs::path current = fs::weakly_canonical(mCore->GetLogPath(), ec);
        int removed = 0;
        for (fs::recursive_directory_iterator it(mCore->GetUserDataDir() / NW_PATH_LOGS, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code itemEc;
            if (!it->is_regular_file(itemEc) || it->path().extension() != ".log")
                continue;
            if (fs::weakly_canonical(it->path(), itemEc) == current)
                continue;
            if (it->last_write_time(itemEc) < cutoff && fs::remove(it->path(), itemEc))
                removed++;
        }
        output = "Deleted " + std::to_string(removed) + (removed == 1 ? " log file" : " log files") +
                 " older than " + std::to_string(days) + (days == 1 ? " day." : " days.");
        return true;
    }

    if (task.Builtin == "backup") {
        EmuDbManager *manager = mCore->GetEmuDbManager();
        std::vector<EmuDb *> databases = manager->GetUserMountedDatabases();
        if (EmuDb *master = manager->GetMasterDatabase(); master != nullptr &&
            std::find(databases.begin(), databases.end(), master) == databases.end())
            databases.insert(databases.begin(), master);

        const std::string folderName = FileStamp(Now());
        const fs::path folder = mCore->GetUserDataDir() / "backups" / folderName;
        std::error_code ec;
        fs::create_directories(folder, ec);
        if (ec) {
            output = "Couldn't make the backup folder: " + ec.message();
            return false;
        }

        bool ok = true;
        std::set<std::string> used;
        std::ostringstream log;
        for (EmuDb *db : databases) {
            if (db == nullptr || db->Fail() || db->GetFilePath().empty())
                continue;
            std::string name = ToUtf8(db->GetFilePath().filename());
            for (int i = 2; used.contains(name); i++)
                name = ToUtf8(db->GetFilePath().stem()) + " (" + std::to_string(i) + ")" + ToUtf8(db->GetFilePath().extension());
            used.insert(name);

            // SQLite's online backup copies a consistent snapshot of a database that's in use.
            sqlite3 *target = nullptr;
            const std::string targetPath = ToUtf8(folder / fs::path(std::u8string(name.begin(), name.end())));
            int rc = sqlite3_open_v2(targetPath.c_str(), &target, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
            if (rc == SQLITE_OK) {
                sqlite3_backup *backup = sqlite3_backup_init(target, "main", db->Get(), "main");
                if (backup != nullptr) {
                    sqlite3_backup_step(backup, -1);
                    sqlite3_backup_finish(backup);
                }
                rc = sqlite3_errcode(target);
            }
            if (target != nullptr)
                sqlite3_close(target);
            if (rc == SQLITE_OK) {
                log << "Backed up " << name << "\n";
            } else {
                ok = false;
                log << "Couldn't back up " << name << " (SQLite error " << rc << ")\n";
            }
        }

        // Keep only the newest backups. The folder names sort by date.
        const int keep = std::max(1, task.Option);
        std::vector<std::string> folders;
        for (fs::directory_iterator it(mCore->GetUserDataDir() / "backups", ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code itemEc;
            if (it->is_directory(itemEc))
                folders.push_back(ToUtf8(it->path().filename()));
        }
        std::sort(folders.begin(), folders.end());
        int deleted = 0;
        while (static_cast<int>(folders.size()) > keep) {
            if (FileBrowser::Delete(mCore, FileBrowser::Root::Data, { "backups/" + folders.front() }) == FileBrowser::Error::None)
                deleted++;
            folders.erase(folders.begin());
        }
        log << "Saved to backups/" << folderName;
        if (deleted > 0)
            log << ", and deleted " << deleted << (deleted == 1 ? " older backup." : " older backups.");
        output = log.str();
        return ok;
    }

    output = "noobWarrior doesn't know the built-in task \"" + task.Builtin + "\".";
    return false;
}
