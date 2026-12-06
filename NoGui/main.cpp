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
// File: main.cpp
// Started by: Hattozo
// Started on: 2/27/2025
// Description: The command-line program. It runs the same core as the desktop app, pumping its event
//              loop itself so the servers keep answering while the shell waits for input.
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/NoobWarrior.h>

#include <event2/event.h>

#include <csignal>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace {
// Lets the stdin reader thread hand lines to the event loop, and makes it stop once the core is gone.
struct InputBridge {
    std::mutex Mutex;
    NoobWarrior::Core *Core { nullptr };
};

void OnStopSignal(evutil_socket_t, short, void *quit) {
    *static_cast<bool*>(quit) = true;
}

void OnKeepAlive(evutil_socket_t, short, void *) {}
}

int main(int argc, char* argv[]) {
    bool startShell = true;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--no-shell") == 0)
            startShell = false;
    }

    NoobWarrior::Init init {};
    init.ArgCount = argc;
    init.ArgVec = argv;
    std::error_code ec;
    init.Portable = std::filesystem::exists(std::filesystem::absolute(argv[0], ec).parent_path() / "NW_PORTABLE", ec);
    init.InstallDataRelativePath = "";
    // A script runs its commands and exits, so it shouldn't take the emulator's ports from a running instance.
    init.AutoStartServerEmulator = startShell;
    // Scripts read the commands' output from stdout, so log lines only go to the log file.
    NoobWarrior::gLog_PrintToStdOut = startShell;
    NoobWarrior::Core core(init);
    if (core.Fail()) {
        std::cerr << "noobWarrior failed to start." << std::endl;
        return 1;
    }

    event_base *base = core.GetEventBase();
    bool quit = false;
    event *onInterrupt = evsignal_new(base, SIGINT, OnStopSignal, &quit);
    event *onTerminate = evsignal_new(base, SIGTERM, OnStopSignal, &quit);
    event_add(onInterrupt, nullptr);
    event_add(onTerminate, nullptr);
    // A blocking loop iteration returns at once when nothing is pending, so keep one timer around.
    event *keepAlive = event_new(base, -1, EV_PERSIST, OnKeepAlive, nullptr);
    timeval second { 1, 0 };
    event_add(keepAlive, &second);

    // --no-shell is for batch scripts: commands come from stdin with no welcome text or prompts.
    if (startShell) {
        puts("\x1b[34mDon't want the CLI to open a shell? Start the program with the --no-shell flag.\x1b[0m");
        fflush(stdout);
    }
    NoobWarrior::Console console(&core, &std::cout, &std::cin);
    console.SetInteractive(startShell);
    console.Start();

    auto bridge = std::make_shared<InputBridge>();
    bridge->Core = &core;
    NoobWarrior::Console *consolePtr = &console;
    // Reading stdin blocks, and a console handle can't be watched by libevent on Windows, so a thread
    // reads it and passes each line to the event loop.
    std::thread([bridge, consolePtr] {
        std::string line;
        bool open = true;
        while (open) {
            open = static_cast<bool>(std::getline(std::cin, line));
            std::lock_guard<std::mutex> lock(bridge->Mutex);
            if (bridge->Core == nullptr)
                return;
            if (open)
                bridge->Core->RunOnEventLoop([consolePtr, line] { consolePtr->SubmitLine(line); });
            else
                bridge->Core->RunOnEventLoop([consolePtr] { consolePtr->Stop(); });
        }
    }).detach();

    while (!quit && console.IsRunning())
        core.ProcessEvents(true);

    {
        std::lock_guard<std::mutex> lock(bridge->Mutex);
        bridge->Core = nullptr;
    }
    event_free(keepAlive);
    event_free(onTerminate);
    event_free(onInterrupt);
    return console.GetFailedCount() > 0 ? 1 : 0;
}
