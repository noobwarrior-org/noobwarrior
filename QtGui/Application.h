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
// File: Application.h
// Started by: Hattozo
// Started on: 5/18/2025
// Description:
#pragma once
#include <NoobWarrior/NoobWarrior.h>
#include "Launcher.h"

#include "LoadingDialog.h"

#include <QApplication>
#include <QPointer>
#include <QSystemTrayIcon>

#include <NoobWarrior/Net/PeerTunnel.h>
#include <NoobWarrior/Net/LanDiscovery.h>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class QLocalServer;
class QUrl;

namespace NoobWarrior { class ServerStatusWindow; }

namespace NoobWarrior {
class Application : public QApplication {
public:
    enum class Theme {
        System,
        Darcula
    };

    static constexpr const char *kNativeThemeName = "native";
    static constexpr const char *kFusionThemeName = "fusion";

    Application(int &argc, char **argv);
    int Run();
    Core *GetCore();
    bool CheckConfigResponse(RegistryResponse res, const QString &errStr);

    // GUI versions for downloading engines
    void DownloadAndInstallWine(std::function<void(bool)> callback);
    void DownloadAndInstallEngine(const Engine &engine, std::function<void(std::optional<Engine>)> callback);
    void DownloadAndInstallEngine(const Engine &engine, std::function<void(bool)> callback);
    void LaunchEngine(EngineStartParameters params);
    void ConnectToServer(const std::string &ip, uint16_t port);
    // Opens a noobwarrior://join link from a website: signs in with its launch ticket, or the usual way
    // when it has none, then joins the place, starting a server for it if the emulator allows that.
    void PrepareRoom(const QString &master, const QString &visibility, HostedPlace place);
    void JoinRoom(QString master, QString code);
    LanDiscovery *GetLanDiscovery() const { return mLan.get(); }
    void HandleLaunchUrl(const QString &url);
    // noobwarrior://play, play-solo and subscribe links: verify a workshop manifest, download its
    // .nwdb, then mount it and (for play modes) start and join a local server.
    void HandleWorkshopUrl(const QUrl &link);
    void ShowSystemNotification(const QString &title, const QString &message);
    void ApplyStyle();
protected:
    // macOS quits through the Dock and Cmd+Q, which do not use the tray menu.
    bool event(QEvent *e) override;
private:
    std::unique_ptr<LanDiscovery> mLan;
    std::optional<HostedPlace> mPendingPlace;
    QString mRoomMaster, mVisibility;
    std::string GetRegistryString(const std::string &key, const std::string &fallback);
    Qt::ColorScheme ResolveColorScheme(const DeclaredStyle *style);
    void RequestColorScheme(Qt::ColorScheme requested);

    // Keep the destination with this login attempt, including across asynchronous prompts.
    struct JoinTarget {
        int64_t placeId;
        std::optional<uint16_t> serverPort;
    };
    void ConnectToServer(const std::string &ip, uint16_t port, std::optional<JoinTarget> join);
    // Connect helpers: ConnectToServer fetches the host's auth-info, PromptAndConnect shows the login
    // dialog when needed, DoConnect runs the actual connect with an optional session token.
    void PromptAndConnect(const std::string &ip, uint16_t port, bool authEnabled, bool passwordBased,
                          bool allowGuests, const QString &authType, const QString &authMasterUrl,
                          const QString &title, const QString &tagline, std::optional<JoinTarget> join);
    // Slave-mode join: mints a federated join voucher on our home master, then connects.
    void ConnectWithMaster(const std::string &ip, uint16_t port, const QString &masterUrl,
                           const QString &sessionToken, const QString &targetMasterUrl, std::optional<JoinTarget> join);
    // Master-mode join: prompts for a login on the host itself (or guest), then connects.
    void PromptMasterLogin(const std::string &ip, uint16_t port, bool passwordBased, bool allowGuests,
                           const QString &title, const QString &tagline, std::optional<JoinTarget> join);
    void DoConnect(const std::string &ip, uint16_t port, const std::string &sessionToken, std::optional<JoinTarget> join);
    void LaunchPreparedEngine(EngineStartParameters params, bool placePrepared = false);
    // Joins one place: its running server, or a Player whose join starts one on demand.
    // serverPort picks one of its servers, from a website's per-server Join button.
    void JoinPlace(const std::string &ip, uint16_t port, const std::string &sessionToken, int64_t placeId,
                   std::optional<uint16_t> serverPort = std::nullopt,
                   const QString &attribution = QString());

    // One app per data folder. Returns false when another one is already running, after handing it
    // this launch's join link (if any) to open.
    bool ClaimInstance(const QString &launchUrl);
    // Makes noobwarrior:// links open this copy of the app, for the current user only.
    void RegisterUrlScheme();
    // Opens a status window for each game server started headless, wherever it was started from.
    void WatchServerConsoles();
    // Quitting while engines it started still run asks first; they lose the emulator they depend on.
    // keepRunningLabel replaces Cancel when the last window just closed on a desktop without a
    // notification area, where staying hidden would leave nothing to click.
    void RequestQuit(const QString &keepRunningLabel = QString());
    // With engines still running, closing the last window keeps the app in the notification area.
    void OnLastWindowClosed();
    void QuitIfIdleInTray();

    Init mInit {};
    Core *mCore;
    Launcher *mLauncher;
    QSystemTrayIcon *mTrayIcon;
    QMenu *mTrayMenu;
    std::string mAppliedStyleKey;
    QString mNativeStyleName;
    Qt::ColorScheme mRequestedColorScheme { Qt::ColorScheme::Unknown };
    QLocalServer *mInstanceServer { nullptr };
    struct ActiveEngineDownload {
        QPointer<LoadingDialog> Dialog;
        std::vector<std::function<void(std::optional<Engine>)>> Waiters;
    };
    QPointer<LoadingDialog> mWineDialog;
    std::vector<std::function<void(bool)>> mWineWaiters;
    std::map<std::string, ActiveEngineDownload> mEngineDownloads;
    std::set<uint64_t> mSeenServerConsoles;
    std::set<std::pair<int64_t, time_t>> mNotifiedPreparing;
    std::vector<QPointer<ServerStatusWindow>> mServerWindows;
    bool mEndChildrenOnQuit { false };
    bool mStayingForChildren { false };
    bool mQuitConfirmed { false };
};
extern Application *gApp;
}