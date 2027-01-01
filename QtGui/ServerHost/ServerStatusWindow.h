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
// File: ServerStatusWindow.h
// Started by: Hattozo
// Started on: 12/8/2026
// Description: Stands in for the window of a game server started headless: its details, players,
//              output and a command bar that runs Luau on it.
#pragma once
#include <QLabel>
#include <NoobWarrior/HttpServer/Emulator/ServerConsole.h>

#include <QElapsedTimer>
#include <QWidget>

#include <cstdint>
#include <optional>

class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTimer;
class QTreeWidget;

namespace NoobWarrior {
class Core;

class ServerStatusWindow : public QWidget {
public:
    ServerStatusWindow(Core *core, uint64_t sessionId, QWidget *parent = nullptr);

    uint64_t GetSessionId() const { return mSessionId; }
    // Kicks everyone with a shutdown message, waits for them to leave, then ends the process. Blocks;
    // for quitting the app. Returns false if the process would not stop.
    bool StopServer();

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QWidget *CreateMainTab();
    QWidget *CreatePlayersTab();
    QWidget *CreateConsoleTab();
    void Refresh();
    void AppendLines();
    void SubmitCommand();
    void KickSelectedPlayer();
    // Same as StopServer without blocking: Refresh ends the process once the players are gone.
    void RequestStop();
    void TerminateNow();
    bool KickEveryone();
    void SetVariable(int row, const QString &value);
    std::optional<int> FindProcessId();

    Core *mCore;
    uint64_t mSessionId;
    uint64_t mLastSeq {0};
    bool mSawProcess {false};
    bool mStopped {false};
    bool mStopping {false};
    bool mCloseWhenStopped {false};
    QElapsedTimer mStopClock;
    qint64 mPlayersGoneAtMs {-1};
    QString mPlaceName;
    int64_t mUniverseId {0};
    QString mAddress;
    QElapsedTimer mAddressClock;
    std::optional<int> mPid;
    time_t mProcessStartedAt {0};

    QTabWidget *mTabs;
    QLineEdit *mGameField;
    QLineEdit *mAddressField;
    QLineEdit *mPlayersField;
    QLineEdit *mUptimeField;
    QTreeWidget *mVariables;
    QPushButton *mStopButton;
    QWidget *mInvite;
    QLineEdit *mCode;
    QLabel *mHealth;
    QString mInviteLink;
    QTreeWidget *mConnections;
    QTreeWidget *mPlayers;
    QPushButton *mKickButton;
    QPlainTextEdit *mOutput;
    QLineEdit *mCommandInput;
    QStringList mHistory;
    int mHistoryIndex {0};
    QTimer *mRefreshTimer;
};
}
