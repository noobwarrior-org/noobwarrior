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
// File: OnlineWindow.cpp
// Started by: Hattozo
// Started on: 11/6/2025
// Description: Window that contains features that the master server can present
#include "OnlineWindow.h"
#include "../Style/FluentIcon.h"
#include "DirectConnectDialog.h"
#include "ServerHistory.h"
#include "MasterHttp.h"
#include "../Application.h"
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPushButton>
#include <QTimer>
#include <QUrl>

#include <QAction>
#include <QLabel>
#include <QMenuBar>
#include <QStatusBar>
#include <QVBoxLayout>

using namespace NoobWarrior;

OnlineWindow::OnlineWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle("Online");
    InitWidgets();
}

void OnlineWindow::InitWidgets() {
    QMenu *viewMenu = menuBar()->addMenu("View");

    mToolBar = new QToolBar("Standard", this);
    mToolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    addToolBar(mToolBar);

    QAction *directConnect = mToolBar->addAction(FluentIcon("plug_connected"), "Direct Connect");
    connect(directConnect, &QAction::triggered, this, [this]() {
        DirectConnectDialog dialog(this, mCurrentMaster);
        dialog.exec();
    });

    QAction *addMaster = mToolBar->addAction(FluentIcon("globe_add"), "Add Master Server");
    mRefreshAction = mToolBar->addAction(FluentIcon("arrow_clockwise"), "Refresh");
    connect(mRefreshAction, &QAction::triggered, this, &OnlineWindow::RefreshCurrentPage);

    // Central area: one page per sidebar node kind, all pointed at the selected master.
    mPages = new QStackedWidget(this);

    mServerList = new ServerListWidget(mPages);
    mGamesPage = new GamesPage(mPages);
    mProfilePage = new ProfilePage(mPages);
    mWorkshopPage = new WorkshopPage(mPages);

    mPlaceholderPage = new QWidget(mPages);
    auto *placeholderLayout = new QVBoxLayout(mPlaceholderPage);
    mPlaceholderLabel = new QLabel(mPlaceholderPage);
    mPlaceholderLabel->setAlignment(Qt::AlignCenter);
    mPlaceholderLabel->setWordWrap(true);
    placeholderLayout->addWidget(mPlaceholderLabel);

    mPages->addWidget(mServerList);
    mPages->addWidget(mGamesPage);
    mPages->addWidget(mProfilePage);
    mPages->addWidget(mWorkshopPage);
    mPages->addWidget(mPlaceholderPage);
    mDirectory = new QTreeWidget(mPages);
    mDirectory->setRootIsDecorated(false);
    mDirectory->setHeaderLabels({"Name", "Status or address", "Join", "Favorites"});
    mDirectory->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    mDirectory->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    mPages->addWidget(mDirectory);
    auto *refresh = new QTimer(this);
    connect(refresh, &QTimer::timeout, this, [this] {
        if (isVisible() && (mCurrentKind == OnlineNodeKind::Friends || mCurrentKind == OnlineNodeKind::Lan))
            RefreshDirectory();
    });
    refresh->start(5000);
    setCentralWidget(mPages);

    mSidebar = new OnlineSidebar(this);
    mSidebar->setAllowedAreas(Qt::AllDockWidgetAreas);
    addDockWidget(Qt::LeftDockWidgetArea, mSidebar);
    connect(addMaster, &QAction::triggered, mSidebar, &OnlineSidebar::PromptAddMaster);

    mServerInformationSidebar = new ServerInformationSidebar(this);
    mServerInformationSidebar->setAllowedAreas(Qt::AllDockWidgetAreas);
    addDockWidget(Qt::RightDockWidgetArea, mServerInformationSidebar);

    viewMenu->addAction(mSidebar->toggleViewAction());
    viewMenu->addAction(mServerInformationSidebar->toggleViewAction());

    connect(mSidebar, &OnlineSidebar::NodeSelected, this, &OnlineWindow::ShowNode);
    connect(mSidebar, &OnlineSidebar::MastersChanged, this, [this]() {
        // A sign-in or sign-out changes what every page is allowed to show.
        mProfilePage->Reload();
        mWorkshopPage->Reload();
    });

    connect(mServerList, &ServerListWidget::ServerSelected,
            mServerInformationSidebar, &ServerInformationSidebar::ShowServer);
    connect(mServerList, &ServerListWidget::SelectionCleared,
            mServerInformationSidebar, &ServerInformationSidebar::Clear);
    connect(mServerList, &ServerListWidget::StatusChanged, this,
            [this](const QString &status) { statusBar()->showMessage(status); });
    connect(mProfilePage, &ProfilePage::StatusChanged, this,
            [this](const QString &status) { statusBar()->showMessage(status); });
    connect(mGamesPage, &GamesPage::StatusChanged, this,
            [this](const QString &status) { statusBar()->showMessage(status); });
    connect(mWorkshopPage, &WorkshopPage::StatusChanged, this,
            [this](const QString &status) { statusBar()->showMessage(status); });
    connect(mProfilePage, &ProfilePage::SessionChanged, this, [this]() {
        // Signing in changes what the workshop offers (My Submissions, commenting, uploading).
        mWorkshopPage->Reload();
    });

    // Opening a host's profile borrows the Profile page in read-only mode rather than adding a
    // second, near-identical page. Back returns to the server list we came from.
    connect(mServerList, &ServerListWidget::HostProfileRequested, this, [this](const QString &identity) {
        mProfilePage->SetMaster(mCurrentMaster);
        mProfilePage->ViewIdentity(identity);
        mPages->setCurrentWidget(mProfilePage);
        mServerInformationSidebar->setVisible(false);
    });
    connect(mProfilePage, &ProfilePage::BackRequested, this, [this]() {
        ShowNode(OnlineNodeKind::Servers, mCurrentMaster);
    });

    statusBar();
    ShowNode(OnlineNodeKind::None, QString());
    resize(1100, 720);
}

void OnlineWindow::ShowNode(OnlineNodeKind kind, const QString &masterUrl) {
    mCurrentKind = kind;
    mCurrentMaster = masterUrl;

    // The server info dock only ever describes a row of the server list.
    mServerInformationSidebar->setVisible(kind == OnlineNodeKind::Servers);

    switch (kind) {
    case OnlineNodeKind::Servers:
        mServerList->SetMaster(masterUrl);
        mPages->setCurrentWidget(mServerList);
        break;
    case OnlineNodeKind::Games:
        mGamesPage->SetMaster(masterUrl);
        mPages->setCurrentWidget(mGamesPage);
        break;
    case OnlineNodeKind::Profile:
        mProfilePage->SetMaster(masterUrl);
        mProfilePage->ViewSelf();
        mPages->setCurrentWidget(mProfilePage);
        break;
    case OnlineNodeKind::Workshop:
        mWorkshopPage->SetMaster(masterUrl);
        mPages->setCurrentWidget(mWorkshopPage);
        break;
    case OnlineNodeKind::Friends:
    case OnlineNodeKind::Lan:
    case OnlineNodeKind::Favorites:
    case OnlineNodeKind::Recents:
        mDirectory->clear();
        mPages->setCurrentWidget(mDirectory);
        RefreshDirectory();
        break;
    default:
        mPlaceholderLabel->setText("Add a master server from the toolbar or by right-clicking the\n"
                                   "sidebar, then pick Servers, Games, Profile or Workshop under it.");
        mPages->setCurrentWidget(mPlaceholderPage);
        break;
    }

    mRefreshAction->setEnabled(kind != OnlineNodeKind::None);
}

void OnlineWindow::RefreshCurrentPage() {
    if (mPages->currentWidget() == mDirectory)
        return RefreshDirectory();
    switch (mCurrentKind) {
    case OnlineNodeKind::Servers:
        mServerList->Refresh();
        break;
    case OnlineNodeKind::Games:
        mGamesPage->Reload();
        break;
    case OnlineNodeKind::Profile:
        mProfilePage->Reload();
        break;
    case OnlineNodeKind::Workshop:
        mWorkshopPage->Reload();
        break;
    default:
        break;
    }
}

void OnlineWindow::AddServer(const QString &name, const QString &detail, const QString &target,
                             bool allowFavorite) {
    auto *row = new QTreeWidgetItem(mDirectory, {name, detail});
    if (target.isEmpty())
        return;
    auto *join = new QPushButton("Join");
    mDirectory->setItemWidget(row, 2, join);
    connect(join, &QPushButton::clicked, this, [target] { ServerHistory::Join(target); });
    if (!allowFavorite)
        return;
    auto *favorite = new QPushButton(ServerHistory::Favorite(target) ? "Remove" : "Add");
    mDirectory->setItemWidget(row, 3, favorite);
    connect(favorite, &QPushButton::clicked, this, [this, name, target] {
        ServerHistory::Toggle(target, name);
        RefreshDirectory();
    });
}

void OnlineWindow::RefreshDirectory() {
    if (mCurrentKind == OnlineNodeKind::Friends) {
        if (mLoadingFriends)
            return;
        mLoadingFriends = true;
        MasterHttp::Get(this, mCurrentMaster, "/v1/friends", [this, master = mCurrentMaster](const MasterResponse &response) {
            mLoadingFriends = false;
            if (mCurrentKind != OnlineNodeKind::Friends || master != mCurrentMaster)
                return;
            mDirectory->clear();
            if (!response.Ok) {
                statusBar()->showMessage(response.Status == 401 ? "Sign in to see friends." : "Could not load friends.");
                return;
            }
            auto list = QJsonDocument::fromJson(QByteArray::fromStdString(response.Body)).object()["Friends"].toArray();
            for (auto item : list) {
                auto person = item.toObject();
                auto presence = person["Presence"].toObject();
                auto game = presence["Game"].toObject();
                auto room = game["RoomId"].toString();
                QString target;
                if (!room.isEmpty()) {
                    QString origin = person["Remote"].toBool() ? game["MasterUrl"].toString() : master;
                    if (!origin.isEmpty())
                        target = ServerHistory::Link(origin, room);
                } else if (!game["EmulatorIp"].toString().isEmpty() && game["EmulatorPort"].toInt() > 0) {
                    target = game["EmulatorIp"].toString() + ":" + QString::number(game["EmulatorPort"].toInt());
                }
                const QString status = presence["Type"].toInt() == 2 ? "In game · " + game["Name"].toString()
                                     : presence["Type"].toInt() == 1 ? "Online" : "Offline";
                // Ephemeral tunnel rooms expire when the host closes the game, so don't offer Favoriting them.
                const bool canFavorite = !target.startsWith("noobwarrior://join?");
                AddServer(person["Identity"].toString(), status, target, canFavorite);
            }
            statusBar()->showMessage(list.isEmpty() ? "No friends on this master server yet." : QString());
        });
        return;
    }

    mDirectory->clear();
    if (mCurrentKind == OnlineNodeKind::Lan) {
        for (auto &server : gApp->GetLanDiscovery()->Servers()) {
            auto target = QString::fromStdString(server.Address) + ":" + QString::number(server.Port);
            QStringList places;
            for (auto id : server.Places)
                places << QString::number(id);
            AddServer(QString::fromStdString(server.Name), target + " · " + places.join(", "), target);
        }
        statusBar()->showMessage(mDirectory->topLevelItemCount() ? QString() : "Looking for direct servers on this network...");
    } else {
        for (auto row : ServerHistory::List(mCurrentKind == OnlineNodeKind::Favorites)) {
            auto entry = row.toObject();
            auto target = entry["target"].toString();
            AddServer(entry["label"].toString(), target.startsWith("noobwarrior:") ? "Tunnel room" : target, target);
        }
        statusBar()->showMessage(mDirectory->topLevelItemCount() ? QString() : "No saved servers yet.");
    }
}
