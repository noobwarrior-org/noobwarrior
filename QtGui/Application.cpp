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
// File: Application.cpp
// Started by: Hattozo
// Started on: 5/18/2025
// Description: Main entrypoint for Qt application
// cpr must precede anything that pulls in evhttp.h, whose HTTP_* macros break cpr's status_codes.h.
#include <cpr/cpr.h>

#include "Application.h"
#include "Style/FluentIcon.h"
#include "LoadingDialog.h"
#include "Sdk/OutputDockWidget.h"
#include "OnlineWindow/MasterServerStore.h"
#include "OnlineWindow/MasterHttp.h"
#include "OnlineWindow/ServerHistory.h"
#include <QRegularExpression>
#include "OnlineWindow/ServerLoginDialog.h"
#include "OnlineWindow/MasterLoginDialog.h"
#include "ServerHost/ServerStatusWindow.h"
#include "Style/DarculaStyle.h"
#include "Style/FluentStyle.h"

#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/Engine.h>
#include <NoobWarrior/PluginStyle.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/SqlDb/SqlDb.h>

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFontDatabase>
#include <QEventLoop>
#include <QEvent>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QFile>
#include <QTimer>
#include <QPointer>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QMessageBox>
#include <QStyleFactory>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <QCryptographicHash>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QDesktopServices>

#include <curl/curl.h>
#include <event.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <thread>

#define USE_CUSTOM_STYLE 1

using namespace NoobWarrior;

Application *NoobWarrior::gApp = nullptr;

Application::Application(int &argc, char **argv) : QApplication(argc, argv),
    mLauncher(nullptr),
    mNativeStyleName(style() != nullptr ? style()->name() : QString())
{
    mInit.ArgCount = argc;
    mInit.ArgVec = argv;
    mInit.Portable = QDir(applicationDirPath()).exists("NW_PORTABLE");
    mInit.InstallDataRelativePath = "";
}

int Application::Run() {
    int ret = 1;

    OutputDockWidget::InstallStreamCapture();
    mCore = new Core(mInit);
    if (!mCore->Fail())
        mLan = std::make_unique<LanDiscovery>(mCore);

#if USE_CUSTOM_STYLE
    /*
    QFile styleFile(":/css/style.css");
    if (styleFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&styleFile);
        setStyleSheet(in.readAll());
    }
    */
    connect(styleHints(), &QStyleHints::colorSchemeChanged, this, [this]() {
        if (mRequestedColorScheme == Qt::ColorScheme::Unknown)
            QTimer::singleShot(0, this, &Application::ApplyStyle);
    });
#endif
    ApplyStyle();

    // A join link from a website arrives as an argument when the browser starts the app for it.
    QString launchUrl;
    for (const QString &arg : arguments())
        if (arg.startsWith("noobwarrior:", Qt::CaseInsensitive))
            launchUrl = arg;

    // Only one instance may run per data folder, unless allow_multiple_instances is set. Another
    // launch hands its join link to the running one instead.
    bool allowMultiple = mCore->GetRegistry() != nullptr &&
        mCore->GetRegistry()->GetKeyValue<bool>("allow_multiple_instances").value_or(false);
    if (!allowMultiple && !ClaimInstance(launchUrl))
        return 0;
    if (!mInit.Portable && (mCore->GetRegistry() == nullptr ||
        mCore->GetRegistry()->GetKeyValue<bool>("gui.handle_join_links").value_or(true)))
        RegisterUrlScheme();
    if (!launchUrl.isEmpty())
        QTimer::singleShot(0, this, [this, launchUrl]() { HandleLaunchUrl(launchUrl); });

    QTimer* evTimer = new QTimer(this);
    evTimer->setTimerType(Qt::CoarseTimer);

    connect(evTimer, &QTimer::timeout, this, [&] {
        int res = mCore->ProcessEvents();
        if (res == 0)
            evTimer->setInterval(0);
        else
            evTimer->setInterval(16); // poll events less if processevents() did not find any work to do
    });
    evTimer->start(0);

    QTimer *serverConsoleTimer = new QTimer(this);
    connect(serverConsoleTimer, &QTimer::timeout, this, &Application::WatchServerConsoles);
    connect(serverConsoleTimer, &QTimer::timeout, this, &Application::QuitIfIdleInTray);
    serverConsoleTimer->start(500);

    setQuitOnLastWindowClosed(false);
    connect(this, &QGuiApplication::lastWindowClosed, this, &Application::OnLastWindowClosed);

    mCore->Out("QtApplication", "Finished initializing core, starting Qt application");

    CURLcode curlRet = curl_global_init(CURL_GLOBAL_ALL);
    if (curlRet != CURLE_OK) {
        QMessageBox::critical(nullptr, "Error", "Could not initialize curl");
        return curlRet;
    }

    if (!CheckConfigResponse(mCore->RegistryReturnCode, "Could not read config file.")) return 0xC03F16DD; // Kind of reads out as "Config Dead Dead?"

    QFontDatabase::addApplicationFont(":/fonts/SourceSansPro-Regular.ttf");
    QFontDatabase::addApplicationFont(":/fonts/SourceSansPro-Bold.ttf");
    QFontDatabase::addApplicationFont(":/fonts/FiraMono-Regular.ttf");
    QFontDatabase::addApplicationFont(":/fonts/FiraMono-Medium.ttf");
    QFontDatabase::addApplicationFont(":/fonts/FiraMono-Bold.ttf");

    mTrayMenu = new QMenu();
        QAction* rbxAcc = mTrayMenu->addAction("");
        rbxAcc->setDisabled(true);
    auto updateRbxAccountAction = [this, rbxAcc]() {
        const QString text = mCore->GetRbxKeychain()->IsLoggedIn()
            ? QString("Roblox Account: ") + QString::fromStdString(mCore->GetRbxKeychain()->GetActiveAccount()->Name)
            : QStringLiteral("Not logged into Roblox");
        if (rbxAcc->text() != text)
            rbxAcc->setText(text);
    };
    updateRbxAccountAction();
    connect(mTrayMenu, &QMenu::aboutToShow, this, updateRbxAccountAction);
    connect(serverConsoleTimer, &QTimer::timeout, this, updateRbxAccountAction);
    /* TODO: Comment this out when we get a way to detect how many roblox processes are owned by noobWarrior.
    mTrayMenu->addSeparator();
        QAction* robloxProcessesAction = mTrayMenu->addAction("0 Running Roblox Processes");
        robloxProcessesAction->setDisabled(true);
    */
    mTrayMenu->addSeparator();
        QAction* openLauncherAction = mTrayMenu->addAction(FluentIcon("apps_list"), "Open Launcher", [this]() {
            if (mLauncher == nullptr) {
                mLauncher = new Launcher();
                mLauncher->setAttribute(Qt::WA_DeleteOnClose);
                connect(mLauncher, &QDialog::destroyed, [this]() {
                    mLauncher = nullptr;
                });
                mLauncher->show();
            } else {
                mLauncher->activateWindow();
            }
        });
    mTrayMenu->addSeparator();
        mTrayMenu->addAction(FluentIcon("power"), "Quit", [this]() {
            RequestQuit();
        });
    mTrayIcon = new QSystemTrayIcon(this);
    mTrayIcon->setToolTip("noobWarrior");
    mTrayIcon->setContextMenu(mTrayMenu);

    connect(mTrayIcon, &QSystemTrayIcon::activated, [updateRbxAccountAction, openLauncherAction](QSystemTrayIcon::ActivationReason reason) {
#if !defined(Q_OS_MACOS)
        if (reason == QSystemTrayIcon::Trigger) {
            openLauncherAction->trigger();
        } else if (reason == QSystemTrayIcon::Context) {
#endif
            updateRbxAccountAction();
#if !defined(Q_OS_MACOS)
        }
#endif
    });

#if !defined(Q_OS_MACOS)
    auto appIcon = QIcon(":/images/icon16_aa.png");
#else
    auto appIcon = QIcon(":/images/tray_mac.png");
    appIcon.setIsMask(true);
#endif
    mTrayIcon->setIcon(appIcon);
    mTrayIcon->show();
    
#ifdef POC_BUILD
    QString title = "Disclaimer";
    QString text =
        "What you are running is a proof of concept build of noobWarrior. It's not finished. "
        "You'll inevitably run into missing functionality or things that are just straight up broken. "
        "You should only be using this program to see what you think of it, and to test it for bugs and other oddities. "
        "In the meantime, do not use it for critical work as it has not yet been battle-tested."
        "\n\nBy clicking Yes, you agree to the statements made above.";

    QMessageBox msg;
#if !defined(Q_OS_MACOS)
    msg.setWindowTitle(title);
    msg.setText(text);
    msg.setIcon(QMessageBox::Information);
#else
    msg.setText(title);
    msg.setInformativeText(text);
#endif
    msg.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msg.setDefaultButton(QMessageBox::No);
    int res = msg.exec();
    if (res != QMessageBox::Yes)
        goto cleanup;
#endif
    openLauncherAction->trigger();
    ret = exec();
cleanup:
    mCore->Out("QtApplication", "Cleaning up!");

    if (mLauncher != nullptr)
        mLauncher->deleteLater();
    mTrayMenu->deleteLater();

    // A headless server has no window of its own to close, so it would outlive the app unseen.
    for (const QPointer<ServerStatusWindow> &window : mServerWindows) {
        if (window) {
            window->StopServer();
            delete window;
        }
    }
    if (mEndChildrenOnQuit)
        for (const ChildProcess &child : mCore->GetRunningChildProcesses())
            mCore->EndChildProcess(child.Pid);

    curl_global_cleanup();
    mCore->StopServerEmulator();

    mLan.reset();
    NOOBWARRIOR_FREE_PTR(mCore)
    return ret;
}

Core *Application::GetCore() {
    return mCore;
}

void Application::WatchServerConsoles() {
    ServerEmulator *emu = mCore->GetServerEmulator();
    if (emu == nullptr)
        return;
    std::erase_if(mServerWindows, [](const QPointer<ServerStatusWindow> &window) { return window.isNull(); });
    // A player's join can start a server; preparing a large place takes a while with nothing else to show.
    for (const PreparingServerPlace &place : mCore->GetPreparingServerPlaces()) {
        if (!place.Remote || !mNotifiedPreparing.insert({place.PlaceId, place.StartedAt}).second)
            continue;
        const std::string name = mCore->GetEmuDbManager()->GetItemName(ItemType::Asset, place.PlaceId)
            .value_or("Place " + std::to_string(place.PlaceId));
        ShowSystemNotification("Starting a game server",
            QString("A player is joining %1, so its place is being prepared for a new server. "
                    "A large place can take a minute or two.").arg(QString::fromStdString(name)));
    }
    for (const ServerConsoleSession &session : emu->GetServerConsole()->GetSessions()) {
        if (session.Ended || !mSeenServerConsoles.insert(session.Id).second)
            continue;
        auto *window = new ServerStatusWindow(mCore, session.Id);
        window->show();
        mServerWindows.push_back(window);
    }
}

void Application::RequestQuit(const QString &keepRunningLabel) {
    std::vector<ChildProcess> children = mCore->GetRunningChildProcesses();
    if (children.empty()) {
        mQuitConfirmed = true;
        exit();
        return;
    }

    QString list;
    for (const ChildProcess &child : children)
        list += QString("\n- %1 (PID %2)").arg(QString::fromStdString(child.Name)).arg(child.Pid);

    QMessageBox box;
    box.setAttribute(Qt::WA_QuitOnClose, false);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle("Quit noobWarrior");
    box.setText("These programs started by noobWarrior are still running:" + list);
    box.setInformativeText("They need noobWarrior's server emulator. "
        "If you fully quit noobWarrior, those programs will stop working properly. "
        "End them all and quit, or quit without closing them?");
    QPushButton *endThem = box.addButton("End Them and Quit", QMessageBox::DestructiveRole);
    QPushButton *quitAnyway = box.addButton("Quit Anyway", QMessageBox::AcceptRole);
    QPushButton *keep = keepRunningLabel.isEmpty()
        ? box.addButton(QMessageBox::Cancel)
        : box.addButton(keepRunningLabel, QMessageBox::RejectRole);
    box.setDefaultButton(keep);
    box.exec();
    if (box.clickedButton() == endThem) {
        mEndChildrenOnQuit = true;
        mQuitConfirmed = true;
        exit();
    } else if (box.clickedButton() == quitAnyway) {
        mQuitConfirmed = true;
        exit();
    } else if (!keepRunningLabel.isEmpty()) {
        if (mLauncher == nullptr) {
            mLauncher = new Launcher();
            mLauncher->setAttribute(Qt::WA_DeleteOnClose);
            connect(mLauncher, &QDialog::destroyed, [this]() {
                mLauncher = nullptr;
            });
        }
        mLauncher->showMinimized();
    }
}

bool Application::event(QEvent *e) {
    if (e->type() == QEvent::Quit && !mQuitConfirmed) {
        e->ignore();
        QTimer::singleShot(0, this, [this]() { RequestQuit(); });
        return true;
    }
    return QApplication::event(e);
}

void Application::OnLastWindowClosed() {
    const size_t running = mCore->GetRunningChildProcesses().size();
    if (running == 0) {
        mQuitConfirmed = true;
        exit();
        return;
    }
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        // Some Linux desktops have no notification area, so hiding would leave nothing to click.
        QTimer::singleShot(0, this, [this]() { RequestQuit("Keep Running"); });
        return;
    }
    if (mStayingForChildren)
        return;
    mStayingForChildren = true;
    ShowSystemNotification("noobWarrior is still running",
        QString("%1 program%2 started by noobWarrior %3 still open, so it's still running. "
                "You can fully close noobWarrior by right-clicking its icon in the tray and clicking Quit.")
            .arg(running).arg(running == 1 ? "" : "s").arg(running == 1 ? "is" : "are"));
}

void Application::QuitIfIdleInTray() {
    if (!mStayingForChildren)
        return;
    for (QWidget *widget : topLevelWidgets()) {
        if (widget->isVisible()) {
            mStayingForChildren = false;
            return;
        }
    }
    if (mCore->GetRunningChildProcesses().empty()) {
        mQuitConfirmed = true;
        exit();
    }
}

bool Application::CheckConfigResponse(RegistryResponse res, const QString &errStr) {
    if (res != RegistryResponse::Success) {
        std::string reasonMsg;
        switch (res) {
            default: reasonMsg = "The reason for this is unknown."; break;
            case RegistryResponse::CantReadFile:
                reasonMsg = "The contents cannot be read from it. Check if you have the appropriate permissions to be able to read from it.";
                break;
            case RegistryResponse::SyntaxError:
                reasonMsg = "It has syntax errors and could not be parsed correctly. Delete the file so that it is regenerated by the program, or fix any syntax errors that are preventing it from being parsed correctly.";
                break;
            case RegistryResponse::MemoryError:
                reasonMsg = "An error occurred when trying to allocate memory to read the file.";
                break;
            case RegistryResponse::ErrorDuringExecution:
                reasonMsg = "Errors were encountered when executing the config file.";
                break;
            case RegistryResponse::ReturningWrongType:
                reasonMsg = "It is not returning a table.";
                break;
        }
        QMessageBox::critical(nullptr, "Error",
            QString("%1 %2\n\nError given by Lua: \"%3\"")
                .arg(errStr)
                .arg(QString::fromStdString(reasonMsg))
                .arg(QString::fromStdString(GetCore()->GetRegistry()->GetLuaError()))
        );
        return false; // Kind of reads out as "Config Dead Dead?"
    }
    return true;
}

static QString WineUpdateStageText(WineUpdateState state) {
    switch (state) {
    case WineUpdateState::DownloadingWine:
        return "Downloading Wine...";
    case WineUpdateState::InstallingWine:
        return "Installing Wine...";
    case WineUpdateState::DownloadingDxvk:
        return "Downloading DXVK...";
    case WineUpdateState::InstallingDxvk:
        return "Installing DXVK...";
    case WineUpdateState::DownloadingWebView2:
        return "Downloading WebView2...";
    case WineUpdateState::InstallingWebView2:
        return "Installing WebView2 (this may take a couple minutes)...";
    case WineUpdateState::Success:
        return "Wine setup complete.";
    case WineUpdateState::Failed:
        return "Wine setup failed.";
    }
    return "Preparing Wine...";
}

void Application::DownloadAndInstallWine(std::function<void(bool)> callback) {
    if (callback)
        mWineWaiters.push_back(std::move(callback));
    if (mWineDialog) {
        mWineDialog->raise();
        mWineDialog->activateWindow();
        return;
    }

    mCore->Out("Application", "Installing wine");
    auto *dialog = new LoadingDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setModal(false);
    dialog->SetText("Preparing Wine environment...");
    dialog->SetProgress(-1);
    dialog->DisableCancel(false);
    dialog->show();
    mWineDialog = dialog;

    QPointer<LoadingDialog> dialogPtr(dialog);
    auto finished = std::make_shared<std::atomic<bool>>(false);
    auto finish = [this, finished](bool ok) {
        if (finished->exchange(true))
            return;
        std::vector<std::function<void(bool)>> waiters = std::move(mWineWaiters);
        mWineWaiters.clear();
        for (auto &waiter : waiters)
            waiter(ok);
    };
    connect(dialog, &QObject::destroyed, this, [finish]() { finish(false); });

    mCore->UpdateWine([this, dialogPtr, finished, finish](WineUpdateState state, double progress) -> bool {
        if (finished->load())
            return false;
        QMetaObject::invokeMethod(this, [dialogPtr, finished, finish, state, progress]() {
            if (finished->load())
                return;
            if (state == WineUpdateState::Success) {
                finish(true);
                if (dialogPtr)
                    dialogPtr->close();
                return;
            }
            if (state == WineUpdateState::Failed) {
                finish(false);
                QMessageBox::critical(dialogPtr, "Wine Setup Failed",
                    "Failed to download or install Wine, DXVK, or WebView2. Check the noobWarrior log for details.");
                if (dialogPtr)
                    dialogPtr->close();
                return;
            }
            if (dialogPtr) {
                dialogPtr->SetText(WineUpdateStageText(state));
                dialogPtr->SetProgress(progress);
            }
        }, Qt::QueuedConnection);
        return !finished->load();
    });
}

void Application::DownloadAndInstallEngine(const Engine &client, std::function<void(bool)> callback) {
    DownloadAndInstallEngine(client, [callback = std::move(callback)](std::optional<Engine> installed) {
        if (callback)
            callback(installed.has_value());
    });
}

void Application::DownloadAndInstallEngine(const Engine &client, std::function<void(std::optional<Engine>)> callback) {
    const std::string downloadKey = client.RemoteUrl.IsBlank() ? std::string() : std::string(client.RemoteUrl);
    if (!downloadKey.empty()) {
        if (auto it = mEngineDownloads.find(downloadKey); it != mEngineDownloads.end()) {
            if (callback)
                it->second.Waiters.push_back(std::move(callback));
            if (it->second.Dialog) {
                it->second.Dialog->raise();
                it->second.Dialog->activateWindow();
            }
            return;
        }
    }

    static std::atomic<uint64_t> nextEmptyKey { 1 };
    const std::string mapKey = !downloadKey.empty()
        ? downloadKey
        : ("__empty_" + std::to_string(nextEmptyKey.fetch_add(1, std::memory_order_relaxed)));

    QPointer<Application> self(this);
    auto takeWaiters = [self, mapKey]() {
        std::vector<std::function<void(std::optional<Engine>)>> waiters;
        if (!self)
            return waiters;
        if (auto it = self->mEngineDownloads.find(mapKey); it != self->mEngineDownloads.end()) {
            waiters = std::move(it->second.Waiters);
            self->mEngineDownloads.erase(it);
        }
        return waiters;
    };

    // Reserve the slot before any modal confirmation so concurrent clicks queue onto it
    // instead of opening duplicate warning dialogs and racing downloads.
    {
        auto &entry = mEngineDownloads[mapKey];
        if (callback)
            entry.Waiters.push_back(std::move(callback));
    }

    const QString sideLabel = QString::fromStdString(EngineSideAsString(client.Side));
    const QString engineLabel = client.Version.empty()
        ? QString("Roblox %1").arg(sideLabel)
        : QString("Roblox %1 %2").arg(sideLabel, QString::fromStdString(client.Version));

    bool allowUnverified = false;
    if (!IsSupportedEngineDownload(client)) {
        QString source = "the host server";
        if (!client.RemoteUrl.IsBlank()) {
            const QUrl url(QString::fromStdString(std::string(client.RemoteUrl)));
            if (!url.host().isEmpty()) {
                const bool isTunnel = (url.host() == "127.0.0.1" || url.host() == "localhost") &&
                    url.port() > 0 &&
                    mCore->GetServerEmulator() != nullptr &&
                    mCore->GetServerEmulator()->GetActiveTunnelUdpPort(static_cast<uint16_t>(url.port())).has_value();
                if (isTunnel) {
                    source = "the remote host (via tunnel)";
                } else {
                    source = url.host();
                    if (url.port() > 0) {
                        source = source.contains(':')
                            ? QString("[%1]:%2").arg(source).arg(url.port())
                            : QString("%1:%2").arg(source).arg(url.port());
                    }
                }
            }
        }
        const auto answer = QMessageBox::warning(nullptr, "Download Unsupported Engine?",
            QString("%1 is not one of the builds noobWarrior has been tested with.\n\n"
                    "Downloading it automatically from %2 means trusting that server's copy of the engine. "
                    "Unsupported builds may crash or fail to connect, and noobWarrior cannot verify that they are safe.\n\n"
                    "Download it anyway?")
                .arg(engineLabel, source),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (!self || answer != QMessageBox::Yes) {
            for (auto &waiter : takeWaiters())
                if (waiter)
                    waiter(std::nullopt);
            return;
        }
        allowUnverified = true;
    }

    mCore->Out("Application", "Downloading {} {}", EngineSideAsString(client.Side), client.Version);
    auto *dialog = new LoadingDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setModal(false);
    const QString downloadingText = QString("Downloading %1...").arg(engineLabel);
    dialog->SetText(downloadingText);
    dialog->SetProgress(-1);
    dialog->DisableCancel(false);
    dialog->show();

    QPointer<LoadingDialog> dialogPtr(dialog);
    auto cancelled = std::make_shared<std::atomic<bool>>(false);
    auto finished = std::make_shared<std::atomic<bool>>(false);

    if (auto it = mEngineDownloads.find(mapKey); it != mEngineDownloads.end())
        it->second.Dialog = dialogPtr;

    connect(dialog, &QObject::destroyed, this, [cancelled, finished, takeWaiters]() {
        cancelled->store(true, std::memory_order_relaxed);
        if (finished->exchange(true))
            return;
        for (auto &waiter : takeWaiters())
            if (waiter)
                waiter(std::nullopt);
    });

    mCore->DownloadAndInstallEngine(
        client,
        [self, dialogPtr, cancelled, finished, takeWaiters, engineLabel](const EngineDownloadResult &res) {
            if (!qApp)
                return;
            QMetaObject::invokeMethod(qApp, [self, dialogPtr, cancelled, finished, takeWaiters, engineLabel, res]() {
                if (finished->exchange(true))
                    return;
                auto waiters = takeWaiters();
                if (dialogPtr)
                    dialogPtr->close();
                if (!res.Ok && !res.Cancelled && !cancelled->load(std::memory_order_relaxed) && self) {
                    QMessageBox::critical(nullptr, "Could Not Download Engine",
                        QString("Could not download %1.\n\n%2")
                            .arg(engineLabel, QString::fromStdString(res.Error)));
                }
                if (!self)
                    return;
                const std::optional<Engine> installed = res.Ok ? res.Installed : std::nullopt;
                for (auto &waiter : waiters)
                    if (waiter)
                        waiter(installed);
            }, Qt::QueuedConnection);
        },
        [dialogPtr, cancelled, downloadingText](EngineInstallState state, double progress) -> bool {
            if (cancelled->load(std::memory_order_relaxed))
                return false;
            if (!qApp)
                return false;
            QMetaObject::invokeMethod(qApp, [dialogPtr, cancelled, state, progress, downloadingText]() {
                if (!dialogPtr || cancelled->load(std::memory_order_relaxed))
                    return;
                if (state == EngineInstallState::DownloadingFiles) {
                    dialogPtr->SetText(downloadingText);
                    dialogPtr->SetProgress(progress);
                } else if (state == EngineInstallState::ExtractingFiles) {
                    dialogPtr->SetText("Installing downloaded engine...");
                    dialogPtr->SetProgress(progress);
                }
            }, Qt::QueuedConnection);
            return !cancelled->load(std::memory_order_relaxed);
        },
        allowUnverified);
}

void Application::LaunchEngine(EngineStartParameters params) {
    if (!params.Engine.RemoteUrl.IsBlank()) {
        mCore->Out("LaunchEngine", "Downloading missing {} {} from host", EngineSideAsString(params.Engine.Side), params.Engine.Version);
        QPointer<Application> self(this);
        DownloadAndInstallEngine(params.Engine, [self, params](std::optional<Engine> installed) mutable {
            if (!self || !installed.has_value())
                return;
            params.Engine = *installed;
            params.Engine.RemoteUrl = "";
            self->LaunchEngine(params);
        });
        return;
    }
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
    auto resolvedEngine = mCore->ResolveInstalledEngine(params.Engine);
    if (resolvedEngine.has_value() && resolvedEngine->Os == EngineOs::Windows && mCore->NeedsWineUpdate()) {
        DownloadAndInstallWine([this, params](bool ok) {
            if (ok)
                LaunchPreparedEngine(params);
        });
        return;
    }
#endif
    LaunchPreparedEngine(params);
}

void Application::LaunchPreparedEngine(EngineStartParameters params, bool placePrepared) {
    // A large place takes a while to prepare, and this thread also runs the server emulator.
    if (params.LaunchSide == EngineSide::Server && !placePrepared) {
        auto *preparing = new LoadingDialog(nullptr);
        preparing->setAttribute(Qt::WA_DeleteOnClose);
        preparing->setModal(false);
        preparing->SetText("Preparing server place...");
        preparing->SetProgress(-1);
        preparing->DisableCancel(true);
        preparing->show();
        QPointer<LoadingDialog> preparingPtr(preparing);
        mCore->PrepareServerPlaceAsync(params, [this, params, preparingPtr]() {
            if (preparingPtr)
                preparingPtr->close();
            LaunchPreparedEngine(params, true);
        });
        return;
    }

    auto *dialog = new LoadingDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setModal(false);
    const QString startingText = QString("Loading %1 %2 %3...").arg(
        QString::fromStdString(EngineTypeAsString(params.Engine.Type)),
        QString::fromUtf8(EngineSideAsString(params.Engine.Side)),
        QString::fromStdString(params.Engine.Version));
    dialog->SetText(startingText);
    dialog->DisableCancel(true);
    dialog->show();

    QPointer<LoadingDialog> dialogPtr(dialog);
    EngineLaunchResponse res = mCore->LaunchEngine(
        params, [dialogPtr, startingText](const EngineLaunchProgress &progress) {
            if (!dialogPtr)
                return;

            const QString size = progress.PlaceBytes == 0
                ? QString()
                : QString(" (%1)").arg(QLocale().formattedDataSize(
                        static_cast<qint64>(progress.PlaceBytes), 1,
                        QLocale::DataSizeIecFormat));
            switch (progress.Stage) {
            case EngineLaunchStage::PreparingStudioServerPlace:
                dialogPtr->SetText("Preparing Studio server place...");
                break;
            case EngineLaunchStage::LoadingStudioServerPlace:
                dialogPtr->SetText("Loading Studio server place...");
                break;
            case EngineLaunchStage::MutatingStudioServerPlace:
                dialogPtr->SetText(QString("Preparing Studio server place%1... (this may take a while)").arg(size));
                break;
            case EngineLaunchStage::WritingStudioServerPlace:
                dialogPtr->SetText(QString("Writing Studio server place%1...").arg(size));
                break;
            case EngineLaunchStage::StartingEngine:
                dialogPtr->SetText(startingText);
                break;
            }
            dialogPtr->SetProgress(progress.Progress);
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        });
    if (params.LaunchSide == EngineSide::Server && mPendingPlace &&
        params.PlaceId == mPendingPlace->PlaceId && params.Port == mPendingPlace->GamePort) {
        auto place = std::move(*mPendingPlace);
        mPendingPlace.reset();
        if (res == EngineLaunchResponse::Success) {
            mCore->GetServerEmulator()->GetPeerTunnelHost()->StartRoom(
                mRoomMaster.toStdString(), MasterHttp::SessionToken(mRoomMaster), mVisibility.toStdString(),
                std::move(place), [](std::string error, RoomInfo) {
                    if (!error.empty())
                        QMessageBox::warning(nullptr, "Invite unavailable",
                            "The game started, but the room could not open. " + QString::fromStdString(error));
                });
        }
    }
    if (res == EngineLaunchResponse::Success && params.RemoteEmulatorHost && params.RemoteEmulatorPort &&
        !mCore->GetServerEmulator()->GetActiveTunnelUdpPort(*params.RemoteEmulatorPort)) {
        ServerHistory::Remember(QString::fromStdString(*params.RemoteEmulatorHost) + ":" +
                                QString::number(*params.RemoteEmulatorPort));
    }
    if (res != EngineLaunchResponse::Success) {
        QString errMsg;
        switch (res) {
        default: errMsg = QString("An error occurred while trying to launch Roblox. (code %1)").arg(static_cast<int>(res)); break;
        case EngineLaunchResponse::Failed: errMsg = "The injector process finished but the launcher could not retrieve its exit code."; break;
        case EngineLaunchResponse::NotInstalled: errMsg = "The engine that you are trying to launch is not installed on your computer. Please install it and try again."; break;
        case EngineLaunchResponse::NoValidExecutable: errMsg = "Could not find a valid executable for the version of Roblox that you are trying to launch. Please re-install and try again."; break;
        case EngineLaunchResponse::FailedToCreateProcess: errMsg = "Could not create an injector process. Check if noobhook_x86_injector.exe is inside of the noobWarrior installation folder."; break;
        case EngineLaunchResponse::InjectFailed: errMsg = "Failed to inject into the Roblox process."; break;
        case EngineLaunchResponse::InjectDllMissing: errMsg = "Failed to locate DLL file. Please make sure it's in the right place."; break;
        case EngineLaunchResponse::InjectCannotAccessProcess: errMsg = "Could not access the Roblox process in order to perform DLL injection. Do you have a kernel-level anti-cheat running?"; break;
        case EngineLaunchResponse::InjectWrongArchitecture: errMsg = "Tried injecting 64-bit DLL into 32-bit process. If you are on a 32-bit version of Windows, this error message is misleading. Feel free to fix it!"; break;
        case EngineLaunchResponse::InjectCannotWriteToProcessMemory: errMsg = "Could not write arbitrary memory to the Roblox process."; break;
        case EngineLaunchResponse::InjectFailedToGetModuleHandle: errMsg = "The injector could not resolve a required module handle inside the target process."; break;
        case EngineLaunchResponse::InjectFailedToGetFunctionAddress: errMsg = "The injector could not locate a required function inside the target process."; break;
        case EngineLaunchResponse::InjectCannotCreateThreadInProcess: errMsg = "Could not create a thread in the Roblox process."; break;
        case EngineLaunchResponse::InjectThreadTimedOut: errMsg = "The injected thread in the Roblox process timed out before completing."; break;
        case EngineLaunchResponse::InjectCouldNotGetReturnValueOfLoadLibrary: errMsg = "Could not get the return value of the LoadLibrary API call."; break;
        case EngineLaunchResponse::InjectFailedToLoadLibrary: errMsg = "Failed to load the DLL file. Please make sure that it's in the right place and see if the version of Roblox you're using is supported."; break;
        case EngineLaunchResponse::InjectFailedToResumeProcess: errMsg = "Failed to resume Roblox process after injecting DLL."; break;
        case EngineLaunchResponse::WineMissing: errMsg = "A Wine installation could not be found on your system. Please install it. If you have installed it, go to the Settings menu and configure your Wine path."; break;
        case EngineLaunchResponse::FailedToLoadPlace: errMsg = "Failed to write to the server.rbxl file."; break;
        }
        QMessageBox::critical(dialog, "Cannot Launch Engine", errMsg);
        dialog->close();
    } else {
        QTimer::singleShot(5000, [dialogPtr]() {
            if (dialogPtr) {
                dialogPtr->deleteLater();
            }
        });
    }
}

void Application::ConnectToServer(const std::string &ip, uint16_t port) {
    ConnectToServer(ip, port, std::nullopt);
}

void Application::ConnectToServer(const std::string &ip, uint16_t port, std::optional<JoinTarget> join) {
    auto *dialog = new LoadingDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setModal(false);
    dialog->SetText(QString("Connecting to server emulator %1:%2...").arg(QString::fromStdString(ip), QString::number(port)));
    dialog->DisableCancel(false);
    dialog->show();

    auto cancelled = std::make_shared<bool>(false);
    QPointer<LoadingDialog> dialogPtr(dialog);

    connect(dialog, &QWidget::destroyed, [cancelled]() {
        *cancelled = true;
    });

    // Ask the host whether it requires auth before doing anything else.
    std::string url = "https://" + ip + ":" + std::to_string(port) + "/emu/v1/auth-info";
    QPointer<Application> self(this);
    std::thread([dialogPtr, cancelled, self, ip, port, url, join]() {
        bool authEnabled = false, passwordBased = true, allowGuests = false;
        std::string title, tagline, authType = "master", authMasterUrl;
        cpr::Response res = cpr::Get(cpr::Url{url}, cpr::VerifySsl{false},
                                     cpr::Timeout{std::chrono::milliseconds(5000)});
        if (res.error.code == cpr::ErrorCode::OK && res.status_code == 200) {
            nlohmann::json j = nlohmann::json::parse(res.text, nullptr, false);
            if (!j.is_discarded()) {
                authEnabled   = j.value("authEnabled", false);
                passwordBased = j.value("passwordBased", true);
                allowGuests   = j.value("allowGuests", false);
                authType      = j.value("authType", std::string{"master"});
                authMasterUrl = j.value("authMasterUrl", std::string{});
                nlohmann::json b = j.value("branding", nlohmann::json::object());
                title   = b.value("title", std::string{});
                tagline = b.value("tagline", std::string{});
            }
        }
        QTimer::singleShot(0, qApp, [dialogPtr, cancelled, self, ip, port, authEnabled, passwordBased, allowGuests, authType, authMasterUrl, title, tagline, join]() {
            if (*cancelled || !self) return;
            self->PromptAndConnect(ip, port, authEnabled, passwordBased, allowGuests,
                                   QString::fromStdString(authType), QString::fromStdString(authMasterUrl),
                                   QString::fromStdString(title), QString::fromStdString(tagline), join);
            if (dialogPtr)
                dialogPtr->close();
        });
    }).detach();
}

void Application::PromptAndConnect(const std::string &ip, uint16_t port, bool authEnabled,
                                   bool passwordBased, bool allowGuests, const QString &authType,
                                   const QString &authMasterUrl, const QString &title,
                                   const QString &tagline, std::optional<JoinTarget> join) {
    if (!authEnabled) {
        DoConnect(ip, port, "", join);
        return;
    }

    // Slave mode: identity comes from a master server. Prefer a direct login on the host's master,
    // otherwise reuse the active master account (for federation), else prompt to sign in (or play as guest).
    if (authType == "slave") {
        if (Account *direct = MasterHttp::FindAccount(authMasterUrl);
            direct != nullptr && !direct->Token.empty() && !direct->Url.empty()) {
            ConnectWithMaster(ip, port, QString::fromStdString(direct->Url),
                              QString::fromStdString(direct->Token), authMasterUrl, join);
            return;
        }
        if (Account *active = mCore->GetMasterKeychain()->GetActiveAccount();
            active != nullptr && !active->Token.empty() && !active->Url.empty()) {
            ConnectWithMaster(ip, port, QString::fromStdString(active->Url),
                              QString::fromStdString(active->Token), authMasterUrl, join);
            return;
        }

        MasterLoginDialog dlg(nullptr, title, tagline, authMasterUrl, allowGuests);
        if (dlg.exec() != QDialog::Accepted)
            return; // cancelled
        if (dlg.SelectedMode() == MasterLoginDialog::Mode::Guest) {
            DoConnect(ip, port, "", join);
            return;
        }

        Core* core = mCore;
        QPointer<Application> self(this);
        std::string masterUrl = dlg.MasterUrl().toStdString();
        std::string username = dlg.Username().toStdString();
        std::string password = dlg.Password().toStdString();
        std::string target = authMasterUrl.toStdString();
        std::thread([self, core, ip, port, masterUrl, username, password, target, join]() {
            bool ok = core->LoginToMaster(masterUrl, username, password);
            // LoginToMaster stores the fresh session on the now-active master account.
            Account *acc = ok ? core->GetMasterKeychain()->GetActiveAccount() : nullptr;
            std::string token = acc != nullptr ? acc->Token : "";
            QTimer::singleShot(0, qApp, [self, ip, port, masterUrl, token, target, join]() {
                if (!self) return;
                if (token.empty()) {
                    QMessageBox::critical(nullptr, "Sign in failed", "Your master server rejected those credentials.");
                    return;
                }
                self->ConnectWithMaster(ip, port, QString::fromStdString(masterUrl), QString::fromStdString(token),
                                        QString::fromStdString(target), join);
            });
        }).detach();
        return;
    }

    // Master mode: reuse a cached login for this host if it's still valid, else prompt.
    std::string cachedToken = mCore->GetCachedRemoteHostToken(ip, port);
    if (!cachedToken.empty()) {
        Core* core = mCore;
        QPointer<Application> self(this);
        std::thread([self, core, ip, port, cachedToken, passwordBased, allowGuests, title, tagline, join]() {
            bool valid = core->ValidateRemoteHostSession(ip, port, cachedToken);
            if (!valid)
                core->ForgetRemoteHostLogin(ip, port); // stale: drop it so we don't loop on a dead token
            QTimer::singleShot(0, qApp, [self, ip, port, valid, cachedToken, passwordBased, allowGuests, title, tagline, join]() {
                if (!self) return;
                if (valid)
                    self->DoConnect(ip, port, cachedToken, join);
                else
                    self->PromptMasterLogin(ip, port, passwordBased, allowGuests, title, tagline, join);
            });
        }).detach();
        return;
    }
    PromptMasterLogin(ip, port, passwordBased, allowGuests, title, tagline, join);
}

void Application::PromptMasterLogin(const std::string &ip, uint16_t port, bool passwordBased,
                                    bool allowGuests, const QString &title, const QString &tagline, std::optional<JoinTarget> join) {
    // Log in directly against the host (master mode). On success LoginToRemoteHost caches the session.
    ServerLoginDialog dlg(nullptr, title, tagline, passwordBased, allowGuests);
    if (dlg.exec() != QDialog::Accepted)
        return; // cancelled
    if (dlg.SelectedMode() == ServerLoginDialog::Mode::Guest) {
        DoConnect(ip, port, "", join);
        return;
    }

    Core* core = mCore;
    QPointer<Application> self(this);
    std::string username = dlg.Username().toStdString();
    std::string password = dlg.Password().toStdString();
    std::thread([self, core, ip, port, username, password, join]() {
        std::optional<std::string> token = core->LoginToRemoteHost(ip, port, username, password);
        QTimer::singleShot(0, qApp, [self, ip, port, token, join]() {
            if (!self) return;
            if (!token) {
                QMessageBox::critical(nullptr, "Login Failed", "The server rejected those credentials.");
                return;
            }
            self->DoConnect(ip, port, *token, join);
        });
    }).detach();
}

void Application::ConnectWithMaster(const std::string &ip, uint16_t port, const QString &masterUrl,
                                    const QString &sessionToken, const QString &targetMasterUrl, std::optional<JoinTarget> join) {
    Core* core = mCore;
    QPointer<Application> self(this);
    std::string master = masterUrl.toStdString();
    std::string token = sessionToken.toStdString();
    std::string target = targetMasterUrl.toStdString();
    std::thread([self, core, ip, port, master, token, target, join]() {
        std::string error;
        std::optional<std::string> voucher = core->MintJoinVoucher(master, token, target, &error);
        QTimer::singleShot(0, qApp, [self, ip, port, voucher, error, join]() {
            if (!self) return;
            if (!voucher) {
                QMessageBox::critical(nullptr, "Join failed",
                    QString("Could not obtain a join voucher:\n\n%1").arg(QString::fromStdString(error)));
                return;
            }
            self->DoConnect(ip, port, *voucher, join);
        });
    }).detach();
}

bool Application::ClaimInstance(const QString &launchUrl) {
    // Keyed by the data folder, so a portable copy and the installed app don't count as each other.
    const QString dataDir = QString::fromStdString(mCore->GetUserDataDir().string());
    const QString name = QString("noobWarrior-%1").arg(
        QString(QCryptographicHash::hash(dataDir.toUtf8(), QCryptographicHash::Sha1).toHex().left(16)));

    QLocalSocket probe;
    probe.connectToServer(name);
    if (probe.waitForConnected(500)) {
        probe.write((launchUrl.isEmpty() ? QString("show") : launchUrl).toUtf8() + "\n");
        probe.waitForBytesWritten(1000);
        probe.disconnectFromServer();
        return false;
    }

    QLocalServer::removeServer(name); // a crashed instance can leave its socket behind
    mInstanceServer = new QLocalServer(this);
    mInstanceServer->setSocketOptions(QLocalServer::UserAccessOption);
    if (!mInstanceServer->listen(name)) {
        mCore->Out("QtApplication", "Couldn't listen for other launches: {}", mInstanceServer->errorString().toStdString());
        return true;
    }
    connect(mInstanceServer, &QLocalServer::newConnection, this, [this]() {
        while (QLocalSocket *socket = mInstanceServer->nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket]() {
                if (!socket->canReadLine())
                    return;
                const QString message = QString::fromUtf8(socket->readLine(4096)).trimmed();
                if (message.startsWith("noobwarrior:", Qt::CaseInsensitive)) {
                    HandleLaunchUrl(message);
                } else if (mLauncher != nullptr) {
                    mLauncher->activateWindow();
                    mLauncher->raise();
                } else {
                    mLauncher = new Launcher();
                    mLauncher->setAttribute(Qt::WA_DeleteOnClose);
                    connect(mLauncher, &QDialog::destroyed, [this]() { mLauncher = nullptr; });
                    mLauncher->show();
                }
            });
        }
    });
    return true;
}

void Application::RegisterUrlScheme() {
    const QString exe = QDir::toNativeSeparators(applicationFilePath());
#if defined(Q_OS_WIN)
    QSettings classes("HKEY_CURRENT_USER\\Software\\Classes\\noobwarrior", QSettings::NativeFormat);
    classes.setValue("Default", "URL:noobWarrior join link");
    classes.setValue("URL Protocol", "");
    classes.setValue("DefaultIcon/Default", QString("\"%1\",0").arg(exe));
    classes.setValue("shell/open/command/Default", QString("\"%1\" \"%2\"").arg(exe, "%1"));
#elif defined(Q_OS_LINUX)
    const QString appsDir = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    QDir().mkpath(appsDir);
    QFile desktop(appsDir + "/noobwarrior-join.desktop");
    if (desktop.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        desktop.write(QString("[Desktop Entry]\nType=Application\nName=noobWarrior\nExec=\"%1\" %u\n"
                              "MimeType=x-scheme-handler/noobwarrior;\nNoDisplay=true\nTerminal=false\n").arg(exe).toUtf8());
        desktop.close();
        QProcess::startDetached("xdg-mime", {"default", "noobwarrior-join.desktop", "x-scheme-handler/noobwarrior"});
    }
#endif
}

namespace {

std::string JsonText(const nlohmann::json &object, const char *key) {
    const auto found = object.find(key);
    if (found == object.end() || found->is_null())
        return {};
    if (found->is_string())
        return found->get<std::string>();
    return found->dump();
}

std::string WorkshopCanonical(const nlohmann::json &manifest) {
    return "nw-workshop1\n" + JsonText(manifest, "Id") + "\n" + JsonText(manifest, "Version") + "\n" +
        JsonText(manifest, "Hash") + "\n" + JsonText(manifest, "SizeBytes") + "\n" +
        (manifest.contains("EngineDate") ? "date:" + JsonText(manifest, "EngineDate") : JsonText(manifest, "EngineEra")) + "\n" + JsonText(manifest, "PlaceId");
}

QString Sha256File(const std::filesystem::path &path, QString *error) {
    QFile file(QString::fromStdWString(path.wstring()));
    if (!file.open(QIODevice::ReadOnly)) {
        if (error != nullptr)
            *error = "Could not open the downloaded file.";
        return {};
    }

    QCryptographicHash digest(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(1024 * 1024);
        if (chunk.isEmpty() && file.error() != QFileDevice::NoError) {
            if (error != nullptr)
                *error = "Could not read the downloaded file.";
            return {};
        }
        digest.addData(chunk);
    }
    return QString::fromLatin1(digest.result().toHex());
}

// Only the highest-priority database can supply this place. Snapshot its
// identity on the core loop, then hash the file on the download worker.
struct SoloSource {
    std::filesystem::path path;
    std::filesystem::file_time_type modified;
    bool operator==(const SoloSource &) const = default;
};

std::optional<SoloSource> MountedSoloSource(EmuDbManager *manager, int64_t placeId) {
    auto *owner = manager ? manager->GetFirstDbWhereItemExists(ItemType::Asset, placeId) : nullptr;
    if (!owner)
        return std::nullopt;
    const auto path = owner->GetFilePath();
    std::error_code ec;
    const auto modified = std::filesystem::last_write_time(path, ec);
    // The main file alone cannot establish identity with pending SQLite changes.
    auto wal = path;
    wal += "-wal";
    if (ec || owner->IsDirty() || std::filesystem::exists(wal, ec) || ec)
        return SoloSource{};
    return SoloSource{path, modified};
}

QString SafePathPart(const QString &text) {
    QString safe = text;
    for (QChar &c : safe) {
        if (!c.isLetterOrNumber() && c != '.' && c != '-' && c != '_')
            c = '_';
    }
    return safe;
}

// A server build and a desktop player are different installations. Decide
// how to connect only once the host reports the running build.
bool UseWorkshopBrowser(Core *core, int version, QUrl page, int64_t placeId,
                        const QString &host = {}, int webPort = 0) {
    for (const Engine &engine : core->GetInstalledEngines()) {
        if (engine.Side == EngineSide::Client && engine.Os == EngineOs::Windows &&
            (version <= 0 || ParseEraVersion(engine.Version) == version))
            return false;
    }
    bool web = version <= 0;
    for (size_t i = 0; i < kSupportedEngineCount; ++i) {
        const auto &build = kSupportedEngines[i];
        if (build.Os == EngineOs::Web && ParseEraVersion(build.Version) == version)
            web = true;
    }
    if (!web || (host.isEmpty() && !core->GetWasmClientDir())) {
        QMessageBox::critical(nullptr, "Workshop", web
            ? "This game needs the WebClient. Studio can host the game but cannot play it."
            : "No installed desktop player matches the running game server.");
        return true;
    }
    QUrlQuery query;
    query.addQueryItem("placeId", QString::number(placeId));
    if (!host.isEmpty()) {
        if (webPort <= 0 || webPort > 65535) {
            QMessageBox::critical(nullptr, "Workshop", "Browser play requires a WebClient on the master and a host listed in its server directory.");
            return true;
        }
        query.addQueryItem("emu", host);
        query.addQueryItem("port", QString::number(webPort));
    }
    page.setQuery(query);
    if (!QDesktopServices::openUrl(page))
        QMessageBox::critical(nullptr, "Workshop", "Could not open the game in your browser.");
    return true;
}

// Only touch the database manager on the core event loop. A launch can be
// pending for some time before the server registers its port.
void WatchSoloMount(Core *core, EmuDb *database, int64_t placeId) {
    QTimer::singleShot(3000, qApp, [core, database, placeId]() {
        core->RunOnEventLoop([core, database, placeId]() {
            auto *manager = core->GetEmuDbManager();
            const auto *info = manager ? manager->GetMountInfo(database) : nullptr;
            if (!info || info->OwnerPluginId != "__workshop_solo__")
                return;
            if (auto *emu = core->GetServerEmulator()) {
                const auto servers = emu->GetRunningGameServers();
                if (emu->IsGameServerStarting(placeId) ||
                    std::any_of(servers.begin(), servers.end(), [placeId](const RunningInstance &server) {
                        return server.PlaceId == placeId;
                    })) {
                    WatchSoloMount(core, database, placeId);
                    return;
                }
            }
            if (manager->Unmount(database))
                delete database;
        });
    });
}

void PruneSoloCache(const std::filesystem::path &directory, uint64_t maxBytes,
                    const std::filesystem::path &keep) {
    std::error_code ec;
    if (!std::filesystem::is_directory(directory, ec))
        return;

    struct Entry {
        std::filesystem::file_time_type Modified;
        std::filesystem::path Path;
        uint64_t Size {0};
    };
    std::vector<Entry> entries;
    uint64_t total = 0;
    for (const auto &item : std::filesystem::directory_iterator(directory, ec)) {
        if (!item.is_regular_file(ec))
            continue;
        const uint64_t size = item.file_size(ec);
        entries.push_back({item.last_write_time(ec), item.path(), size});
        total += size;
    }
    if (total <= maxBytes)
        return;

    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        return a.Modified < b.Modified;
    });
    for (const Entry &entry : entries) {
        if (total <= maxBytes)
            break;
        if (entry.Path == keep)
            continue;
        std::filesystem::remove(entry.Path, ec);
        if (!ec)
            total -= std::min(total, entry.Size);
        ec.clear();
    }
}

void RecordWorkshopSubscription(Core *core, const std::string &domain, int64_t id, const std::string &name,
                                const std::string &type, int64_t version, const std::string &hash,
                                const std::string &localFilename, std::optional<int64_t> engineDate) {
    if (core == nullptr)
        return;
    core->RunOnEventLoop([core, domain, id, name, type, version, hash, localFilename, engineDate]() {
        LuaState *lua = core->GetLuaState();
        if (lua == nullptr)
            return;

        const std::filesystem::path path = core->GetUserDataDir() / "workshop_subscriptions.luau";
        sol::table root = lua->create_table();
        std::error_code ec;
        if (std::filesystem::is_regular_file(path, ec)) {
            std::ifstream input(path, std::ios::binary);
            std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
            sol::environment env(*lua, sol::create);
            sol::protected_function_result loaded = lua->safe_script(source, env, sol::script_pass_on_error);
            if (loaded.valid() && loaded.get_type() == sol::type::table)
                root = loaded;
        }

        sol::table subscriptions = lua->create_table();
        sol::object existingSubscriptions = root["subscriptions"];
        if (existingSubscriptions.valid() && existingSubscriptions.get_type() == sol::type::table)
            subscriptions = existingSubscriptions.as<sol::table>();
        else
            root["subscriptions"] = subscriptions;

        sol::table entry = lua->create_table();
        bool found = false;
        for (const auto &kv : subscriptions) {
            if (kv.second.get_type() != sol::type::table)
                continue;
            sol::table candidate = kv.second.as<sol::table>();
            sol::optional<int64_t> candidateId = candidate["id"];
            sol::optional<std::string> candidateDomain = candidate["domain"];
            if (!candidateId.has_value() || *candidateId != id)
                continue;
            if (!candidateDomain.has_value() || *candidateDomain != domain)
                continue;
            entry = candidate;
            found = true;
            break;
        }

        entry["id"] = id;
        entry["domain"] = domain;
        entry["name"] = name;
        entry["type"] = type;
        entry["version"] = version;
        entry["hash"] = hash;
        entry["local_filename"] = localFilename;
        entry["engine_era"] = sol::lua_nil;
        if (engineDate.has_value())
            entry["engine_date"] = *engineDate;
        else
            entry["engine_date"] = sol::lua_nil;
        bool autoUpdate = true;
        if (found) {
            sol::optional<bool> storedAutoUpdate = entry["auto_update"];
            if (storedAutoUpdate.has_value())
                autoUpdate = *storedAutoUpdate;
        }
        entry["auto_update"] = autoUpdate;
        if (!found) {
            entry["installed_at"] = static_cast<int64_t>(std::time(nullptr));
            subscriptions[subscriptions.size() + 1] = entry;
        }

        sol::protected_function block = (*lua)["serpent"]["block"];
        sol::protected_function_result encoded = block(root, lua->create_table_with("comment", false));
        if (!encoded.valid())
            return;
        const std::string body = "return " + encoded.get<std::string>() + "\n";

        const std::filesystem::path temporary = path.string() + ".tmp";
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            if (!output)
                return;
            output << body;
            output.flush();
            if (!output.good())
                return;
        }
        std::filesystem::rename(temporary, path, ec);
        if (ec) {
            ec.clear();
            std::filesystem::remove(path, ec);
            ec.clear();
            std::filesystem::rename(temporary, path, ec);
        }
    });
}

} // namespace

void Application::PrepareRoom(const QString &master, const QString &visibility, HostedPlace place) {
    mRoomMaster = master;
    mVisibility = visibility;
    mPendingPlace = std::move(place);
}

void Application::JoinRoom(QString master, QString code) {
    code = code.trimmed();
    const int atPos = code.indexOf('@');
    if (atPos >= 0) {
        if (code.indexOf('@', atPos + 1) >= 0) {
            QMessageBox::warning(nullptr, "Join room", "Check the room code and master server address.");
            return;
        }
        const QString hostPart = code.mid(atPos + 1).trimmed();
        code = code.left(atPos).trimmed();
        const bool badChars = hostPart.isEmpty() || hostPart.contains('/') || hostPart.contains('\\') ||
            hostPart.contains('?') || hostPart.contains('#') || hostPart.contains(' ');
        const QUrl probe("https://" + hostPart);
        if (badChars || !probe.isValid() || probe.host().isEmpty() || !probe.userInfo().isEmpty() ||
            !probe.path().isEmpty() || probe.hasQuery() || probe.hasFragment()) {
            QMessageBox::warning(nullptr, "Join room", "Check the master server address in the invite code.");
            return;
        }

        QString resolved;
        for (const MasterServerEntry &entry : MasterServerStore::Load()) {
            if (MasterServerStore::HostOf(entry.Url).compare(hostPart, Qt::CaseInsensitive) == 0 ||
                (!entry.Domain.isEmpty() && entry.Domain.compare(hostPart, Qt::CaseInsensitive) == 0)) {
                resolved = entry.Url;
                break;
            }
        }
        if (resolved.isEmpty()) {
            for (const Account &acc : mCore->GetMasterKeychain()->GetAccounts()) {
                const QString accUrl = QString::fromStdString(acc.Url);
                if (MasterServerStore::HostOf(accUrl).compare(hostPart, Qt::CaseInsensitive) == 0) {
                    resolved = accUrl;
                    break;
                }
            }
        }
        if (resolved.isEmpty()) {
            const QString hostLower = probe.host().toLower();
            const bool isLoopback = hostLower == "localhost" || hostLower == "127.0.0.1" ||
                hostLower == "::1" || hostLower == "[::1]";
            resolved = (isLoopback ? QStringLiteral("http://") : QStringLiteral("https://")) + hostPart;
        }
        master = resolved;
    }

    if (master.isEmpty()) {
        if (auto *account = mCore->GetMasterKeychain()->GetActiveAccount())
            master = QString::fromStdString(account->Url);
    }
    master = MasterServerStore::NormalizeUrl(master);
    const QUrl endpoint(master);
    static const QRegularExpression validRoom("^(NW-[0-9A-Z]{4}-[0-9A-Z]{4}|[0-9a-f]{32})$",
                                             QRegularExpression::CaseInsensitiveOption);
    if (!validRoom.match(code).hasMatch() || !endpoint.isValid() || endpoint.host().isEmpty() ||
        !endpoint.userInfo().isEmpty() || endpoint.hasQuery() || endpoint.hasFragment() ||
        (endpoint.scheme() != "https" && endpoint.scheme() != "http")) {
        QMessageBox::warning(nullptr, "Join room", "Check the room code and select a master server.");
        return;
    }

    auto *client = mCore->GetServerEmulator()->GetPeerTunnelClient();
    auto *loading = new LoadingDialog(nullptr);
    loading->setAttribute(Qt::WA_DeleteOnClose);
    loading->DisableCancel(false);
    loading->show();
    QPointer<LoadingDialog> dialog(loading);
    auto pending = std::make_shared<bool>(true);
    connect(loading, &QObject::destroyed, this, [pending, client] {
        if (*pending)
            client->Disconnect();
    });
    auto start = [this, client, pending, master, code, dialog](std::string token) {
        if (!dialog)
            return;
        client->Connect(master.toStdString(), token, code.toStdString(),
            [dialog](std::string status) {
                if (dialog)
                    dialog->SetText(QString::fromStdString(status));
            },
            [this, dialog, pending, master](std::string error, RoomInfo room) {
                *pending = false;
                if (dialog)
                    dialog->close();
                if (!error.empty()) {
                    QMessageBox::warning(nullptr, "Join room", QString::fromStdString(error));
                    return;
                }
                // A private invite code grants access. Don't put it in the history file.
                if (room.Visibility != "private")
                    ServerHistory::Remember(ServerHistory::Link(master, QString::fromStdString(room.RoomId)),
                                            QString::fromStdString(room.PlaceName));
                ConnectToServer("127.0.0.1", room.LocalTcpPort, JoinTarget{room.PlaceId, room.LocalUdpPort});
            });
    };

    const auto token = MasterHttp::SessionToken(master);
    auto *active = mCore->GetMasterKeychain()->GetActiveAccount();
    if (!token.empty() || !active || active->Token.empty())
        return start(token);

    // Send only the signed voucher across masters. The account's session stays on its home server.
    const auto home = QString::fromStdString(active->Url);
    loading->SetText("Checking your account with the room's master server...");
    MasterHttp::Post(this, home, "/v1/join/mint-voucher", {{"target_url", master.toStdString()}},
        [this, master, dialog, start](const MasterResponse &mint) {
            if (!dialog)
                return;
            if (!mint.Ok)
                return start({});
            MasterHttp::Post(this, master, "/v1/tunnel/visit", {{"voucher", mint.Body}},
                [start](const MasterResponse &visit) {
                    auto reply = nlohmann::json::parse(visit.Body, nullptr, false);
                    start(visit.Ok && reply.is_object() && reply["Token"].is_string()
                        ? reply["Token"].get<std::string>() : std::string());
                });
        });
}

void Application::HandleLaunchUrl(const QString &url) {
    const QUrl link(url);
    const QUrlQuery query(link);
    const QString host = link.host().toLower();
    if (host == "join" && query.queryItemValue("v") == "3") {
        JoinRoom(query.queryItemValue("master", QUrl::FullyDecoded),
                 query.queryItemValue(query.hasQueryItem("code") ? "code" : "room"));
        return;
    }
    if (host == "play" || host == "play-solo" || host == "subscribe") {
        HandleWorkshopUrl(link);
        return;
    }
    std::string ip;
    int port = 0;
    int64_t placeId = 0;
    std::string ticket;
    std::optional<uint16_t> serverPort;

    if (query.hasQueryItem("descriptor")) {
        // The first link format: a JSON descriptor. Any identity in it is ignored; nothing in a link
        // decides who joins.
        nlohmann::json d = nlohmann::json::parse(query.queryItemValue("descriptor", QUrl::FullyDecoded).toStdString(), nullptr, false);
        if (d.is_object() && d.contains("Emulator") && d["Emulator"].is_object()) {
            ip = d["Emulator"].value("Ip", std::string());
            port = d["Emulator"].value("Port", 0);
        }
        if (d.is_object())
            placeId = d.value("PlaceId", static_cast<int64_t>(0));
    } else {
        ip = query.queryItemValue("host", QUrl::FullyDecoded).toStdString();
        port = query.queryItemValue("port").toInt();
        placeId = query.queryItemValue("place").toLongLong();
        ticket = query.queryItemValue("ticket").toStdString();
        // Optional: the game port of one running server, from a website's per-server Join button.
        const int server = query.queryItemValue("server").toInt();
        if (server > 0 && server <= 65535)
            serverPort = static_cast<uint16_t>(server);
    }

    const bool hostOk = !ip.empty() && ip.size() <= 253 && std::all_of(ip.begin(), ip.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '.' || c == '-' || c == ':' || c == '[' || c == ']';
    });
    const bool ticketOk = ticket.size() <= 128 && std::all_of(ticket.begin(), ticket.end(), [](unsigned char c) {
        return std::isxdigit(c);
    });
    if (link.host() != "join" || !hostOk || port <= 0 || port > 65535 || placeId <= 0 || !ticketOk) {
        QMessageBox::critical(nullptr, "Can't Join", "That join link isn't complete. Press Play on the website again.");
        return;
    }

    if (ticket.empty()) {
        // No ticket, as from a server whose website doesn't sign players in: connect the usual way,
        // with a saved login or a login prompt, and join the place at the end of it.
        ConnectToServer(ip, static_cast<uint16_t>(port), JoinTarget{placeId, serverPort});
        return;
    }

    auto *dialog = new LoadingDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setModal(false);
    dialog->SetText(QString("Signing in to %1...").arg(QString::fromStdString(ip)));
    dialog->show();
    QPointer<LoadingDialog> dialogPtr(dialog);
    QPointer<Application> self(this);
    Core *core = mCore;
    const uint16_t emuPort = static_cast<uint16_t>(port);
    std::thread([self, dialogPtr, core, ip, emuPort, ticket, placeId, serverPort]() {
        std::string error;
        std::optional<std::string> token = core->RedeemLaunchTicket(ip, emuPort, ticket, &error);
        QTimer::singleShot(0, qApp, [self, dialogPtr, ip, emuPort, token, error, placeId, serverPort]() {
            if (dialogPtr)
                dialogPtr->close();
            if (!self)
                return;
            if (!token) {
                QMessageBox::critical(nullptr, "Can't Join", QString::fromStdString(error));
                return;
            }
            self->JoinPlace(ip, emuPort, *token, placeId, serverPort);
        });
    }).detach();
}

void Application::HandleWorkshopUrl(const QUrl &link) {
    const QString mode = link.host().toLower();
    QString path = link.path();
    if (path.startsWith('/'))
        path.remove(0, 1);
    const int at = path.lastIndexOf('@');
    if (at <= 0 || at == path.size() - 1) {
        QMessageBox::critical(nullptr, "Workshop", "That workshop link is missing the item id or the master domain.");
        return;
    }

    const QString idPart = path.left(at);
    const QString domain = path.mid(at + 1).toLower();
    const QUrlQuery query(link);
    const QString uriHash = query.queryItemValue("hash").toLower();

    static const QRegularExpression idPattern("^[A-Za-z0-9_-]+$");
    static const QRegularExpression slugPattern("^[1-9][0-9]*$");
    static const QRegularExpression domainPattern("^[A-Za-z0-9](?:[A-Za-z0-9.-]*[A-Za-z0-9])?$");
    static const QRegularExpression hashPattern("^[0-9a-f]{64}$");
    if (!idPattern.match(idPart).hasMatch() || idPart.size() > 64) {
        QMessageBox::critical(nullptr, "Workshop", "That workshop link has an invalid item id.");
        return;
    }
    if (domain.isEmpty() || domain.size() > 253 || !domainPattern.match(domain).hasMatch() ||
        domain.contains("..")) {
        QMessageBox::critical(nullptr, "Workshop", "That workshop link has an invalid master domain.");
        return;
    }
    if (!uriHash.isEmpty() && !hashPattern.match(uriHash).hasMatch()) {
        QMessageBox::critical(nullptr, "Workshop", "That workshop link has an invalid file checksum.");
        return;
    }
    const bool numericId = slugPattern.match(idPart).hasMatch();
    const int64_t requestedId = numericId ? idPart.toLongLong() : 0;

    QString base;
    QString rememberedKey;
    QString rememberedName;
    for (const MasterServerEntry &entry : MasterServerStore::Load()) {
        const QString host = QUrl(entry.Url).host().toLower();
        if (entry.Domain.compare(domain, Qt::CaseInsensitive) == 0 || host.compare(domain, Qt::CaseInsensitive) == 0) {
            base = entry.Url;
            rememberedKey = entry.PublicKey;
            rememberedName = entry.Name;
            break;
        }
    }
    if (base.isEmpty()) {
        if (domain == "localhost" || domain == "127.0.0.1" || domain == "::1")
            base = "http://" + domain;
        else
            base = "https://" + domain;
    } else if (domain == "localhost" || domain == "127.0.0.1") {
        QUrl url(base);
        if (url.scheme().isEmpty()) {
            url.setScheme("http");
            base = url.toString();
        }
    }

    const QUrl endpoint(base);
    const bool local = endpoint.host() == "localhost" || endpoint.host() == "127.0.0.1" || endpoint.host() == "::1";
    if (!endpoint.isValid() || endpoint.host().isEmpty() || !endpoint.userInfo().isEmpty() ||
        (endpoint.scheme() != "https" && !(local && endpoint.scheme() == "http"))) {
        QMessageBox::critical(nullptr, "Workshop", "Configure this master with an HTTPS address before launching.");
        return;
    }

    auto *dialog = new LoadingDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setModal(false);
    dialog->SetText("Contacting " + domain + "...");
    dialog->show();

    QPointer<LoadingDialog> dialogPtr(dialog);
    QPointer<Application> self(this);
    Core *core = mCore;

    std::thread([self, dialogPtr, core, mode, domain, idPart, requestedId, uriHash, base, local]() {
        auto fail = [self, dialogPtr](const QString &message) {
            QTimer::singleShot(0, qApp, [self, dialogPtr, message]() {
                if (!self || !dialogPtr || !dialogPtr->isVisible()) return;
                dialogPtr->close();
                QMessageBox::critical(nullptr, "Workshop", message);
            });
        };

        cpr::Response infoResponse = cpr::Get(
            cpr::Url{(base + "/fed/v1/info").toStdString()},
            cpr::ConnectTimeout{std::chrono::seconds(5)}, cpr::Timeout{std::chrono::seconds(12)}, cpr::VerifySsl{!local}, cpr::Redirect{false});
        if (infoResponse.error.code != cpr::ErrorCode::OK || infoResponse.status_code != 200) {
            fail("Could not reach " + domain + ".");
            return;
        }
        nlohmann::json info = nlohmann::json::parse(infoResponse.text, nullptr, false);
        if (info.is_discarded() || !info.is_object() ||
            QString::fromStdString(JsonText(info, "Domain")).compare(domain, Qt::CaseInsensitive) != 0 ||
            !info["PublicKey"].is_string() || (info.contains("Name") && !info["Name"].is_string()) ||
            (info.contains("Tagline") && !info["Tagline"].is_string())) {
            fail("That address did not identify itself as " + domain + ".");
            return;
        }

        const QString encodedId = QString::fromUtf8(QUrl::toPercentEncoding(idPart));
        cpr::Response manifestResponse = cpr::Get(
            cpr::Url{(base + "/v1/workshop/manifest?id=" + encodedId).toStdString()},
            cpr::ConnectTimeout{std::chrono::seconds(5)}, cpr::Timeout{std::chrono::seconds(12)}, cpr::VerifySsl{!local}, cpr::Redirect{false});
        if (manifestResponse.error.code != cpr::ErrorCode::OK || manifestResponse.status_code != 200) {
            fail("That master has no manifest for this workshop item.");
            return;
        }
        nlohmann::json manifest = nlohmann::json::parse(manifestResponse.text, nullptr, false);
        if (!manifest.is_object() || !manifest["Id"].is_number_integer() ||
            !manifest["Hash"].is_string() || !manifest["Domain"].is_string() ||
            !manifest["PublicKey"].is_string() || !manifest["ManifestSignature"].is_string() ||
            (manifest.contains("ManifestCanonical") && !manifest["ManifestCanonical"].is_string()) ||
            (manifest.contains("Version") && !manifest["Version"].is_number_integer()) ||
            (manifest.contains("PlaceId") && !manifest["PlaceId"].is_number_integer()) ||
            (manifest.contains("EngineDate") && (!manifest["EngineDate"].is_number_integer() ||
                manifest["EngineDate"] <= 0 || manifest["EngineDate"] > 253402214400LL || manifest.contains("EngineEra"))) ||
            (manifest.contains("EngineEra") && !manifest["EngineEra"].is_number_integer()) ||
            (manifest.contains("Name") && !manifest["Name"].is_string()) ||
            (manifest.contains("Type") && !manifest["Type"].is_string())) {
            fail("The master sent a manifest that could not be read.");
            return;
        }

        QTimer::singleShot(0, qApp, [self, dialogPtr, core, mode, domain, idPart, requestedId, uriHash,
                                     base, info, manifest, local]() {
            if (!self || !dialogPtr || !dialogPtr->isVisible()) {
                if (dialogPtr)
                    dialogPtr->close();
                return;
            }

            const QString name = QString::fromStdString(manifest.value("Name", std::string{}));
            const QString manifestDomain = QString::fromStdString(manifest.value("Domain", std::string{}));
            const QString manifestKey = QString::fromStdString(manifest.value("PublicKey", std::string{}));
            const QString infoKey = QString::fromStdString(info.value("PublicKey", std::string{}));
            if (manifestDomain.compare(domain, Qt::CaseInsensitive) != 0 ||
                manifestKey.size() != 64 ||
                infoKey.compare(manifestKey, Qt::CaseInsensitive) != 0) {
                if (dialogPtr)
                    dialogPtr->close();
                QMessageBox::critical(nullptr, "Workshop", "The master sent a manifest with invalid origin information.");
                return;
            }

            QString pinnedKey;
            QString pinnedName;
            for (const MasterServerEntry &entry : MasterServerStore::Load()) {
                const QString host = QUrl(entry.Url).host().toLower();
                if (entry.Url.compare(base, Qt::CaseInsensitive) == 0 ||
                    entry.Domain.compare(domain, Qt::CaseInsensitive) == 0 ||
                    host.compare(domain, Qt::CaseInsensitive) == 0) {
                    pinnedKey = entry.PublicKey;
                    pinnedName = entry.Name;
                    break;
                }
            }

            if (pinnedKey.isEmpty()) {
                QMessageBox box(QMessageBox::Question, "Trust this master?",
                    QString("Download \"%1\" from %2?\n\nOnly trust a master server you know. "
                            "Its signing key is remembered so a later download can be verified.")
                        .arg(name.isEmpty() ? QString("this workshop item") : name, domain),
                    QMessageBox::Yes | QMessageBox::No, nullptr);
                auto *remember = new QCheckBox("Remember this master", &box);
                remember->setChecked(true);
                box.setCheckBox(remember);
                if (box.exec() != QMessageBox::Yes || !dialogPtr || !dialogPtr->isVisible()) {
                    if (dialogPtr)
                        dialogPtr->close();
                    return;
                }
                pinnedKey = manifestKey;
                if (remember->isChecked()) {
                    MasterServerEntry entry {};
                    entry.Url = base;
                    entry.Name = QString::fromStdString(info.value("Name", std::string{})).isEmpty()
                        ? domain : QString::fromStdString(info.value("Name", std::string{}));
                    entry.Domain = QString::fromStdString(info.value("Domain", std::string{}));
                    entry.Tagline = QString::fromStdString(info.value("Tagline", std::string{}));
                    entry.PublicKey = manifestKey;
                    if (!MasterServerStore::Add(entry))
                        MasterServerStore::TrustKey(base, manifestKey);
                }
            } else if (pinnedKey.compare(manifestKey, Qt::CaseInsensitive) != 0) {
                if (dialogPtr)
                    dialogPtr->close();
                QMessageBox::critical(nullptr, "Workshop",
                    "The master presented a different signing key than the one you trusted. "
                    "Remove it from the Online window and add it again if it really changed its key.");
                return;
            }

            const std::string canonical = WorkshopCanonical(manifest);
            const std::string serverCanonical = manifest.value("ManifestCanonical", std::string{});
            if (!serverCanonical.empty() && serverCanonical != canonical) {
                if (dialogPtr)
                    dialogPtr->close();
                QMessageBox::critical(nullptr, "Workshop", "The manifest's signed fields do not match its contents.");
                return;
            }
            const std::string signature = manifest.value("ManifestSignature", std::string{});
            if (!AuthUtil::Ed25519Verify(pinnedKey.toStdString(), canonical, signature)) {
                if (dialogPtr)
                    dialogPtr->close();
                QMessageBox::critical(nullptr, "Workshop", "The manifest's signature is not valid for this master.");
                return;
            }

            const QString expectedHash = QString::fromStdString(manifest.value("Hash", std::string{})).toLower();
            if (!hashPattern.match(expectedHash).hasMatch()) {
                if (dialogPtr)
                    dialogPtr->close();
                QMessageBox::critical(nullptr, "Workshop", "The manifest does not name a valid file checksum.");
                return;
            }
            if (!uriHash.isEmpty() && uriHash != expectedHash) {
                if (dialogPtr)
                    dialogPtr->close();
                QMessageBox::critical(nullptr, "Workshop",
                    "The item's checksum changed since the link was made. Open it from the workshop again.");
                return;
            }

            const int64_t manifestId = manifest.value("Id", static_cast<int64_t>(0));
            if (manifestId <= 0 || (requestedId > 0 && manifestId != requestedId)) {
                if (dialogPtr)
                    dialogPtr->close();
                QMessageBox::critical(nullptr, "Workshop", "The master returned a manifest for a different item.");
                return;
            }

            std::optional<int64_t> engineDate;
            if (manifest.contains("EngineDate"))
                engineDate = manifest["EngineDate"].get<int64_t>();
            const int64_t placeId = manifest.value("PlaceId", static_cast<int64_t>(0));
            const int64_t manifestVersion = manifest.value("Version", static_cast<int64_t>(1));

            if (mode != "subscribe") {
                if (placeId <= 0 || manifest.value("Type", "") == "plugin") {
                    if (dialogPtr) dialogPtr->close();
                    QMessageBox::critical(nullptr, "Workshop", "This item has no playable starting place.");
                    return;
                }
                if (mode == "play-solo") {
                    bool client = core->GetWasmClientDir().has_value();
                    bool server = false;
                    for (const Engine &engine : core->GetInstalledEngines()) {
                        client |= engine.Side == EngineSide::Client && engine.Os == EngineOs::Windows;
                        server |= FindSupportedEngine(engine) && (engine.Side == EngineSide::Server ||
                            (engine.Side == EngineSide::Studio && ParseEraVersion(engine.Version) >= 574));
                    }
                    if (!client || !server) {
                        if (dialogPtr) dialogPtr->close();
                        QMessageBox::critical(nullptr, "Play Solo", !client
                            ? "Install a desktop player or WebClient to play locally."
                            : "Install a server engine or a compatible Studio build to host this game.");
                        return;
                    }
                }
            }

            if (mode == "play") {
                const auto hostPtr = dialogPtr;
                hostPtr->SetText("Finding a volunteer host...");

                QString preference = "verified_first";
                if (Registry *registry = core->GetRegistry()) {
                    if (auto configured = registry->GetKeyValue<std::string>("workshop.volunteer_preference"))
                        preference = QString::fromStdString(*configured);
                }
                const bool preferVerified = preference.compare("any", Qt::CaseInsensitive) != 0;
                const bool requireVerified = preference.compare("verified_only", Qt::CaseInsensitive) == 0;
                const std::string playBase = base.toStdString();
                const int64_t playId = manifestId;
                const QString originDomain = domain;

                const auto token = MasterHttp::SessionToken(base);
                auto cancelled = std::make_shared<std::atomic_bool>(false);
                connect(hostPtr.data(), &QObject::destroyed, [cancelled]() { cancelled->store(true); });
                std::thread([self, hostPtr, playBase, playId, originDomain, preferVerified, requireVerified,
                             token, local, cancelled, expectedHash, placeId, legacyVersion = manifest.value("EngineEra", 0)]() {
                    nlohmann::json playBody = {
                        {"SubmissionId", playId},
                        {"ExpectedHash", expectedHash.toStdString()},
                        {"OriginDomain", originDomain.toStdString()},
                        {"PreferVerified", preferVerified},
                        {"RequireVerified", requireVerified},
                    };

                    auto finish = [self, hostPtr, playId, originDomain, expectedHash](QString message, bool solo = false) {
                        QTimer::singleShot(0, qApp, [=]() {
                            if (!self || !hostPtr || !hostPtr->isVisible())
                                return;
                            hostPtr->close();
                            if (!solo) {
                                QMessageBox::critical(nullptr, "Play Workshop Game", message);
                                return;
                            }
                            if (QMessageBox::question(nullptr, "Play Workshop Game",
                                    message + "\n\nDownload it and play solo on this computer?") == QMessageBox::Yes && self)
                                self->HandleWorkshopUrl(QUrl(QString("noobwarrior://play-solo/%1@%2?hash=%3")
                                    .arg(playId).arg(originDomain, expectedHash)));
                        });
                    };

                    cpr::Header headers{{"Content-Type", "application/json"}};
                    if (!token.empty())
                        headers["Cookie"] = ".ROBLOSECURITY=" + token;
                    auto response = cpr::Post(cpr::Url{playBase + "/v1/workshop/play"}, headers,
                        cpr::Body{playBody.dump()}, cpr::ConnectTimeout{5000}, cpr::Timeout{15000},
                        cpr::VerifySsl{!local}, cpr::Redirect{false});
                    nlohmann::json status;
                    std::string job;
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
                    while (!cancelled->load()) {
                        if (response.error.code != cpr::ErrorCode::OK)
                            return finish("Lost contact with the master. Check your connection and try again.");
                        status = nlohmann::json::parse(response.text, nullptr, false);
                        const auto error = JsonText(status, "Error");
                        if (response.status_code == 401 || error == "you must be signed in to play on a volunteer server")
                            return finish("Sign in to " + originDomain + " in the desktop app and try again.");
                        if (response.status_code == 503 && error == "no_volunteers_available")
                            return finish("No volunteer host is available right now.", true);
                        if (response.status_code != 200)
                            return finish(QString("The master rejected the request (HTTP %1). %2")
                                .arg(response.status_code).arg(QString::fromStdString(error).left(256).toHtmlEscaped()));
                        const auto state = JsonText(status, "Status");
                        if (!job.empty() && JsonText(status, "JobId") != job)
                            return finish("The master returned a different game session.");
                        if (state == "ready")
                            break;
                        if (state == "failed" || state == "stopped")
                            return finish("The host could not start the game. " +
                                QString::fromStdString(error).left(256).toHtmlEscaped(), true);
                        QString label;
                        if (state == "pending" || state == "assigned" || (job.empty() && state == "starting"))
                            label = "Waiting for the host...";
                        else if (state == "downloading")
                            label = "The host is downloading the game...";
                        else if (state == "starting")
                            label = "Starting the game server...";
                        else
                            return finish("The master returned an invalid game status.");
                        job = JsonText(status, "JobId");
                        if (job.empty())
                            return finish("The master did not return a game session.");
                        QTimer::singleShot(0, qApp, [hostPtr, label]() {
                            if (hostPtr) hostPtr->SetText(label);
                        });
                        std::this_thread::sleep_for(std::chrono::seconds(2));
                        if (cancelled->load()) return;
                        if (std::chrono::steady_clock::now() >= deadline)
                            return finish("The host took too long to start the game.", true);
                        response = cpr::Get(cpr::Url{playBase + "/v1/workshop/play-status"},
                            cpr::Parameters{{"job", job}}, cpr::ConnectTimeout{5000}, cpr::Timeout{10000},
                            cpr::VerifySsl{!local}, cpr::Redirect{false});
                    }
                    if (cancelled->load()) return;
                    if (!status["HostIdentity"].is_string() || !status["HostVerified"].is_boolean() ||
                        !status["EmulatorIp"].is_string() || !status["EmulatorPort"].is_number_integer() ||
                        !status["GamePort"].is_number_integer() || JsonText(status, "PlaceId") != std::to_string(placeId) ||
                        JsonText(status, "Hash") != expectedHash.toStdString())
                        return finish("The master returned an invalid or mismatched game session.");

                    const QString host = QString::fromStdString(status.value("HostIdentity", std::string{}));
                    const bool verified = status.value("HostVerified", false);
                    const QString ip = QString::fromStdString(status.value("EmulatorIp", std::string{}));
                    const auto emulatorPort = status["EmulatorPort"].get<int64_t>();
                    const auto gamePort = status["GamePort"].get<int64_t>();
                    // A community host picks or starts its own server, so it names no game port.
                    const bool community = JsonText(status, "Source") == "community";
                    if (ip.isEmpty() || emulatorPort <= 0 || emulatorPort > 65535 || gamePort > 65535 ||
                        (gamePort <= 0 && !community) || (requireVerified && !verified))
                        return finish("The host does not meet the connection or verification requirements.");

                    const int running = ParseEraVersion(JsonText(status, "EngineVersion"));
                    const int version = running > 0 ? running : legacyVersion;
                    const int webPort = QString::fromStdString(JsonText(status, "WebPort")).toInt();
                    const QUrl page(QString::fromStdString(playBase) + "/play/wasm");
                    QTimer::singleShot(0, qApp, [self, hostPtr, ip, emulatorPort, gamePort, placeId, host, verified,
                                                  version, webPort, page, community]() {
                        if (!self || !hostPtr || !hostPtr->isVisible())
                            return;
                        hostPtr->close();
                        if (UseWorkshopBrowser(self->GetCore(), version, page, placeId, ip, webPort))
                            return;
                        const QString attribution = community
                            ? QString("Hosted by %1.\nThis server keeps its own saves.").arg(host.isEmpty() ? QString("a community host") : host)
                            : QString("Hosted by %1 (%2).\nDataStore saves on volunteer servers are temporary.")
                                .arg(host.isEmpty() ? QString("a community volunteer") : host,
                                     verified ? "Verified Volunteer" : "Community Volunteer");
                        self->JoinPlace(ip.toStdString(), static_cast<uint16_t>(emulatorPort), "",
                            placeId, gamePort > 0 ? std::optional<uint16_t>(static_cast<uint16_t>(gamePort)) : std::nullopt,
                            attribution);
                    });
                }).detach();
                return;
            }

            const bool subscribe = mode == "subscribe";
            const std::string manifestType = manifest.value("Type", std::string("database"));
            const bool isPlugin = manifestType == "plugin";
            uint64_t soloCacheMaxMb = 4096;
            if (Registry *registry = core->GetRegistry()) {
                if (auto configured = registry->GetKeyValue<int64_t>("workshop.solo_cache_max_mb"))
                    soloCacheMaxMb = configured.value() < 0 ? 0 : static_cast<uint64_t>(*configured);
            }
            const std::filesystem::path userData = core->GetUserDataDir();
            const std::filesystem::path target = subscribe
                ? (isPlugin
                    ? userData / "plugins" / ("ws_" + SafePathPart(domain).toStdString() + "_" +
                        std::to_string(manifestId) + ".nwp")
                    : userData / "databases" / ("ws_" + SafePathPart(domain).toStdString() + "_" +
                        std::to_string(manifestId) + ".nwdb"))
                : userData / "cache" / "workshop_solo" / (expectedHash.toStdString() + ".nwdb");

            const auto downloadPtr = dialogPtr;
            downloadPtr->SetText(subscribe ? ("Subscribing to " + name + "...") : ("Preparing " + name + "..."));
            downloadPtr->DisableCancel(true);

            std::thread([self, downloadPtr, core, mode, domain, name, expectedHash, manifestId,
                         manifestVersion, manifestType, isPlugin, engineDate, placeId, subscribe,
                         soloCacheMaxMb, base, target, local]() {
                auto fail = [self, downloadPtr](const QString &message) {
                    QTimer::singleShot(0, qApp, [self, downloadPtr, message]() {
                        if (downloadPtr)
                            downloadPtr->close();
                        QMessageBox::critical(nullptr, "Workshop", message);
                    });
                };

                std::error_code ec;
                std::filesystem::create_directories(target.parent_path(), ec);

                std::optional<SoloSource> reuse;
                if (!subscribe) {
                    auto source = std::make_shared<std::promise<std::optional<SoloSource>>>();
                    auto result = source->get_future();
                    core->RunOnEventLoop([core, placeId, source]() {
                        source->set_value(MountedSoloSource(core->GetEmuDbManager(), placeId));
                    });
                    reuse = result.get();
                    if (reuse && reuse->path.empty())
                        return fail("The mounted game has pending changes or cannot be verified. Save and close it before playing solo.");
                    if (reuse && Sha256File(reuse->path, nullptr) != expectedHash)
                        return fail("A different copy of this game is mounted. Unmount it before playing the Workshop version.");
                }

                bool haveFile = reuse.has_value();
                if (!haveFile && std::filesystem::is_regular_file(target, ec)) {
                    QString hashError;
                    haveFile = Sha256File(target, &hashError) == expectedHash;
                }

                if (!haveFile) {
                    std::filesystem::path partial = target;
                    partial += ".part";
                    std::ofstream output(partial, std::ios::binary | std::ios::trunc);
                    if (!output) {
                        fail("Could not open the download file for writing.");
                        return;
                    }

                    const std::string downloadUrl = base.toStdString() + "/v1/workshop/download?id=" +
                        std::to_string(manifestId);
                    QPointer<LoadingDialog> progressDialog = downloadPtr;
                    cpr::Response response = cpr::Download(output, cpr::Url{downloadUrl},
                        cpr::ConnectTimeout{std::chrono::seconds(5)}, cpr::VerifySsl{!local}, cpr::Redirect{false},
                        cpr::ProgressCallback([progressDialog](cpr::cpr_pf_arg_t total,
                                                              cpr::cpr_pf_arg_t now,
                                                              cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t,
                                                              intptr_t) -> bool {
                            if (total > 0) {
                                const double fraction = static_cast<double>(now) / static_cast<double>(total);
                                QTimer::singleShot(0, qApp, [progressDialog, fraction]() {
                                    if (progressDialog)
                                        progressDialog->SetProgress(fraction);
                                });
                            }
                            return true;
                        }));
                    output.close();

                    if (response.error.code != cpr::ErrorCode::OK || response.status_code != 200) {
                        std::filesystem::remove(partial, ec);
                        fail("The download failed" + (response.status_code != 200
                            ? QString(" (HTTP %1).").arg(response.status_code) : QString(".")));
                        return;
                    }

                    QString hashError;
                    const QString digest = Sha256File(partial, &hashError);
                    if (!hashError.isEmpty()) {
                        std::filesystem::remove(partial, ec);
                        fail(hashError);
                        return;
                    }
                    if (digest != expectedHash) {
                        std::filesystem::remove(partial, ec);
                        fail("The downloaded file does not match the checksum the master signed.");
                        return;
                    }

                    std::filesystem::remove(target, ec);
                    ec.clear();
                    std::filesystem::rename(partial, target, ec);
                    if (ec) {
                        std::filesystem::remove(partial, ec);
                        fail("Could not move the download into place.");
                        return;
                    }
                }

                if (!subscribe && !reuse) {
                    PruneSoloCache(target.parent_path(), soloCacheMaxMb * 1024 * 1024, target);
                }

                QTimer::singleShot(0, qApp, [self, downloadPtr, core, mode, domain, name, expectedHash,
                                             manifestId, manifestVersion, manifestType, isPlugin, engineDate,
                                             placeId, subscribe, target, reuse]() {
                    if (!self) {
                        if (downloadPtr)
                            downloadPtr->close();
                        return;
                    }

                    if (subscribe) {
                        if (!isPlugin) {
                            core->RunOnEventLoop([core, target]() {
                                EmuDbManager *manager = core->GetEmuDbManager();
                                if (manager == nullptr || manager->GetDbFromFilePath(target) != nullptr)
                                    return;
                                const unsigned int priority = static_cast<unsigned int>(
                                    manager->GetMountedDatabases().size());
                                if (manager->MountOwned(target, priority, EmuDbManager::MountInfo {},
                                        SqlDb::OpenMode::ReadWrite) == SqlDb::FailReason::None) {
                                    manager->SaveMountsToRegistry();
                                }
                            });
                        }
                        RecordWorkshopSubscription(core,
                            domain.toStdString(), manifestId, name.toStdString(),
                            manifestType, manifestVersion, expectedHash.toStdString(),
                            target.filename().string(), engineDate);
                        if (downloadPtr)
                            downloadPtr->close();
                        QMessageBox::information(nullptr, "Workshop",
                            isPlugin
                                ? ("\"" + name + "\" was downloaded and verified into your plugins folder.")
                                : ("\"" + name + "\" was downloaded, verified and mounted."));
                        return;
                    }

                    if (downloadPtr)
                        downloadPtr->SetText("Starting a local server...");

                    uint16_t httpsPort = 53640;
                    if (Registry *registry = core->GetRegistry()) {
                        if (auto configured = registry->GetKeyValue<uint16_t>("emu.https_port"))
                            httpsPort = *configured;
                    }

                    auto promise = std::make_shared<std::promise<std::string>>();
                    auto future = promise->get_future();
                    core->RunOnEventLoop([core, target, placeId, engineDate, promise, reuse]() {
                        EmuDbManager *manager = core->GetEmuDbManager();
                        ServerEmulator *emulator = core->GetServerEmulator();
                        if (!manager || !emulator || manager->GetMountedDatabases().empty()) {
                            promise->set_value("The local emulator needs a mounted master database.");
                            return;
                        }
                        if (MountedSoloSource(manager, placeId) != reuse) {
                            promise->set_value("The mounted game changed during verification. Try again.");
                            return;
                        }
                        const bool mount = !reuse && !manager->GetDbFromFilePath(target);
                        if (mount && manager->MountOwned(target, static_cast<unsigned int>(manager->GetMountedDatabases().size()),
                                EmuDbManager::MountInfo{"__workshop_solo__", "", true},
                                SqlDb::OpenMode::ReadOnly) != SqlDb::FailReason::None) {
                            promise->set_value("Could not mount the downloaded game.");
                            return;
                        }
                        auto *database = manager->GetDbFromFilePath(reuse ? reuse->path : target);
                        std::string launchError;
                        bool started = false;
                        if (!database || manager->GetFirstDbWhereItemExists(ItemType::Asset, placeId) != database)
                            launchError = "The Workshop database does not provide the starting place.";
                        else
                            started = emulator->EnsureGameServer(placeId, &launchError,
                                emulator->ChooseEraForPlace(placeId, engineDate.value_or(0)), true);
                        if (mount && database) {
                            if (started)
                                WatchSoloMount(core, database, placeId);
                            else if (manager->Unmount(database))
                                delete database;
                        }
                        promise->set_value(started ? std::string{} :
                            (launchError.empty() ? "The emulator could not start the game." : launchError));
                    });

                    QPointer<Application> app(self);
                    std::thread([app, downloadPtr, core, future = std::move(future), httpsPort, placeId]() mutable {
                        std::string error;
                        try {
                            error = future.get();
                        } catch (const std::future_error &) {
                            error = "The emulator stopped responding.";
                        }
                        if (!error.empty()) {
                            QTimer::singleShot(0, qApp, [app, downloadPtr, error]() {
                                if (downloadPtr)
                                    downloadPtr->close();
                                if (app)
                                    QMessageBox::critical(nullptr, "Play Solo",
                                        "Could not start a local server: " + QString::fromStdString(error));
                            });
                            return;
                        }

                        ServerEmulator *emulator = core->GetServerEmulator();
                        std::optional<uint16_t> gamePort;
                        int running = 0;
                        for (int attempt = 0; attempt < 120 && !gamePort.has_value(); ++attempt) {
                            if (emulator != nullptr) {
                                for (const RunningInstance &server : emulator->GetRunningGameServers()) {
                                    if (server.PlaceId == placeId && server.Port.has_value() && *server.Port != 0) {
                                        running = ParseEraVersion(server.Version);
                                        gamePort = server.Port;
                                        break;
                                    }
                                }
                            }
                            if (!gamePort.has_value())
                                std::this_thread::sleep_for(std::chrono::seconds(1));
                        }

                        QTimer::singleShot(0, qApp, [app, downloadPtr, httpsPort, placeId, gamePort, running]() {
                            if (downloadPtr)
                                downloadPtr->close();
                            if (!app)
                                return;
                            if (!gamePort.has_value()) {
                                QMessageBox::critical(nullptr, "Play Solo",
                                    "The local game server did not finish starting. Try again.");
                                return;
                            }
                            const auto port = app->GetCore()->GetRegistry()->GetKeyValue<uint16_t>("emu.http_port").value_or(8080);
                            const QUrl page(QString("http://127.0.0.1:%1/play/wasm").arg(port));
                            if (UseWorkshopBrowser(app->GetCore(), running, page, placeId))
                                return;
                            // The offline player ID is not an authenticated emulator account.
                            app->ConnectToServer("127.0.0.1", httpsPort, JoinTarget{placeId, gamePort});
                        });
                    }).detach();
                });
            }).detach();
        });
    }).detach();
}

void Application::JoinPlace(const std::string &ip, uint16_t port, const std::string &sessionToken, int64_t placeId,
                            std::optional<uint16_t> serverPort, const QString &attribution) {
    auto *dialog = new LoadingDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setModal(false);
    QString message = QString("Joining place %1 on %2...").arg(QString::number(placeId), QString::fromStdString(ip));
    if (!attribution.isEmpty())
        message = attribution + "\n" + message;
    dialog->SetText(message);
    dialog->show();
    auto cancelled = std::make_shared<bool>(false);
    QPointer<LoadingDialog> dialogPtr(dialog);
    connect(dialog, &QWidget::destroyed, [cancelled]() { *cancelled = true; });

    QPointer<Application> self(this);
    mCore->PrepareJoin(ip, port, placeId, sessionToken, [self, dialogPtr, cancelled](std::string error, std::optional<EngineStartParameters> params) {
        QTimer::singleShot(0, qApp, [self, dialogPtr, cancelled, error, params]() {
            if (*cancelled || !self)
                return;
            if (dialogPtr)
                dialogPtr->close();
            if (!params) {
                QMessageBox::critical(nullptr, "Can't Join", QString::fromStdString(error));
                return;
            }
            self->LaunchEngine(*params);
        });
    }, serverPort);
}

void Application::DoConnect(const std::string &ip, uint16_t port, const std::string &sessionToken,
                            std::optional<JoinTarget> join) {
    if (join) {
        JoinPlace(ip, port, sessionToken, join->placeId, join->serverPort);
        return;
    }
    auto *dialog = new LoadingDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setModal(false);
    dialog->SetText(QString("Searching for running game servers at %1:%2...").arg(QString::fromStdString(ip), QString::number(port)));
    dialog->show();

    auto cancelled = std::make_shared<bool>(false);
    QPointer<LoadingDialog> dialogPtr(dialog);

    connect(dialog, &QWidget::destroyed, [cancelled]() {
        *cancelled = true;
    });

    mCore->ConnectToServerEmulator(ip, port, [this, dialogPtr, cancelled](ServerEmulatorConnectFailReason failReason, std::vector<EngineStartParameters> availableServers) mutable {
        QTimer::singleShot(0, qApp, [this, dialogPtr, cancelled, failReason, availableServers]() mutable {
            if (*cancelled || !dialogPtr) return;

            if (failReason != ServerEmulatorConnectFailReason::None) {
                QString reasonMsg;
                switch (failReason) {
                default: reasonMsg = "The reason is unknown."; break;
                case ServerEmulatorConnectFailReason::TimedOut:
                    reasonMsg = "The connection timed out."; break;
                case ServerEmulatorConnectFailReason::EndpointNotFound:
                    reasonMsg = "The endpoint /emu/v1/running-game-servers could not be found."; break;
                case ServerEmulatorConnectFailReason::JsonFailed:
                    reasonMsg = "Failed to parse JSON."; break;
                }
                QMessageBox::critical(dialogPtr, "Cannot Connect",
                    QString("Failed to connect to server emulator.\n%1").arg(reasonMsg));
                dialogPtr->close();
                return;
            }
            if (availableServers.empty()) {
                QMessageBox::critical(dialogPtr, "No Running Game Servers",
                    "The server emulator has no running game servers.");
                dialogPtr->close();
                return;
            }
            if (availableServers.size() > 1) {
                QMessageBox::warning(dialogPtr, "Not Implemented Yet",
                    "The server emulator currently has more than one game server running at a time. Right now there is no implemented behavior for picking from a selection of game servers, so you'll just be joining the first one on the list.");
            }
            dialogPtr->close();
            LaunchEngine(availableServers.at(0));
        });
    }, sessionToken);
}

void Application::ShowSystemNotification(const QString &title, const QString &message) {
    if (mTrayIcon != nullptr && QSystemTrayIcon::supportsMessages())
        mTrayIcon->showMessage(title, message, QSystemTrayIcon::Information, 8000);
}

std::string Application::GetRegistryString(const std::string &key, const std::string &fallback) {
    Registry *reg = mCore != nullptr ? mCore->GetRegistry() : nullptr;
    return reg != nullptr ? reg->GetKeyValue<std::string>(key).value_or(fallback) : fallback;
}

void Application::RequestColorScheme(Qt::ColorScheme requested) {
    if (mRequestedColorScheme == requested)
        return;
    mRequestedColorScheme = requested;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    styleHints()->setColorScheme(requested);
#endif
}

Qt::ColorScheme Application::ResolveColorScheme(const DeclaredStyle *style) {
    const std::string preference = GetRegistryString("gui.color_scheme", "dark");
    const bool supportsDark = style == nullptr || style->SupportsDark();
    const bool supportsLight = style == nullptr || style->SupportsLight();
    if (preference == "system" && supportsDark && supportsLight) {
        RequestColorScheme(Qt::ColorScheme::Unknown);
        return styleHints()->colorScheme() == Qt::ColorScheme::Light ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark;
    }
    const Qt::ColorScheme scheme = (preference == "light" && supportsLight) || !supportsDark
        ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark;
    RequestColorScheme(scheme);
    return scheme;
}

static std::optional<DeclaredStyle> FindPluginStyle(Core *core, const std::string &qualifiedId) {
    for (DeclaredStyle &style : core->GetPluginManager()->GetDeclaredStyles()) {
        if (style.GetQualifiedId() == qualifiedId)
            return std::move(style);
    }
    return std::nullopt;
}

template <class Style, class Theme>
static QStyle *BuildStyle(Core *core, const std::optional<DeclaredStyle> &pluginStyle, Qt::ColorScheme scheme) {
    Theme theme = Theme::ForScheme(scheme);
    if (pluginStyle) {
        std::vector<std::string> warnings;
        if (std::optional<Theme> built = Theme::FromPluginStyle(*pluginStyle, scheme, warnings))
            theme = *built;
        for (const std::string &warning : warnings)
            core->Out("Style", "[{}] {}", pluginStyle->GetQualifiedId(), warning);
    }
    return new Style(theme);
}

void Application::ApplyStyle() {
#if USE_CUSTOM_STYLE
    const std::string themeId = GetRegistryString("gui.theme", FluentTheme::kBaseName);
    if (themeId == kNativeThemeName || themeId == kFusionThemeName) {
        const bool isNative = themeId == kNativeThemeName;
        const Qt::ColorScheme scheme = ResolveColorScheme(nullptr);
        const std::string key = std::format("{}:{}", themeId,
                                            scheme == Qt::ColorScheme::Light ? "light" : "dark");
        if (key == mAppliedStyleKey)
            return;

        mAppliedStyleKey = key;
        const QString targetStyleName = isNative ? mNativeStyleName : QStringLiteral("Fusion");
        const bool isCustomStyle = dynamic_cast<FluentStyle*>(style()) != nullptr ||
                                   dynamic_cast<DarculaStyle*>(style()) != nullptr;
        const bool styleNameMatches = style() != nullptr &&
                                      (targetStyleName.isEmpty() ||
                                       style()->name().compare(targetStyleName, Qt::CaseInsensitive) == 0);
        if (isCustomStyle || !styleNameMatches) {
            if (QStyle *nextStyle = QStyleFactory::create(targetStyleName))
                QApplication::setStyle(nextStyle);
        }
        return;
    }

    std::optional<DeclaredStyle> pluginStyle;
    if (themeId != FluentTheme::kBaseName && themeId != DarculaTheme::kBaseName) {
        pluginStyle = FindPluginStyle(mCore, themeId);
        if (!pluginStyle) {
            mCore->Out("Style", "No mounted plugin offers style \"{}\", so the default style is used", themeId);
        } else if (pluginStyle->Base != FluentTheme::kBaseName && pluginStyle->Base != DarculaTheme::kBaseName) {
            mCore->Out("Style", "Style \"{}\" is based on \"{}\", which is not a base style, so the default style is used",
                       themeId, pluginStyle->Base);
            pluginStyle.reset();
        }
    }

    const bool usesDarcula = pluginStyle ? pluginStyle->Base == DarculaTheme::kBaseName : themeId == DarculaTheme::kBaseName;
    const Qt::ColorScheme scheme = ResolveColorScheme(pluginStyle ? &*pluginStyle : nullptr);
    const std::string key = std::format("{}:{}", pluginStyle ? themeId : usesDarcula ? DarculaTheme::kBaseName : FluentTheme::kBaseName,
                                        scheme == Qt::ColorScheme::Light ? "light" : "dark");
    const bool currentStyleMatches = usesDarcula ? dynamic_cast<DarculaStyle*>(style()) != nullptr
                                                 : dynamic_cast<FluentStyle*>(style()) != nullptr;
    if (key == mAppliedStyleKey && currentStyleMatches)
        return;

    mAppliedStyleKey = key;
    QApplication::setStyle(usesDarcula ? BuildStyle<DarculaStyle, DarculaTheme>(mCore, pluginStyle, scheme)
                                       : BuildStyle<FluentStyle, FluentTheme>(mCore, pluginStyle, scheme));
#else
    #if defined(Q_OS_WIN32)
        QApplication::setStyle(QStyleFactory::create("windowsvista")); // set it to the vista one because the windows 11 theme is fucking disgusting
    #endif
#endif
}

int main(int argc, char **argv) {
    Q_INIT_RESOURCE(resources);
    Q_INIT_RESOURCE(shared_resources); // you must do this or else the compiler will optimize it out of the code.
    Application app(argc, argv);
    gApp = &app;
    return app.Run();
}
