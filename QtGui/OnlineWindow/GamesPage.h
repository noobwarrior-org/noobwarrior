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
// File: GamesPage.h
// Started by: Hattozo
// Started on: 12/12/2026
// Description: Browse and play one master server's Games directory
#pragma once
#include <QWidget>

#include <nlohmann/json.hpp>

#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QStackedWidget;
class QTreeWidget;

namespace NoobWarrior {
// The native counterpart to the master's /games page: playable Workshop games, the live servers
// running each one, and Play (best server, then a volunteer, then solo) or Join for one server.
class GamesPage : public QWidget {
    Q_OBJECT
public:
    explicit GamesPage(QWidget *parent = nullptr);

    void SetMaster(const QString &masterUrl);
    void Reload();

signals:
    void StatusChanged(const QString &status);

private:
    void InitWidgets();
    QWidget *BuildDetails();
    void FetchList();
    void FetchThumbnail(int index);
    void ShowDetails(int index);
    void Launch(const QString &mode);
    void JoinSelectedServer();

    QString mMasterUrl;
    std::vector<nlohmann::json> mGames;
    int mCurrent { -1 };
    bool mLoading { false };
    int mGeneration { 0 };

    QComboBox *mSort { nullptr };
    QLineEdit *mSearch { nullptr };
    QListWidget *mList { nullptr };
    QStackedWidget *mDetailStack { nullptr };
    QWidget *mEmptyDetails { nullptr };
    QLabel *mThumbnail { nullptr };
    QLabel *mTitle { nullptr };
    QLabel *mCreator { nullptr };
    QLabel *mStatus { nullptr };
    QLabel *mDescription { nullptr };
    QPushButton *mPlayButton { nullptr };
    QPushButton *mPlaySoloButton { nullptr };
    QTreeWidget *mServers { nullptr };
    QPushButton *mJoinButton { nullptr };
};
}
