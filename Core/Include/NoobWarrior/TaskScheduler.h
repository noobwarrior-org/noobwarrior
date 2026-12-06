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
// File: TaskScheduler.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Runs shell commands, Luau and noobWarrior's own upkeep on a schedule. Tasks and their
//              recent runs are kept in <userdata>/tasks.luau. It ticks on the core's event loop, so it
//              runs wherever the core does, in the desktop app or the CLI.
#pragma once
#include <sol/sol.hpp>

#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct event;

namespace NoobWarrior {
class Core;
class TaskScheduler {
public:
    enum class TriggerKind { Interval, Daily, Startup, Manual };
    enum class ActionKind { Command, Luau, Builtin };

    struct Trigger {
        TriggerKind Kind { TriggerKind::Daily };
        int Minutes { 60 };       // Interval: how often
        int Hour { 3 };           // Daily: when, in local time
        int Minute { 0 };
        uint8_t Days { 0x7F };    // Daily: which weekdays, bit 0 is Sunday
    };

    struct Run {
        int64_t Started { 0 };    // Unix time
        int64_t DurationMs { 0 };
        bool Ok { false };
        std::string Reason;       // "schedule", "missed", "startup" or "manual"
        std::string Output;
    };

    struct Task {
        std::string Id;
        std::string Name;
        std::string Description;
        bool Enabled { true };
        Trigger When;
        ActionKind Action { ActionKind::Command };
        std::string Script;       // Command: one shell line per line. Luau: the code.
        std::string Builtin;      // Builtin: which one, like "sessions"
        int Option { 0 };         // Builtin: days of logs to keep, or backups to keep
        int64_t OwnerId { 0 };    // whose rank commands run with; 0 means the host
        int64_t Created { 0 };
        int64_t LastRun { 0 };
        std::optional<bool> LastOk;
        int64_t NextRun { 0 };    // 0 when it isn't scheduled
        bool Running { false };
        std::deque<Run> Runs;     // newest first

        bool IsBuiltin() const { return Action == ActionKind::Builtin; }
    };

    enum class SaveResult { Saved, NotFound, BadName, BadSchedule, BadAction };

    explicit TaskScheduler(Core *core);
    ~TaskScheduler();

    // Loads the saved tasks, runs the startup ones and anything a daily schedule missed while
    // noobWarrior was closed, then starts checking every few seconds.
    void Start();
    bool IsStarted() const;

    std::vector<const Task *> GetTasks() const;
    const Task *Find(const std::string &id) const;

    // Adds a task when its Id is empty, or changes the one with that Id. A built-in task only takes
    // changes to Enabled, the schedule and its option.
    SaveResult Save(const Task &task, std::string *id = nullptr);
    // Built-in tasks and a task that's running can't be deleted.
    bool Delete(const std::string &id);
    // Runs a task straight away, whether it's enabled or not.
    std::optional<Run> RunNow(const std::string &id);

    static std::string Describe(const Trigger &trigger);
    static std::string Describe(SaveResult result);
    // The first time after `after` that the trigger fires, or 0 if it never does by itself.
    static int64_t NextTime(const Trigger &trigger, int64_t after, int64_t lastRun);

    // A task as a Luau table, the shape tasks.luau and the core.*Task functions use.
    static sol::table ToTable(sol::state_view lua, const Task &task, bool withRuns);
    static std::optional<Task> FromTable(sol::table table);

    std::filesystem::path GetFilePath() const;
    // Runs whatever is due. The timer calls it every few seconds.
    void Tick();

    static constexpr size_t kMaxRuns = 10;
    static constexpr size_t kMaxOutput = 32 * 1024;
private:
    void Load();
    void Persist();
    void AddBuiltins();
    Task *FindMutable(const std::string &id);
    Run Execute(Task &task, const std::string &reason);
    bool RunBuiltin(Task &task, std::string &output);
    bool RunConsole(Task &task, std::string &output);

    Core *mCore;
    event *mTimer { nullptr };
    std::vector<std::unique_ptr<Task>> mTasks;
};
}
