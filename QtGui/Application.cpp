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
#include "LoadingDialog.h"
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
#include <NoobWarrior/EmuDb/EmuDbManager.h>

#include <QApplication>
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

#include <curl/curl.h>
#include <event.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <format>
#include <memory>
#include <optional>
#include <thread>

#define USE_CUSTOM_STYLE 1

using namespace NoobWarrior;

Application *NoobWarrior::gApp = nullptr;

Application::Application(int &argc, char **argv) : QApplication(argc, argv),
    mLauncher(nullptr)
{
    mInit.ArgCount = argc;
    mInit.ArgVec = argv;
    mInit.Portable = QDir(applicationDirPath()).exists("NW_PORTABLE");
    mInit.InstallDataRelativePath = "";
}

int Application::Run() {
    int ret = 1;

    mCore = new Core(mInit);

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
    /* TODO: Comment this out when we get a way to detect how many roblox processes are owned by noobWarrior.
    mTrayMenu->addSeparator();
        QAction* robloxProcessesAction = mTrayMenu->addAction("0 Running Roblox Processes");
        robloxProcessesAction->setDisabled(true);
    */
    mTrayMenu->addSeparator();
        QAction* openLauncherAction = mTrayMenu->addAction(QIcon(":/images/silk/application_view_list.png"), "Open Launcher", [this]() {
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
        mTrayMenu->addAction(QIcon(":/images/silk/cross.png"), "Quit", [this]() {
            RequestQuit();
        });
    mTrayIcon = new QSystemTrayIcon(this);
    mTrayIcon->setToolTip("noobWarrior");
    mTrayIcon->setContextMenu(mTrayMenu);

    connect(mTrayIcon, &QSystemTrayIcon::activated, [this, rbxAcc, openLauncherAction](QSystemTrayIcon::ActivationReason reason) {
#if !defined(Q_OS_MACOS)
        if (reason == QSystemTrayIcon::Trigger) {
            openLauncherAction->trigger();
        } else if (reason == QSystemTrayIcon::Context) {
#endif
            rbxAcc->setText(mCore->GetRbxKeychain()->IsLoggedIn() ?
                QString("Roblox Account: ") + QString::fromStdString(mCore->GetRbxKeychain()->GetActiveAccount()->Name) :
                "Not logged into Roblox"
            );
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
    mCore->Out("Application", "Installing client {}", client.Version);
    auto *dialog = new LoadingDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setModal(false);

    connect(dialog, &QWidget::destroyed, []() {
    });

    dialog->show();

    QPointer<LoadingDialog> dialogPtr(dialog);

    mCore->DownloadAndInstallEngine(client, []() {
        
    });
}

void Application::LaunchEngine(EngineStartParameters params) {
    // Disabled the ability for the launcher to auto-download clients because we don't want a cease and desist in the mail 5 months from now
    /*
    std::function callback = [this, params](bool success) {
        if (!success) return;

        auto *dialog = new LoadingDialog(nullptr);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setModal(false);
        dialog->SetText(QString("Loading Roblox %1 %2...").arg(QString::fromUtf8(EngineSideAsString(params.Engine.Side)), QString::fromStdString(params.Engine.Version)));
        dialog->DisableCancel(true);
        dialog->show();

        QPointer<LoadingDialog> dialogPtr(dialog);
        const QString startingText = QString("Loading Roblox %1 %2...").arg(
            QString::fromUtf8(EngineSideAsString(params.Engine.Side)),
            QString::fromStdString(params.Engine.Version));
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
    };

    if (!mCore->IsEngineInManifest(params.Engine)) {
        mCore->Out("LaunchEngine", "Engine not in manifest!");
        DownloadAndInstallEngine(params.Engine, callback);
    } else callback(true);
    */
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
    std::thread([dialogPtr, cancelled, self, ip, port, url]() {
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
        QTimer::singleShot(0, qApp, [dialogPtr, cancelled, self, ip, port, authEnabled, passwordBased, allowGuests, authType, authMasterUrl, title, tagline]() {
            if (*cancelled || !self) return;
            self->PromptAndConnect(ip, port, authEnabled, passwordBased, allowGuests,
                                   QString::fromStdString(authType), QString::fromStdString(authMasterUrl),
                                   QString::fromStdString(title), QString::fromStdString(tagline));
            if (dialogPtr)
                dialogPtr->close();
        });
    }).detach();
}

void Application::PromptAndConnect(const std::string &ip, uint16_t port, bool authEnabled,
                                   bool passwordBased, bool allowGuests, const QString &authType,
                                   const QString &authMasterUrl, const QString &title,
                                   const QString &tagline) {
    if (!authEnabled) {
        DoConnect(ip, port, "");
        return;
    }

    // Slave mode: identity comes from a master server. Reuse the active master account if we have one,
    // otherwise prompt the player to sign in to their master (or play as guest).
    if (authType == "slave") {
        if (Account *active = mCore->GetMasterKeychain()->GetActiveAccount();
            active != nullptr && !active->Token.empty() && !active->Url.empty()) {
            ConnectWithMaster(ip, port, QString::fromStdString(active->Url),
                              QString::fromStdString(active->Token), authMasterUrl);
            return;
        }

        MasterLoginDialog dlg(nullptr, title, tagline, authMasterUrl, allowGuests);
        if (dlg.exec() != QDialog::Accepted)
            return; // cancelled
        if (dlg.SelectedMode() == MasterLoginDialog::Mode::Guest) {
            DoConnect(ip, port, "");
            return;
        }

        Core* core = mCore;
        QPointer<Application> self(this);
        std::string masterUrl = dlg.MasterUrl().toStdString();
        std::string username = dlg.Username().toStdString();
        std::string password = dlg.Password().toStdString();
        std::string target = authMasterUrl.toStdString();
        std::thread([self, core, ip, port, masterUrl, username, password, target]() {
            bool ok = core->LoginToMaster(masterUrl, username, password);
            // LoginToMaster stores the fresh session on the now-active master account.
            Account *acc = ok ? core->GetMasterKeychain()->GetActiveAccount() : nullptr;
            std::string token = acc != nullptr ? acc->Token : "";
            QTimer::singleShot(0, qApp, [self, ip, port, masterUrl, token, target]() {
                if (!self) return;
                if (token.empty()) {
                    QMessageBox::critical(nullptr, "Sign in failed", "Your master server rejected those credentials.");
                    return;
                }
                self->ConnectWithMaster(ip, port, QString::fromStdString(masterUrl), QString::fromStdString(token),
                                        QString::fromStdString(target));
            });
        }).detach();
        return;
    }

    // Master mode: reuse a cached login for this host if it's still valid, else prompt.
    std::string cachedToken = mCore->GetCachedRemoteHostToken(ip, port);
    if (!cachedToken.empty()) {
        Core* core = mCore;
        QPointer<Application> self(this);
        std::thread([self, core, ip, port, cachedToken, passwordBased, allowGuests, title, tagline]() {
            bool valid = core->ValidateRemoteHostSession(ip, port, cachedToken);
            if (!valid)
                core->ForgetRemoteHostLogin(ip, port); // stale: drop it so we don't loop on a dead token
            QTimer::singleShot(0, qApp, [self, ip, port, valid, cachedToken, passwordBased, allowGuests, title, tagline]() {
                if (!self) return;
                if (valid)
                    self->DoConnect(ip, port, cachedToken);
                else
                    self->PromptMasterLogin(ip, port, passwordBased, allowGuests, title, tagline);
            });
        }).detach();
        return;
    }
    PromptMasterLogin(ip, port, passwordBased, allowGuests, title, tagline);
}

void Application::PromptMasterLogin(const std::string &ip, uint16_t port, bool passwordBased,
                                    bool allowGuests, const QString &title, const QString &tagline) {
    // Log in directly against the host (master mode). On success LoginToRemoteHost caches the session.
    ServerLoginDialog dlg(nullptr, title, tagline, passwordBased, allowGuests);
    if (dlg.exec() != QDialog::Accepted)
        return; // cancelled
    if (dlg.SelectedMode() == ServerLoginDialog::Mode::Guest) {
        DoConnect(ip, port, "");
        return;
    }

    Core* core = mCore;
    QPointer<Application> self(this);
    std::string username = dlg.Username().toStdString();
    std::string password = dlg.Password().toStdString();
    std::thread([self, core, ip, port, username, password]() {
        std::optional<std::string> token = core->LoginToRemoteHost(ip, port, username, password);
        QTimer::singleShot(0, qApp, [self, ip, port, token]() {
            if (!self) return;
            if (!token) {
                QMessageBox::critical(nullptr, "Login Failed", "The server rejected those credentials.");
                return;
            }
            self->DoConnect(ip, port, *token);
        });
    }).detach();
}

void Application::ConnectWithMaster(const std::string &ip, uint16_t port, const QString &masterUrl,
                                    const QString &sessionToken, const QString &targetMasterUrl) {
    Core* core = mCore;
    QPointer<Application> self(this);
    std::string master = masterUrl.toStdString();
    std::string token = sessionToken.toStdString();
    std::string target = targetMasterUrl.toStdString();
    std::thread([self, core, ip, port, master, token, target]() {
        std::string error;
        std::optional<std::string> voucher = core->MintJoinVoucher(master, token, target, &error);
        QTimer::singleShot(0, qApp, [self, ip, port, voucher, error]() {
            if (!self) return;
            if (!voucher) {
                QMessageBox::critical(nullptr, "Join failed",
                    QString("Could not obtain a join voucher:\n\n%1").arg(QString::fromStdString(error)));
                return;
            }
            self->DoConnect(ip, port, *voucher);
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

void Application::HandleLaunchUrl(const QString &url) {
    const QUrl link(url);
    const QUrlQuery query(link);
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
        mJoinPlaceId = placeId;
        mJoinServerPort = serverPort;
        ConnectToServer(ip, static_cast<uint16_t>(port));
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

void Application::JoinPlace(const std::string &ip, uint16_t port, const std::string &sessionToken, int64_t placeId,
                            std::optional<uint16_t> serverPort) {
    auto *dialog = new LoadingDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setModal(false);
    dialog->SetText(QString("Joining place %1 on %2...").arg(QString::number(placeId), QString::fromStdString(ip)));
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

void Application::DoConnect(const std::string &ip, uint16_t port, const std::string &sessionToken) {
    if (mJoinPlaceId) {
        const int64_t placeId = *mJoinPlaceId;
        const std::optional<uint16_t> serverPort = mJoinServerPort;
        mJoinPlaceId.reset();
        mJoinServerPort.reset();
        JoinPlace(ip, port, sessionToken, placeId, serverPort);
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
