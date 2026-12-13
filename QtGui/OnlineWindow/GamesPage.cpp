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
// File: GamesPage.cpp
// Started by: Hattozo
// Started on: 12/12/2026
// Description: Browse and play one master server's Games directory
#include "GamesPage.h"
#include "MasterHttp.h"
#include "../Application.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

using namespace NoobWarrior;

static constexpr int kRoleIndex = Qt::UserRole + 1;
static const QSize kThumbSize(192, 108);
static const QSize kCellSize(kThumbSize.width() + 16, kThumbSize.height() + 56);

static QString Text(const nlohmann::json &j, const char *key) {
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? QString::fromStdString(it->get<std::string>()) : QString();
}

static int64_t Number(const nlohmann::json &j, const char *key) {
    auto it = j.find(key);
    return it != j.end() && it->is_number() ? it->get<int64_t>() : 0;
}

static bool Flag(const nlohmann::json &j, const char *key) {
    auto it = j.find(key);
    return it != j.end() && it->is_boolean() && it->get<bool>();
}

static QIcon CardIcon(const QPixmap &source) {
    QPixmap canvas(kThumbSize);
    canvas.fill(Qt::transparent);
    if (!source.isNull()) {
        QPixmap scaled = source.scaled(kThumbSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        QPainter painter(&canvas);
        painter.drawPixmap((kThumbSize.width() - scaled.width()) / 2, (kThumbSize.height() - scaled.height()) / 2, scaled);
    }
    return QIcon(canvas);
}

static QString StatusText(const nlohmann::json &game) {
    const int64_t servers = Number(game, "ServerCount");
    if (servers > 0)
        return QString("%1 playing on %2 server%3").arg(Number(game, "Players")).arg(servers).arg(servers == 1 ? "" : "s");
    return Flag(game, "ServerOnly") ? QString("Offline (server-only)") : QString("No servers online, Play Solo available");
}

GamesPage::GamesPage(QWidget *parent) : QWidget(parent) {
    InitWidgets();
}

void GamesPage::InitWidgets() {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    auto *bar = new QWidget(this);
    auto *barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(4, 4, 4, 4);
    mSort = new QComboBox(bar);
    mSort->addItem("Popular", "popular");
    mSort->addItem("New", "new");
    connect(mSort, &QComboBox::currentIndexChanged, this, [this](int) { FetchList(); });
    barLayout->addWidget(mSort);
    mSearch = new QLineEdit(bar);
    mSearch->setPlaceholderText("Search games...");
    mSearch->setClearButtonEnabled(true);
    connect(mSearch, &QLineEdit::returnPressed, this, &GamesPage::FetchList);
    barLayout->addWidget(mSearch, 1);
    auto *searchButton = new QPushButton(QIcon(":/images/silk/magnifier.png"), "Search", bar);
    connect(searchButton, &QPushButton::clicked, this, &GamesPage::FetchList);
    barLayout->addWidget(searchButton);
    layout->addWidget(bar);

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    mList = new QListWidget(splitter);
    mList->setViewMode(QListView::IconMode);
    mList->setIconSize(kThumbSize);
    mList->setGridSize(kCellSize);
    mList->setResizeMode(QListView::Adjust);
    mList->setMovement(QListView::Static);
    mList->setWordWrap(true);
    mList->setSpacing(6);
    connect(mList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *current, QListWidgetItem *) {
        ShowDetails(current ? current->data(kRoleIndex).toInt() : -1);
    });
    splitter->addWidget(mList);

    mDetailStack = new QStackedWidget(splitter);
    mEmptyDetails = new QLabel("Select a game to see its servers.", mDetailStack);
    static_cast<QLabel *>(mEmptyDetails)->setAlignment(Qt::AlignCenter);
    mDetailStack->addWidget(mEmptyDetails);
    mDetailStack->addWidget(BuildDetails());
    splitter->addWidget(mDetailStack);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
}

QWidget *GamesPage::BuildDetails() {
    auto *scroll = new QScrollArea(mDetailStack);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *details = new QWidget(scroll);
    auto *layout = new QVBoxLayout(details);

    mThumbnail = new QLabel(details);
    mThumbnail->setAlignment(Qt::AlignCenter);
    mThumbnail->setMinimumHeight(kThumbSize.height());
    layout->addWidget(mThumbnail);

    mTitle = new QLabel(details);
    QFont titleFont = mTitle->font();
    titleFont.setBold(true);
    titleFont.setPointSize(titleFont.pointSize() + 3);
    mTitle->setFont(titleFont);
    mTitle->setWordWrap(true);
    layout->addWidget(mTitle);

    mCreator = new QLabel(details);
    mCreator->setWordWrap(true);
    layout->addWidget(mCreator);
    mStatus = new QLabel(details);
    mStatus->setWordWrap(true);
    layout->addWidget(mStatus);

    auto *buttons = new QHBoxLayout();
    mPlayButton = new QPushButton(QIcon(":/images/silk/controller.png"), "Play", details);
    connect(mPlayButton, &QPushButton::clicked, this, [this]() { Launch("play"); });
    buttons->addWidget(mPlayButton);
    mPlaySoloButton = new QPushButton("Play Solo", details);
    connect(mPlaySoloButton, &QPushButton::clicked, this, [this]() { Launch("play-solo"); });
    buttons->addWidget(mPlaySoloButton);
    auto *openButton = new QPushButton("Open in Browser", details);
    connect(openButton, &QPushButton::clicked, this, [this]() {
        if (mCurrent >= 0 && !mMasterUrl.isEmpty())
            QDesktopServices::openUrl(QUrl(MasterHttp::ResolveUrl(mMasterUrl, Text(mGames[mCurrent], "Url"))));
    });
    buttons->addWidget(openButton);
    buttons->addStretch();
    layout->addLayout(buttons);

    mDescription = new QLabel(details);
    mDescription->setWordWrap(true);
    mDescription->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(mDescription);

    auto *serversLabel = new QLabel("Servers", details);
    QFont sectionFont = serversLabel->font();
    sectionFont.setBold(true);
    serversLabel->setFont(sectionFont);
    layout->addWidget(serversLabel);

    mServers = new QTreeWidget(details);
    mServers->setHeaderLabels({"Server", "Host", "Players"});
    mServers->setRootIsDecorated(false);
    mServers->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    mServers->setMinimumHeight(120);
    connect(mServers, &QTreeWidget::itemDoubleClicked, this, [this]() { JoinSelectedServer(); });
    connect(mServers, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *current) {
        mJoinButton->setEnabled(current != nullptr);
    });
    layout->addWidget(mServers, 1);

    mJoinButton = new QPushButton("Join Server", details);
    mJoinButton->setEnabled(false);
    connect(mJoinButton, &QPushButton::clicked, this, &GamesPage::JoinSelectedServer);
    layout->addWidget(mJoinButton, 0, Qt::AlignLeft);

    auto *hint = new QLabel("Each server keeps its own saves.", details);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    scroll->setWidget(details);
    return scroll;
}

void GamesPage::SetMaster(const QString &masterUrl) {
    if (mMasterUrl != masterUrl) {
        mMasterUrl = masterUrl;
        mSearch->clear();
    }
    Reload();
}

void GamesPage::Reload() {
    FetchList();
}

void GamesPage::FetchList() {
    mList->clear();
    mGames.clear();
    ShowDetails(-1);
    if (mMasterUrl.isEmpty())
        return;

    QString path = "/v1/games/list?sort=" + mSort->currentData().toString();
    const QString search = mSearch->text().trimmed();
    if (!search.isEmpty())
        path += "&q=" + QString::fromUtf8(QUrl::toPercentEncoding(search));

    mLoading = true;
    const int generation = ++mGeneration;
    emit StatusChanged("Loading games...");
    MasterHttp::Get(this, mMasterUrl, path, [this, generation](const MasterResponse &response) {
        mLoading = false;
        if (generation != mGeneration)
            return;
        if (!response.Ok) {
            emit StatusChanged(response.Status == 404
                ? QString("This master server doesn't have a Games directory yet.")
                : "Could not load games: " + QString::fromStdString(response.Error));
            return;
        }
        nlohmann::json list = nlohmann::json::parse(response.Body, nullptr, false);
        if (!list.is_array()) {
            emit StatusChanged("The master server sent a games list we could not read.");
            return;
        }
        for (const auto &game : list) {
            if (!game.is_object() || Number(game, "Id") <= 0)
                continue;
            const int index = static_cast<int>(mGames.size());
            mGames.push_back(game);
            auto *item = new QListWidgetItem(Text(game, "Name"), mList);
            item->setData(kRoleIndex, index);
            item->setToolTip(QString("%1\nBy %2\n%3").arg(Text(game, "Name"), Text(game, "Creator"), StatusText(game)));
            item->setIcon(CardIcon(QPixmap(":/images/empty_database_96x96.png")));
            item->setSizeHint(kCellSize);
            item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
            if (!Text(game, "ThumbnailUrl").isEmpty())
                FetchThumbnail(index);
        }
        emit StatusChanged(mGames.size() == 1 ? QString("1 game.") : QString("%1 games.").arg(mGames.size()));
    });
}

void GamesPage::FetchThumbnail(int index) {
    const int generation = mGeneration;
    MasterHttp::Get(this, mMasterUrl, Text(mGames[index], "ThumbnailUrl"), [this, index, generation](const MasterResponse &response) {
        if (generation != mGeneration || !response.Ok)
            return;
        QPixmap pixmap;
        if (!pixmap.loadFromData(reinterpret_cast<const uchar *>(response.Body.data()), static_cast<uint>(response.Body.size())))
            return;
        if (QListWidgetItem *item = mList->item(index); item != nullptr)
            item->setIcon(CardIcon(pixmap));
        if (mCurrent == index)
            mThumbnail->setPixmap(pixmap.scaled(QSize(384, 216), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    });
}

void GamesPage::ShowDetails(int index) {
    mCurrent = (index >= 0 && index < static_cast<int>(mGames.size())) ? index : -1;
    if (mCurrent < 0) {
        mDetailStack->setCurrentWidget(mEmptyDetails);
        return;
    }
    const nlohmann::json &game = mGames[mCurrent];
    const bool serverOnly = Flag(game, "ServerOnly");
    const bool remote = Flag(game, "Remote");

    mThumbnail->clear();
    if (!Text(game, "ThumbnailUrl").isEmpty())
        FetchThumbnail(mCurrent);
    mTitle->setText(Text(game, "Name"));
    mCreator->setText(remote ? QString("By %1, from %2").arg(Text(game, "Creator"), Text(game, "OriginDomain"))
                             : QString("By %1").arg(Text(game, "Creator")));
    mStatus->setText(StatusText(game));
    const QString description = Text(game, "Description").trimmed();
    mDescription->setText(description.isEmpty() ? QString("No description was provided.") : description);
    mPlayButton->setVisible(!serverOnly);
    mPlaySoloButton->setVisible(!serverOnly);

    mServers->clear();
    auto servers = game.find("Servers");
    if (servers != game.end() && servers->is_array()) {
        for (const auto &server : *servers) {
            QString host = Text(server, "HostIdentity");
            if (host.isEmpty())
                host = Text(server, "PeerDomain");
            auto *row = new QTreeWidgetItem(mServers, {Text(server, "Name"), host, QString::number(Number(server, "Players"))});
            row->setData(0, Qt::UserRole, Text(server, "Ip"));
            row->setData(0, Qt::UserRole + 1, static_cast<qlonglong>(Number(server, "Port")));
            row->setData(0, Qt::UserRole + 2, static_cast<qlonglong>(Number(server, "PlaceId")));
        }
    }
    mJoinButton->setEnabled(false);
    mDetailStack->setCurrentIndex(1);
}

void GamesPage::Launch(const QString &mode) {
    if (mCurrent < 0 || gApp == nullptr)
        return;
    const nlohmann::json &game = mGames[mCurrent];
    const QString domain = Text(game, "OriginDomain");
    if (domain.isEmpty())
        return;
    QString uri = QString("noobwarrior://%1/%2@%3").arg(mode).arg(Number(game, "Id")).arg(domain);
    const QString hash = Text(game, "FileHash");
    if (hash.size() == 64)
        uri += "?hash=" + hash;
    gApp->HandleLaunchUrl(uri);
}

void GamesPage::JoinSelectedServer() {
    QTreeWidgetItem *row = mServers->currentItem();
    if (row == nullptr || gApp == nullptr)
        return;
    const QString ip = row->data(0, Qt::UserRole).toString();
    const qlonglong port = row->data(0, Qt::UserRole + 1).toLongLong();
    const qlonglong placeId = row->data(0, Qt::UserRole + 2).toLongLong();
    if (ip.isEmpty() || port <= 0 || placeId <= 0)
        return;
    gApp->HandleLaunchUrl(QString("noobwarrior://join?v=2&host=%1&port=%2&place=%3")
        .arg(QString::fromUtf8(QUrl::toPercentEncoding(ip))).arg(port).arg(placeId));
}
