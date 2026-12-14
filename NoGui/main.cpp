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
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#if !defined(_WIN32)
#include <event2/buffer.h>
#include <event2/bufferevent.h>
#include <event2/listener.h>

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <fcntl.h>
#include <unistd.h>

#include <cstddef>
#include <list>
#include <sstream>
#endif

namespace {
struct Options {
    bool Shell { true };
    bool Service { false };
    bool Attach { false };
    bool Local { false };
    bool Help { false };
    bool Version { false };
    std::vector<std::string> Commands;
    std::string UserDataDir;
    std::string InstallDataDir;
    std::string SocketPath;
    std::optional<std::string> UnitKind;
};

constexpr const char *kUsage =
    "Usage: " NOOBWARRIOR_CLI_NAME " [options]\n"
    "\n"
    "With no options, starts the server emulator and opens an interactive shell.\n"
    "\n"
    "  -c, --command <line>      Runs a shell command and exits. Repeatable. Goes to the running\n"
    "                            server through its control socket if there is one.\n"
    "      --attach              Opens a shell on the running server through its control socket.\n"
    "      --local               Runs -c commands in this process even if a server is running.\n"
    "      --service             Runs as a background service: no shell, logs to stderr, stops on\n"
    "                            SIGTERM, restarts the emulator on SIGHUP, and talks to systemd.\n"
    "      --no-shell            Reads commands from stdin quietly without starting the emulator.\n"
    "      --user-data-dir <dir> Uses <dir> for user data (also $NOOBWARRIOR_USER_DATA_DIR).\n"
    "      --install-data-dir <dir>\n"
    "      --socket <path>       The control socket. Default: <user data>/control.sock\n"
    "      --print-systemd-unit[=system|user]\n"
    "                            Prints a systemd unit for this executable and exits.\n"
    "  -v, --version\n"
    "  -h, --help\n";

bool ParseArgs(int argc, char *argv[], Options &opts) {
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        auto value = [&](const std::string &name) -> std::optional<std::string> {
            if (arg.starts_with(name + "="))
                return arg.substr(name.size() + 1);
            if (arg == name && i + 1 < argc)
                return std::string(argv[++i]);
            return std::nullopt;
        };
        auto matches = [&](const std::string &name) { return arg == name || arg.starts_with(name + "="); };

        if (arg == "--no-shell")
            opts.Shell = false;
        else if (arg == "--service" || arg == "--daemon")
            opts.Service = true;
        else if (arg == "--attach")
            opts.Attach = true;
        else if (arg == "--local")
            opts.Local = true;
        else if (arg == "-h" || arg == "--help")
            opts.Help = true;
        else if (arg == "-v" || arg == "--version")
            opts.Version = true;
        else if (arg == "--print-systemd-unit")
            opts.UnitKind = "system";
        else if (arg.starts_with("--print-systemd-unit="))
            opts.UnitKind = arg.substr(std::strlen("--print-systemd-unit="));
        else if (arg == "-c" || matches("--command")) {
            std::optional<std::string> v = arg == "-c" ? (i + 1 < argc ? std::optional(std::string(argv[++i])) : std::nullopt)
                                                       : value("--command");
            if (!v.has_value()) {
                std::cerr << arg << " needs a command." << std::endl;
                return false;
            }
            opts.Commands.push_back(*v);
        } else if (matches("--user-data-dir") || matches("--install-data-dir") || matches("--socket")) {
            std::string name = arg.substr(0, arg.find('='));
            std::optional<std::string> v = value(name);
            if (!v.has_value()) {
                std::cerr << name << " needs a path." << std::endl;
                return false;
            }
            (name == "--user-data-dir" ? opts.UserDataDir : name == "--install-data-dir" ? opts.InstallDataDir : opts.SocketPath) = *v;
        } else {
            std::cerr << "Unknown option " << arg << ". See --help." << std::endl;
            return false;
        }
    }
    return true;
}

std::filesystem::path ExecutablePath(const char *argv0) {
    std::error_code ec;
#if defined(__linux__)
    std::filesystem::path self = std::filesystem::canonical("/proc/self/exe", ec);
    if (!ec)
        return self;
#endif
    return std::filesystem::absolute(argv0, ec);
}

// Mirrors Core::GetUserDataDir() so the control socket can be found without starting a core.
std::filesystem::path ResolveUserDataDir(const Options &opts, const std::filesystem::path &installDir, bool portable) {
    if (!opts.UserDataDir.empty())
        return opts.UserDataDir;
    if (portable)
        return installDir;
#if defined(_WIN32)
    const char *base = std::getenv("LOCALAPPDATA");
    return std::filesystem::path(base != nullptr ? base : ".") / NOOBWARRIOR_USERDATA_DIRNAME;
#else
    const char *home = std::getenv("HOME");
    std::filesystem::path homePath(home != nullptr ? home : ".");
#if defined(__APPLE__)
    return homePath / "Library" / "Application Support" / NOOBWARRIOR_USERDATA_DIRNAME;
#else
    return homePath / ".local" / "share" / NOOBWARRIOR_USERDATA_DIRNAME;
#endif
#endif
}

int PrintSystemdUnit(const std::string &kind, const std::filesystem::path &exe) {
    if (kind != "system" && kind != "user") {
        std::cerr << "--print-systemd-unit takes \"system\" or \"user\"." << std::endl;
        return 1;
    }
    bool system = kind == "system";
    std::cout <<
        "[Unit]\n"
        "Description=noobWarrior server\n"
        "Wants=network-online.target\n"
        "After=network-online.target\n"
        "\n"
        "[Service]\n"
        "Type=notify\n";
    if (system) {
        std::cout <<
            "User=noobwarrior\n"
            "Group=noobwarrior\n"
            "StateDirectory=noobwarrior\n"
            "StateDirectoryMode=0750\n"
            "Environment=HOME=%S/noobwarrior\n"
            "ExecStart=" << exe.string() << " --service --user-data-dir %S/noobwarrior\n";
    } else {
        std::cout << "ExecStart=" << exe.string() << " --service\n";
    }
    std::cout <<
        "ExecReload=/bin/kill -HUP $MAINPID\n"
        "Restart=on-failure\n"
        "RestartSec=5\n"
        "TimeoutStopSec=30\n"
        "LimitNOFILE=65536\n"
        "#WatchdogSec=120\n";
    if (system)
        std::cout << "#AmbientCapabilities=CAP_NET_BIND_SERVICE\n";
    std::cout << "\n[Install]\nWantedBy=" << (system ? "multi-user.target" : "default.target") << "\n";
    return 0;
}

void OnStopSignal(evutil_socket_t, short, void *quit) {
    *static_cast<bool*>(quit) = true;
}

void OnReloadSignal(evutil_socket_t, short, void *core) {
    static_cast<NoobWarrior::Core*>(core)->RestartServerEmulator();
}

void OnKeepAlive(evutil_socket_t, short, void *) {}

#if defined(__linux__)
void NotifySystemd(const std::string &message) {
    const char *path = std::getenv("NOTIFY_SOCKET");
    if (path == nullptr || path[0] == '\0' || std::strlen(path) >= sizeof(sockaddr_un::sun_path))
        return;
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return;
    sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path, std::strlen(path));
    if (path[0] == '@')
        addr.sun_path[0] = '\0';
    auto len = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + std::strlen(path));
    sendto(fd, message.data(), message.size(), MSG_NOSIGNAL, reinterpret_cast<sockaddr*>(&addr), len);
    close(fd);
}

void OnWatchdog(evutil_socket_t, short, void *) {
    NotifySystemd("WATCHDOG=1");
}
#else
void NotifySystemd(const std::string &) {}
#endif

#if !defined(_WIN32)
// The record separator never shows up in console output, so it marks where each command's reply ends.
constexpr char kReplyEnd = '\x1e';

bool FillSocketAddress(const std::filesystem::path &path, sockaddr_un &addr) {
    std::string s = path.string();
    if (s.size() >= sizeof(addr.sun_path))
        return false;
    addr = {};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, s.data(), s.size());
    return true;
}

std::optional<int> ConnectControlSocket(const std::filesystem::path &path) {
    sockaddr_un addr {};
    if (!FillSocketAddress(path, addr))
        return std::nullopt;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return std::nullopt;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return std::nullopt;
    }
    return fd;
}

// Lets another CLI process run shell commands in this process, as the host.
class ControlServer {
public:
    explicit ControlServer(NoobWarrior::Core *core) : mCore(core) {}

    ~ControlServer() {
        mSessions.clear();
        if (mListener != nullptr) {
            evconnlistener_free(mListener);
            std::error_code ec;
            std::filesystem::remove(mPath, ec);
        }
    }

    bool Listen(const std::filesystem::path &path) {
        sockaddr_un addr {};
        if (!FillSocketAddress(path, addr)) {
            mCore->Out("NoGui", "The control socket path {} is too long.", path.string());
            return false;
        }
        if (std::optional<int> other = ConnectControlSocket(path)) {
            close(*other);
            mCore->Out("NoGui", "Another noobWarrior already listens on {}, so this one won't.", path.string());
            return false;
        }
        std::error_code ec;
        std::filesystem::remove(path, ec);

        mode_t oldMask = umask(0117);
        mListener = evconnlistener_new_bind(mCore->GetEventBase(), OnAccept, this,
                                            LEV_OPT_CLOSE_ON_FREE | LEV_OPT_CLOSE_ON_EXEC, -1,
                                            reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        umask(oldMask);
        if (mListener == nullptr) {
            mCore->Out("NoGui", "Couldn't open the control socket {}: {}", path.string(), std::strerror(errno));
            return false;
        }
        mPath = path;
        mCore->Out("NoGui", "Control socket listening on {}", path.string());
        return true;
    }

private:
    struct Session {
        ControlServer *Server {nullptr};
        bufferevent *Bev {nullptr};
        std::ostringstream Output;
        std::unique_ptr<NoobWarrior::Console> Console;
        bool Closing { false };

        ~Session() {
            Console.reset();
            if (Bev != nullptr)
                bufferevent_free(Bev);
        }
    };

    static void OnAccept(evconnlistener *, evutil_socket_t fd, sockaddr *, int, void *arg) {
        auto *self = static_cast<ControlServer*>(arg);
        bufferevent *bev = bufferevent_socket_new(self->mCore->GetEventBase(), fd, BEV_OPT_CLOSE_ON_FREE);
        if (bev == nullptr) {
            evutil_closesocket(fd);
            return;
        }
        auto &session = self->mSessions.emplace_back(std::make_unique<Session>());
        session->Server = self;
        session->Bev = bev;
        session->Console = std::make_unique<NoobWarrior::Console>(self->mCore, &session->Output, nullptr);
        session->Console->SetInteractive(false);
        bufferevent_setcb(bev, OnRead, OnWrite, OnEvent, session.get());
        bufferevent_enable(bev, EV_READ | EV_WRITE);
    }

    static void OnRead(bufferevent *bev, void *arg) {
        auto *session = static_cast<Session*>(arg);
        evbuffer *input = bufferevent_get_input(bev);
        size_t length = 0;
        while (!session->Closing) {
            char *line = evbuffer_readln(input, &length, EVBUFFER_EOL_LF);
            if (line == nullptr)
                break;
            std::string text(line, length);
            std::free(line);
            if (!text.empty() && text.back() == '\r')
                text.pop_back();
            session->Console->SubmitLine(text);
            std::string reply = session->Output.str();
            session->Output.str("");
            reply += kReplyEnd + std::to_string(session->Console->GetFailedCount()) + "\n";
            bufferevent_write(bev, reply.data(), reply.size());
            if (!session->Console->IsRunning()) {
                session->Closing = true;
                bufferevent_disable(bev, EV_READ);
            }
        }
    }

    static void OnWrite(bufferevent *bev, void *arg) {
        auto *session = static_cast<Session*>(arg);
        if (session->Closing && evbuffer_get_length(bufferevent_get_output(bev)) == 0)
            session->Server->Remove(session);
    }

    static void OnEvent(bufferevent *bev, short events, void *arg) {
        auto *session = static_cast<Session*>(arg);
        if (events & BEV_EVENT_ERROR) {
            session->Server->Remove(session);
            return;
        }
        if (events & BEV_EVENT_EOF) {
            session->Closing = true;
            if (evbuffer_get_length(bufferevent_get_output(bev)) == 0)
                session->Server->Remove(session);
        }
    }

    void Remove(Session *session) {
        mSessions.remove_if([session](const std::unique_ptr<Session> &s) { return s.get() == session; });
    }

    NoobWarrior::Core *mCore;
    evconnlistener *mListener {nullptr};
    std::filesystem::path mPath;
    std::list<std::unique_ptr<Session>> mSessions;
};

class ReplyReader {
public:
    explicit ReplyReader(int fd) : mFd(fd) {}

    // Prints output until a command's reply ends. False once the server hangs up.
    bool ReadReply() {
        for (;;) {
            size_t newline;
            while ((newline = mBuffer.find('\n')) != std::string::npos) {
                std::string line = mBuffer.substr(0, newline);
                mBuffer.erase(0, newline + 1);
                if (!line.empty() && line[0] == kReplyEnd) {
                    mFailed = std::atoi(line.c_str() + 1);
                    return true;
                }
                std::cout << line << '\n';
            }
            std::cout << std::flush;
            char chunk[4096];
            ssize_t n = read(mFd, chunk, sizeof(chunk));
            if (n <= 0) {
                std::cout << mBuffer << std::flush;
                mBuffer.clear();
                return false;
            }
            mBuffer.append(chunk, static_cast<size_t>(n));
        }
    }

    int GetFailed() const { return mFailed; }

private:
    int mFd;
    std::string mBuffer;
    int mFailed {0};
};

#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0; // SIGPIPE is ignored in main()
#endif

bool SendLine(int fd, const std::string &line) {
    std::string data = line + "\n";
    const char *p = data.data();
    size_t left = data.size();
    while (left > 0) {
        ssize_t n = send(fd, p, left, kSendFlags);
        if (n <= 0)
            return false;
        p += n;
        left -= static_cast<size_t>(n);
    }
    return true;
}

int RunRemote(int fd, const Options &opts) {
    ReplyReader reader(fd);
    if (!opts.Commands.empty()) {
        for (const std::string &command : opts.Commands) {
            if (!SendLine(fd, command) || !reader.ReadReply())
                break;
        }
    } else {
        bool tty = isatty(STDIN_FILENO) != 0;
        if (tty)
            std::cout << "\x1b[36mAttached to the running noobWarrior. Type \"exit\" or press Ctrl+D to detach.\x1b[0m\n";
        std::string line;
        for (;;) {
            if (tty)
                std::cout << "> " << std::flush;
            if (!std::getline(std::cin, line) || !SendLine(fd, line) || !reader.ReadReply())
                break;
        }
    }
    close(fd);
    return reader.GetFailed() > 0 ? 1 : 0;
}
#endif

// Lets the stdin reader thread hand lines to the event loop, and makes it stop once the core is gone.
struct InputBridge {
    std::mutex Mutex;
    NoobWarrior::Core *Core { nullptr };
};
}

int main(int argc, char* argv[]) {
    Options opts;
    if (!ParseArgs(argc, argv, opts))
        return 2;
    if (opts.Help) {
        std::cout << kUsage;
        return 0;
    }
    if (opts.Version) {
        std::cout << "noobWarrior " NOOBWARRIOR_VERSION << std::endl;
        return 0;
    }

    std::filesystem::path exe = ExecutablePath(argv[0]);
    if (opts.UnitKind.has_value())
        return PrintSystemdUnit(*opts.UnitKind, exe);

    if (opts.UserDataDir.empty()) {
        if (const char *env = std::getenv("NOOBWARRIOR_USER_DATA_DIR"); env != nullptr && env[0] != '\0')
            opts.UserDataDir = env;
    }

    std::filesystem::path installDir = opts.InstallDataDir.empty() ? exe.parent_path() : std::filesystem::path(opts.InstallDataDir);
    std::error_code ec;
    bool portable = std::filesystem::exists(installDir / "NW_PORTABLE", ec);
    std::filesystem::path socketPath = !opts.SocketPath.empty() ? std::filesystem::path(opts.SocketPath)
                                     : ResolveUserDataDir(opts, installDir, portable) / "control.sock";

#if !defined(_WIN32)
    std::signal(SIGPIPE, SIG_IGN);
    if (opts.Attach || (!opts.Commands.empty() && !opts.Local)) {
        if (std::optional<int> fd = ConnectControlSocket(socketPath))
            return RunRemote(*fd, opts);
        if (opts.Attach) {
            std::cerr << "No running noobWarrior is listening on " << socketPath.string() << "." << std::endl;
            return 1;
        }
    }
#else
    if (opts.Attach) {
        std::cerr << "--attach isn't available on Windows." << std::endl;
        return 1;
    }
#endif

    bool runCommands = !opts.Commands.empty();
    bool interactive = opts.Shell && !opts.Service && !runCommands;
    // Scripts and one-off commands shouldn't take the emulator's ports from a running instance.
    bool serving = opts.Service || interactive;

    NoobWarrior::Init init {};
    init.ArgCount = argc;
    init.ArgVec = argv;
    init.Portable = portable;
    init.InstallDataRelativePath = "";
    init.InstallDataDir = installDir.string();
    init.UserDataDir = opts.UserDataDir;
    init.AutoStartServerEmulator = serving;
    NoobWarrior::Core core(init);
    if (core.Fail()) {
        std::cerr << "noobWarrior failed to start." << std::endl;
        return 1;
    }

    if (runCommands) {
        NoobWarrior::Console console(&core, &std::cout, &std::cin);
        console.SetInteractive(false);
        for (const std::string &command : opts.Commands) {
            if (!console.IsRunning())
                break;
            console.SubmitLine(command);
        }
        core.ProcessEvents(false);
        return console.GetFailedCount() > 0 ? 1 : 0;
    }

    event_base *base = core.GetEventBase();
    bool quit = false;
    event *onInterrupt = evsignal_new(base, SIGINT, OnStopSignal, &quit);
    event *onTerminate = evsignal_new(base, SIGTERM, OnStopSignal, &quit);
    event_add(onInterrupt, nullptr);
    event_add(onTerminate, nullptr);
#if !defined(_WIN32)
    event *onHangup = evsignal_new(base, SIGHUP, OnReloadSignal, &core);
    event_add(onHangup, nullptr);
#endif
    // A blocking loop iteration returns at once when nothing is pending, so keep one timer around.
    event *keepAlive = event_new(base, -1, EV_PERSIST, OnKeepAlive, nullptr);
    timeval second { 1, 0 };
    event_add(keepAlive, &second);

    int exitCode = 0;
#if !defined(_WIN32)
    std::unique_ptr<ControlServer> control;
    if (serving) {
        control = std::make_unique<ControlServer>(&core);
        if (!control->Listen(socketPath))
            control.reset();
    }
#endif

    if (opts.Service) {
        event *watchdog = nullptr;
#if defined(__linux__)
        const char *watchdogUsec = std::getenv("WATCHDOG_USEC");
        const char *watchdogPid = std::getenv("WATCHDOG_PID");
        long long usec = watchdogUsec != nullptr ? std::atoll(watchdogUsec) : 0;
        if (usec > 0 && (watchdogPid == nullptr || std::atoll(watchdogPid) == getpid())) {
            watchdog = event_new(base, -1, EV_PERSIST, OnWatchdog, nullptr);
            timeval half { static_cast<time_t>(usec / 2000000), static_cast<suseconds_t>((usec / 2) % 1000000) };
            event_add(watchdog, &half);
        }
#endif
        NoobWarrior::Registry *reg = core.GetRegistry();
        std::string status = std::format("Serving on http {}, https {}",
                                         reg->GetKeyValue<uint16_t>("emu.http_port").value_or(8080),
                                         reg->GetKeyValue<uint16_t>("emu.https_port").value_or(53640));
        core.Out("NoGui", "{}", status);
        NotifySystemd("READY=1\nSTATUS=" + status);

        while (!quit)
            core.ProcessEvents(true);

        NotifySystemd("STOPPING=1");
        core.Out("NoGui", "Stopping");
        if (watchdog != nullptr)
            event_free(watchdog);
    } else {
        // --no-shell is for batch scripts: commands come from stdin with no welcome text or prompts.
        if (interactive) {
            puts("\x1b[34mDon't want the CLI to open a shell? Start the program with the --no-shell flag.\x1b[0m");
            fflush(stdout);
        }
        NoobWarrior::Console console(&core, &std::cout, &std::cin);
        console.SetInteractive(interactive);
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
        exitCode = console.GetFailedCount() > 0 ? 1 : 0;
    }

#if !defined(_WIN32)
    control.reset();
    event_free(onHangup);
#endif
    event_free(keepAlive);
    event_free(onTerminate);
    event_free(onInterrupt);
    return exitCode;
}
