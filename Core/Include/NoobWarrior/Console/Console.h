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
// File: Console.h
// Started by: Hattozo
// Started on: 5/9/2026
// Description:
#pragma once
#include <NoobWarrior/Console/Command/Command.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>

#include <string>
#include <unordered_map>
#include <sstream>
#include <ostream>
#include <istream>
#include <memory>
#include <optional>
#include <functional>
#include <vector>

namespace NoobWarrior {
class Core;
class Console {
public:
    Console(Core* core, std::ostream* out = nullptr, std::istream* in = nullptr);
    ~Console();

    // Blocks, reading lines from the input stream until it closes or the console stops.
    int Exec();

    // For hosts that run their own event loop: Start() prints the welcome text and first prompt,
    // then each line of input goes to SubmitLine() as it arrives.
    void Start();
    void SubmitLine(const std::string &line);
    bool IsRunning() const;

    // A non-interactive console prints no welcome text or prompts, for running scripts.
    void SetInteractive(bool interactive);
    // How many lines named a command that doesn't exist or that the user may not run, or failed some other way.
    int GetFailedCount() const;
    void MarkFailed();

    // A mode takes over the console's input until it's popped, like the Luau prompt.
    struct InputMode {
        std::function<std::string()> Prompt;
        std::function<void(const std::string &line)> OnLine;
        // Ctrl+C on a terminal: drop whatever the mode has half-read. Optional.
        std::function<void()> OnInterrupt;
    };
    void PushMode(InputMode mode);
    void PopMode();
    // Whether a command like the Luau prompt is still waiting for more input.
    bool InMode() const;

    // Ctrl+C: abandons the current line (and a mode's unfinished input) and shows a fresh prompt.
    void Interrupt();
    // Ctrl+D on an empty line: leaves the current mode, or stops the console when there's none.
    void EndOfInput();

    // Who the console runs commands as. A console starts out as the host: someone at the machine
    // itself, who may run anything. Giving it a user makes every command check that user's rank.
    void SetUser(const AuthUtil::SessionUser &user);
    void ClearUser();
    const std::optional<AuthUtil::SessionUser>& GetUser() const;
    bool IsHost() const;
    bool HasPermission(const std::string &permission) const;
    bool CanUse(const std::string &commandName) const;

    void Stop();
    // permission is an emu.permissions.* name the user needs to run the command, or "" for anyone.
    void RegisterCommand(const std::string &name, std::unique_ptr<Command> command, const std::string &desc = "",
                         const std::string &permission = "");
    void RegisterAlias(const std::string &name, const std::string &alias);
    // Does nothing if something else has replaced the command since.
    void UnregisterCommand(const std::string &name, const Command *command);
    std::weak_ptr<void> GetLifetimeToken() const { return mLifetime; }

    Core* GetCore();

    const std::unordered_map<std::string, std::unique_ptr<Command>>& GetCommands() const;
    const std::unordered_map<std::string, std::string>& GetAliases() const;
    const std::unordered_map<std::string, std::string>& GetDescriptions() const;

    std::ostream* GetOutputStream();
    std::istream* GetInputStream();
protected:
    std::unordered_map<std::string, std::unique_ptr<Command>> mCommands;
    std::unordered_map<std::string, std::string> mAliases;
    std::unordered_map<std::string, std::string> mDescriptions;
    std::unordered_map<std::string, std::string> mPermissions;
private:
    void Prompt();

    bool mRunning;
    bool mInteractive { true };
    int mFailed { 0 };
    Core* mCore;
    std::ostream* mOut;
    std::istream* mIn;
    bool mOwningInStream { false };
    bool mOwningOutStream { false };
    std::optional<AuthUtil::SessionUser> mUser;
    std::vector<InputMode> mModes;
    std::shared_ptr<void> mLifetime { std::make_shared<char>() };
};
}