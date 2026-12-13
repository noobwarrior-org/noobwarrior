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
// File: ServerCommand.cpp
// Started by: Hattozo
// Started on: 12/12/2026
// Description: Shows the server's status and starts, stops or restarts the emulator.
#include <NoobWarrior/Console/Command/ServerCommand.h>
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/NoobWarrior.h>

#include <format>

using namespace NoobWarrior;

static void Status(CommandContext &ctx) {
    Core *core = ctx.GetCore();
    Registry *reg = core->GetRegistry();
    bool running = core->IsServerEmulatorRunning();
    ctx.Reply(std::format("Emulator:   {} (http {}, https {})",
                          running ? "\x1b[32mrunning\x1b[0m" : "\x1b[31mstopped\x1b[0m",
                          reg->GetKeyValue<uint16_t>("emu.http_port").value_or(8080),
                          reg->GetKeyValue<uint16_t>("emu.https_port").value_or(53640)));
    std::vector<EmuDb*> dbs = core->GetEmuDbManager()->GetMountedDatabases();
    EmuDb *master = core->GetEmuDbManager()->GetMasterDatabase();
    ctx.Reply(std::format("Databases:  {} mounted, master is {}", dbs.size(),
                          master != nullptr ? master->GetFileName() : "none"));
    if (master != nullptr)
        ctx.Reply(std::format("Accounts:   {} (registration {})", AuthUtil::ListLocalAccounts(master).size(),
                              AuthUtil::RegistrationMode(reg)));
    std::vector<ChildProcess> children = core->GetRunningChildProcesses();
    ctx.Reply(std::format("Processes:  {}", children.size()));
    for (const ChildProcess &child : children)
        ctx.Reply(std::format("  {:>7}  {}", child.Pid, child.Name));
    for (const PreparingServerPlace &place : core->GetPreparingServerPlaces())
        ctx.Reply(std::format("  preparing place {}", place.PlaceId));
}

void ServerCommand::Main(CommandContext& ctx) {
    Console *console = ctx.GetConsole();
    Core *core = ctx.GetCore();
    std::string sub = ctx.Args.empty() ? "status" : ctx.Args[0];
    if (sub == "status")
        return Status(ctx);
    if (sub != "start" && sub != "stop" && sub != "restart") {
        ctx.Reply("Usage: server [status|start|stop|restart]");
        console->MarkFailed();
        return;
    }
    if (!console->HasPermission("control_panel.execute")) {
        ctx.Reply("Your rank isn't high enough to do that (emu.permissions.control_panel.execute).");
        console->MarkFailed();
        return;
    }
    if (sub == "start") {
        if (core->IsServerEmulatorRunning())
            return ctx.Reply("The emulator is already running.");
        core->StartServerEmulator();
    } else if (sub == "stop")
        core->StopServerEmulator();
    else
        core->RestartServerEmulator();
    ctx.Reply(core->IsServerEmulatorRunning() ? "The emulator is running." : "The emulator is stopped.");
}
