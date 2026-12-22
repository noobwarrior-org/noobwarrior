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
// File: Console.cpp
// Started by: Hattozo
// Started on: 5/9/2026
// Description:
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/Console/Command/HelpCommand.h>
#include <NoobWarrior/Console/Command/ExitCommand.h>
#include <NoobWarrior/Console/Command/StudioCommand.h>
#include <NoobWarrior/Console/Command/LuaCommand.h>
#include <NoobWarrior/Console/Command/AccountCommand.h>
#include <NoobWarrior/Console/Command/DbCommand.h>
#include <NoobWarrior/Console/Command/ServerCommand.h>
#include <NoobWarrior/NoobWarrior.h>
#include <sstream>

using namespace NoobWarrior;

Console::Console(Core* core, std::ostream* out, std::istream* in) :
    mRunning(true),
    mCore(core)
{
    mOut = out;
    mIn = in;
    if (mOut == nullptr) {
        mOut = new std::ostringstream();
        mOwningOutStream = true;
    }
    if (mIn == nullptr) {
        mIn = new std::istringstream();
        mOwningInStream = true;
    }

    RegisterCommand("help", std::make_unique<HelpCommand>(), "Gives a list of all available commands.");
    RegisterAlias("help", "cmds");

    RegisterCommand("exit", std::make_unique<ExitCommand>(), "Stops the console.");
    RegisterAlias("exit", "quit");

    RegisterCommand("studio", std::make_unique<StudioCommand>(), "Launches Roblox Studio.", "control_panel.execute");
    RegisterAlias("studio", "launch-studio");

    RegisterCommand("lua", std::make_unique<LuaCommand>(), "Runs Luau, or opens a Luau prompt when given nothing.", "control_panel.execute");
    RegisterAlias("lua", "luau");

    RegisterCommand("account", std::make_unique<AccountCommand>(), "Creates, ranks, bans and deletes accounts. Type \"account help\".", "access.control_panel");
    RegisterAlias("account", "accounts");
    RegisterAlias("account", "user");

    RegisterCommand("db", std::make_unique<DbCommand>(), "Lists, mounts and maintains databases. Type \"db help\".", "control_panel.execute");
    RegisterAlias("db", "database");

    RegisterCommand("server", std::make_unique<ServerCommand>(), "Shows the server's status, or starts, stops or restarts the emulator.", "access.control_panel");
    RegisterAlias("server", "status");

    mCore->GetConsoleAddedSignal()->Fire(this);
}

Console::~Console() {
    if (mOwningOutStream) {
        NOOBWARRIOR_FREE_PTR(mOut)
    }
    if (mOwningInStream) {
        NOOBWARRIOR_FREE_PTR(mIn)
    }
}

int Console::Exec() {
    Start();
    std::string input;
    while (mRunning && std::getline(*mIn, input))
        SubmitLine(input);
    mRunning = false;
    return 0;
}

void Console::Start() {
    if (mInteractive) {
        *mOut << "\x1b[33mnoobWarrior v"
                NOOBWARRIOR_VERSION
                " \x1b[35mShell\n\x1b[36mType \"help\" for commands. Type \"about\" to see credits. Type \"exit\" to quit.\x1b[0m\n";
        if (mUser.has_value())
            *mOut << "\x1b[36mSigned in as " << mUser->name << ".\x1b[0m\n";
    }
    Prompt();
}

void Console::Prompt() {
    if (!mInteractive || !mRunning)
        return;
    if (!mModes.empty()) {
        *mOut << mModes.back().Prompt() << std::flush;
        return;
    }
    if (mUser.has_value())
        *mOut << mUser->name;
    *mOut << "> " << std::flush;
}

void Console::SubmitLine(const std::string &line) {
    if (!mRunning)
        return;
    if (!mModes.empty()) {
        // Copied first, since the handler may pop its own mode.
        auto onLine = mModes.back().OnLine;
        onLine(line);
        Prompt();
        return;
    }

    CommandContext ctx(this);
    std::istringstream words(line);
    std::string cmdName;
    words >> cmdName;
    for (std::string word; words >> word;)
        ctx.Args.push_back(word);
    if (!mCommands.contains(cmdName) && mAliases.contains(cmdName))
        cmdName = mAliases[cmdName];
    if (mCommands.contains(cmdName)) {
        if (CanUse(cmdName))
            mCommands[cmdName]->Main(ctx);
        else {
            *mOut << "Your rank isn't high enough to use " << cmdName << "." << std::endl;
            mFailed++;
        }
    } else if (!cmdName.empty()) {
        *mOut << "Command " << cmdName << " not found" << std::endl;
        mFailed++;
    }

    Prompt();
}

void Console::SetInteractive(bool interactive) {
    mInteractive = interactive;
}

int Console::GetFailedCount() const {
    return mFailed;
}

void Console::MarkFailed() {
    mFailed++;
}

void Console::PushMode(InputMode mode) {
    mModes.push_back(std::move(mode));
}

void Console::PopMode() {
    if (!mModes.empty())
        mModes.pop_back();
}

bool Console::InMode() const {
    return !mModes.empty();
}

void Console::Interrupt() {
    if (!mRunning)
        return;
    if (!mModes.empty() && mModes.back().OnInterrupt)
        mModes.back().OnInterrupt();
    Prompt();
}

void Console::EndOfInput() {
    if (!mRunning)
        return;
    if (mModes.empty()) {
        Stop();
        return;
    }
    PopMode();
    Prompt();
}

void Console::SetUser(const AuthUtil::SessionUser &user) {
    mUser = user;
}

void Console::ClearUser() {
    mUser.reset();
}

const std::optional<AuthUtil::SessionUser>& Console::GetUser() const {
    return mUser;
}

bool Console::IsHost() const {
    return !mUser.has_value();
}

bool Console::HasPermission(const std::string &permission) const {
    if (IsHost())
        return true;
    return AuthUtil::HasPermission(mCore->GetRegistry(), *mUser, permission);
}

bool Console::CanUse(const std::string &commandName) const {
    auto it = mPermissions.find(commandName);
    return it == mPermissions.end() || it->second.empty() || HasPermission(it->second);
}

bool Console::IsRunning() const {
    return mRunning;
}

void Console::Stop() {
    mRunning = false;
}

void Console::RegisterCommand(const std::string &name, std::unique_ptr<Command> cmd, const std::string &desc,
                              const std::string &permission) {
    mCommands[name] = std::move(cmd);
    mDescriptions[name] = !desc.empty() ? desc : "No description available.";
    mPermissions[name] = permission;
}

void Console::UnregisterCommand(const std::string &name, const Command *command) {
    const auto it = mCommands.find(name);
    if (it == mCommands.end() || it->second.get() != command)
        return;
    mCommands.erase(it);
    mDescriptions.erase(name);
    mPermissions.erase(name);
}

void Console::RegisterAlias(const std::string &name, const std::string &alias) {
    mAliases[alias] = name;
}

Core* Console::GetCore() {
    return mCore;
}

const std::unordered_map<std::string, std::unique_ptr<Command>>& Console::GetCommands() const {
    return mCommands;
}

const std::unordered_map<std::string, std::string>& Console::GetAliases() const {
    return mAliases;
}

const std::unordered_map<std::string, std::string>& Console::GetDescriptions() const {
    return mDescriptions;
}

std::ostream* Console::GetOutputStream() {
    return mOut;
}

std::istream* Console::GetInputStream() {
    return mIn;
}
