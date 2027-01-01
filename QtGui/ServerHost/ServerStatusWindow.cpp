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
// File: ServerStatusWindow.cpp
// Started by: Hattozo
// Started on: 12/8/2026
// Description: Stands in for the window of a game server started headless: its details, players,
//              output and a command bar that runs Luau on it.
#include "ServerStatusWindow.h"
#include "../Style/FluentIcon.h"

#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>

#include <QCloseEvent>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QGridLayout>
#include <QClipboard>
#include <QApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTabWidget>
#include <QTextCursor>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <thread>

using namespace NoobWarrior;

namespace {
enum VariableRow {
    RowServerName,
    RowPlaceId,
    RowUniverseId,
    RowEngine,
    RowPort,
    RowProcessId,
    RowStatus,
};

// A process that never says hello in this long is not coming up.
constexpr time_t kStartTimeoutSecs = 180;
// Kicked players are given this long to receive the kick message before the process is ended,
// and stopping waits at most kStopTimeoutMs for them to leave.
constexpr qint64 kKickGraceMs = 500;
constexpr qint64 kStopTimeoutMs = 5000;

QString LocalAddress() {
    for (const QHostAddress &address : QNetworkInterface::allAddresses())
        if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback()
            && !address.isLinkLocal())
            return address.toString();
    return "127.0.0.1";
}

QString FormatUptime(time_t seconds) {
    if (seconds < 0)
        seconds = 0;
    return QString("%1:%2:%3:%4")
        .arg(seconds / 86400)
        .arg((seconds / 3600) % 24, 2, 10, QChar('0'))
        .arg((seconds / 60) % 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0'));
}

QLineEdit *ReadOnlyField() {
    auto *field = new QLineEdit();
    field->setReadOnly(true);
    return field;
}
}

ServerStatusWindow::ServerStatusWindow(Core *core, uint64_t sessionId, QWidget *parent)
    : QWidget(parent, Qt::Window), mCore(core), mSessionId(sessionId) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowIcon(FluentIcon("server"));
    resize(560, 440);

    mTabs = new QTabWidget();
    mTabs->addTab(CreateMainTab(), "Main");
    mTabs->addTab(CreatePlayersTab(), "Players");
    mTabs->addTab(CreateConsoleTab(), "Console");

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(mTabs);

    mRefreshTimer = new QTimer(this);
    connect(mRefreshTimer, &QTimer::timeout, this, &ServerStatusWindow::Refresh);
    mRefreshTimer->start(500);
    Refresh();
}

QWidget *ServerStatusWindow::CreateMainTab() {
    auto *tab = new QWidget();
    auto *layout = new QVBoxLayout(tab);

    auto *grid = new QGridLayout();
    mGameField = ReadOnlyField();
    mAddressField = ReadOnlyField();
    mPlayersField = ReadOnlyField();
    mUptimeField = ReadOnlyField();
    grid->addWidget(new QLabel("Game"), 0, 0, Qt::AlignRight);
    grid->addWidget(mGameField, 0, 1);
    grid->addWidget(new QLabel("IP Address"), 1, 0, Qt::AlignRight);
    grid->addWidget(mAddressField, 1, 1);
    grid->setColumnMinimumWidth(2, 24);
    grid->addWidget(new QLabel("Players"), 0, 3, Qt::AlignRight);
    grid->addWidget(mPlayersField, 0, 4);
    grid->addWidget(new QLabel("Uptime"), 1, 3, Qt::AlignRight);
    grid->addWidget(mUptimeField, 1, 4);
    grid->setColumnStretch(1, 3);
    grid->setColumnStretch(4, 1);
    layout->addLayout(grid);

    mInvite = new QWidget();
    auto *row = new QHBoxLayout(mInvite);
    row->setContentsMargins(0, 0, 0, 0);
    mCode = ReadOnlyField();
    auto *copyCode = new QPushButton("Copy Code");
    auto *copyLink = new QPushButton("Copy Invite Link");
    mHealth = new QLabel();
    row->addWidget(new QLabel("Join Code"));
    row->addWidget(mCode, 1);
    row->addWidget(copyCode);
    row->addWidget(copyLink);
    row->addWidget(mHealth);
    layout->addWidget(mInvite);
    mInvite->hide();
    connect(copyCode, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(mCode->text()); });
    connect(copyLink, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(mInviteLink); });

    mVariables = new QTreeWidget();
    mVariables->setHeaderLabels({"Variable", "Value"});
    mVariables->setRootIsDecorated(false);
    mVariables->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    for (const char *name : {"Server Name", "Place ID", "Universe ID", "Engine", "Port", "Process ID", "Status"})
        mVariables->addTopLevelItem(new QTreeWidgetItem({name, ""}));
    layout->addWidget(mVariables, 1);

    mStopButton = new QPushButton("Stop Server");
    connect(mStopButton, &QPushButton::clicked, this, [this]() {
        if (QMessageBox::question(this, "Stop Server", "Stop this game server? Everyone in it will be disconnected.")
            == QMessageBox::Yes)
            RequestStop();
    });
    auto *buttons = new QHBoxLayout();
    buttons->addWidget(mStopButton);
    buttons->addStretch();
    layout->addLayout(buttons);
    return tab;
}

QWidget *ServerStatusWindow::CreatePlayersTab() {
    auto *tab = new QWidget();
    auto *layout = new QVBoxLayout(tab);

    mPlayers = new QTreeWidget();
    mPlayers->setHeaderLabels({"Name", "User ID"});
    mPlayers->setRootIsDecorated(false);
    layout->addWidget(mPlayers, 1);
    mConnections = new QTreeWidget();
    mConnections->setHeaderLabels({"Peer", "Connection", "RTT", "Bytes in", "Bytes out"});
    mConnections->setRootIsDecorated(false);
    mConnections->hide();
    layout->addWidget(mConnections);

    mKickButton = new QPushButton("Kick");
    mKickButton->setEnabled(false);
    connect(mKickButton, &QPushButton::clicked, this, &ServerStatusWindow::KickSelectedPlayer);
    connect(mPlayers, &QTreeWidget::itemSelectionChanged, this, [this]() {
        mKickButton->setEnabled(!mStopped && !mPlayers->selectedItems().isEmpty());
    });
    auto *buttons = new QHBoxLayout();
    buttons->addWidget(mKickButton);
    buttons->addStretch();
    layout->addLayout(buttons);
    return tab;
}

QWidget *ServerStatusWindow::CreateConsoleTab() {
    auto *tab = new QWidget();
    auto *layout = new QVBoxLayout(tab);

    mOutput = new QPlainTextEdit();
    mOutput->setReadOnly(true);
    mOutput->setMaximumBlockCount(static_cast<int>(ServerConsole::kMaxLines));
    mOutput->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    mOutput->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    layout->addWidget(mOutput, 1);

    mCommandInput = new QLineEdit();
    mCommandInput->setPlaceholderText("Luau to run on the server");
    mCommandInput->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    mCommandInput->installEventFilter(this);
    connect(mCommandInput, &QLineEdit::returnPressed, this, &ServerStatusWindow::SubmitCommand);
    auto *submit = new QPushButton("Submit");
    connect(submit, &QPushButton::clicked, this, &ServerStatusWindow::SubmitCommand);

    auto *commandRow = new QHBoxLayout();
    commandRow->addWidget(mCommandInput, 1);
    commandRow->addWidget(submit);
    layout->addLayout(commandRow);
    return tab;
}

std::optional<int> ServerStatusWindow::FindProcessId() {
    ServerEmulator *emu = mCore->GetServerEmulator();
    std::optional<ServerConsoleSession> session = emu ? emu->GetServerConsole()->GetSession(mSessionId) : std::nullopt;
    if (!session.has_value())
        return std::nullopt;
    for (const RunningInstance &instance : emu->GetRunningGameServers()) {
        if (instance.PlaceId != session->PlaceId)
            continue;
        if (instance.Port.has_value() && *instance.Port != session->Port)
            continue;
        mProcessStartedAt = instance.FirstSeen;
        return instance.Pid;
    }
    return std::nullopt;
}

void ServerStatusWindow::SetVariable(int row, const QString &value) {
    if (QTreeWidgetItem *item = mVariables->topLevelItem(row))
        item->setText(1, value);
}

void ServerStatusWindow::Refresh() {
    ServerEmulator *emu = mCore->GetServerEmulator();
    if (emu == nullptr)
        return;
    ServerConsole *console = emu->GetServerConsole();
    std::optional<ServerConsoleSession> session = console->GetSession(mSessionId);
    if (!session.has_value())
        return;

    const time_t now = std::time(nullptr);
    if (!mStopped && session->Preparing && !session->Ended) {
        // Nothing has launched yet, and a large place can take longer than kStartTimeoutSecs.
    } else if (!mStopped) {
        mPid = FindProcessId();
        if (mPid.has_value()) {
            mSawProcess = true;
        } else if (mSawProcess || session->Ended || now - session->StartedAt > kStartTimeoutSecs) {
            mStopped = true;
            console->AddLine(mSessionId, "Info", mSawProcess ? "The server has stopped." : "The server did not start.");
            console->End(mSessionId);
            mKickButton->setEnabled(false);
            mStopButton->setEnabled(false);
            mCommandInput->setEnabled(false);
        }
    }

    if (mStopping && !mStopped) {
        if (session->Players.empty() && mPlayersGoneAtMs < 0)
            mPlayersGoneAtMs = mStopClock.elapsed();
        if ((mPlayersGoneAtMs >= 0 && mStopClock.elapsed() - mPlayersGoneAtMs >= kKickGraceMs)
            || mStopClock.elapsed() >= kStopTimeoutMs)
            TerminateNow();
        if (mStopped)
            return;
    }

    // This runs twice a second on the thread that also serves the emulator, so anything that does not
    // change while the server runs is looked up once.
    if (mPlaceName.isEmpty()) {
        EmuDbManager *dbs = mCore->GetEmuDbManager();
        mPlaceName = QString::fromStdString(
            dbs->GetItemName(ItemType::Asset, session->PlaceId).value_or("Place " + std::to_string(session->PlaceId)));
        mUniverseId = dbs->GetUniverseIdForPlace(session->PlaceId).value_or(session->PlaceId);
    }
    // Listing network adapters is slow on Windows.
    if (mAddress.isEmpty() || !mAddressClock.isValid() || mAddressClock.elapsed() > 30000) {
        mAddress = LocalAddress();
        mAddressClock.start();
    }
    const QString &placeName = mPlaceName;
    const QString engine = QString::fromStdString(EngineSideAsString(session->Engine.Side) + " " + session->Engine.Version);
    const QString status = mStopped ? "Stopped"
        : mStopping ? "Stopping"
        : session->Preparing ? "Preparing place"
        : !mSawProcess ? "Starting"
        : session->LastContact == 0 ? "Loading"
        : "Running";

    setWindowTitle(QString("%1 - Game Server (%2)").arg(placeName, status));
    mGameField->setText(engine);
    mAddressField->setText(QString("%1:%2").arg(mAddress).arg(session->Port));
    mPlayersField->setText(session->MaxPlayers > 0
        ? QString("%1 / %2").arg(session->Players.size()).arg(session->MaxPlayers)
        : QString::number(session->Players.size()));
    mUptimeField->setText(mSawProcess && !mStopped ? FormatUptime(now - mProcessStartedAt) : FormatUptime(0));

    auto *host = emu->GetPeerTunnelHost();
    auto room = host->GetRoomInfo();
    const bool matches = room && room->PlaceId == session->PlaceId && room->LocalUdpPort == session->Port;
    if (matches && mStopped)
        host->StopRoom();
    mInvite->setVisible(matches && !mStopped);
    mConnections->setVisible(matches && !mStopped);
    if (matches && !mStopped) {
        const std::string &displayCode = room->ShareCode.empty() ? room->JoinCode : room->ShareCode;
        mCode->setText(QString::fromStdString(displayCode));
        mInviteLink = QString::fromStdString(room->InviteUrl);
        const auto peers = host->GetConnectedPeers();
        mHealth->setText(QString("Ready · %1 peers").arg(peers.size()));
        mConnections->clear();
        for (const auto &peer : peers) {
            const auto name = peer.JoinerIdentity.empty() ? "Guest" : QString::fromStdString(peer.JoinerIdentity);
            const char *transport = peer.Transport == TunnelTransport::WebSocket ? "WS Relay"
                                  : peer.Transport == TunnelTransport::Turn      ? "TURN"
                                                                                 : "P2P";
            const QString rtt = peer.Transport == TunnelTransport::WebSocket
                ? "-"
                : QString("%1 ms").arg(peer.RttMs);
            mConnections->addTopLevelItem(new QTreeWidgetItem({name, transport, rtt,
                QString::number(peer.BytesIn), QString::number(peer.BytesOut)}));
        }
    }

    SetVariable(RowServerName, placeName);
    SetVariable(RowPlaceId, QString::number(session->PlaceId));
    SetVariable(RowUniverseId, QString::number(mUniverseId));
    SetVariable(RowEngine, engine);
    SetVariable(RowPort, QString::number(session->Port));
    SetVariable(RowProcessId, mPid.has_value() ? QString::number(*mPid) : QString());
    SetVariable(RowStatus, status);

    // Rebuilt only when it changed, so a selection survives refreshes.
    bool playersChanged = mPlayers->topLevelItemCount() != static_cast<int>(session->Players.size());
    for (int i = 0; !playersChanged && i < mPlayers->topLevelItemCount(); i++)
        playersChanged = mPlayers->topLevelItem(i)->data(0, Qt::UserRole).toLongLong() != session->Players[i].UserId;
    if (playersChanged) {
        mPlayers->clear();
        for (const ServerConsolePlayer &player : session->Players) {
            auto *item = new QTreeWidgetItem({QString::fromStdString(player.Name), QString::number(player.UserId)});
            item->setData(0, Qt::UserRole, static_cast<qlonglong>(player.UserId));
            mPlayers->addTopLevelItem(item);
        }
    }
    mTabs->setTabText(1, session->Players.empty() ? QString("Players") : QString("Players (%1)").arg(session->Players.size()));

    AppendLines();
}

void ServerStatusWindow::AppendLines() {
    ServerEmulator *emu = mCore->GetServerEmulator();
    std::vector<ServerConsoleLine> lines = emu->GetServerConsole()->GetLinesAfter(mSessionId, mLastSeq);
    if (lines.empty())
        return;

    QScrollBar *scroll = mOutput->verticalScrollBar();
    const bool atBottom = scroll->value() >= scroll->maximum() - 4;

    QTextCursor cursor(mOutput->document());
    cursor.movePosition(QTextCursor::End);
    for (const ServerConsoleLine &line : lines) {
        QTextCharFormat format;
        QString prefix = QDateTime::fromSecsSinceEpoch(line.Time).toString("HH:mm:ss") + "  ";
        if (line.Type == "Error")
            format.setForeground(QColor(0xe0, 0x50, 0x50));
        else if (line.Type == "Warning")
            format.setForeground(QColor(0xe0, 0xa0, 0x30));
        else if (line.Type == "Info")
            format.setForeground(QColor(0x50, 0x9b, 0xe0));
        else if (line.Type == "Command") {
            format.setFontWeight(QFont::Bold);
            prefix += "> ";
        }
        if (!mOutput->document()->isEmpty())
            cursor.insertBlock();
        cursor.insertText(prefix + QString::fromStdString(line.Message), format);
        mLastSeq = line.Seq;
    }

    if (atBottom)
        scroll->setValue(scroll->maximum());
}

void ServerStatusWindow::SubmitCommand() {
    const QString command = mCommandInput->text();
    if (command.trimmed().isEmpty() || mStopped)
        return;
    ServerEmulator *emu = mCore->GetServerEmulator();
    if (emu == nullptr || !emu->GetServerConsole()->QueueCommand(mSessionId, command.toStdString()))
        return;
    if (mHistory.isEmpty() || mHistory.last() != command)
        mHistory.append(command);
    mHistoryIndex = mHistory.size();
    mCommandInput->clear();
    mOutput->verticalScrollBar()->setValue(mOutput->verticalScrollBar()->maximum());
    AppendLines();
}

void ServerStatusWindow::KickSelectedPlayer() {
    QList<QTreeWidgetItem *> selected = mPlayers->selectedItems();
    ServerEmulator *emu = mCore->GetServerEmulator();
    if (selected.isEmpty() || emu == nullptr)
        return;
    const qlonglong userId = selected.first()->data(0, Qt::UserRole).toLongLong();
    const std::string command = "local player = game:GetService(\"Players\"):GetPlayerByUserId(" +
        std::to_string(userId) + ") if player then player:Kick() end";
    emu->GetServerConsole()->QueueCommand(mSessionId, command);
}

bool ServerStatusWindow::KickEveryone() {
    ServerConsole *console = mCore->GetServerEmulator()->GetServerConsole();
    std::optional<ServerConsoleSession> session = console->GetSession(mSessionId);
    if (!session.has_value() || session->LastContact == 0 || session->Players.empty())
        return false;
    console->AddLine(mSessionId, "Info", "Disconnecting players before stopping the server...");
    return console->QueueCommand(mSessionId,
        "for _, player in ipairs(game:GetService(\"Players\"):GetPlayers()) do "
        "player:Kick(\"This server has shut down.\") end");
}

void ServerStatusWindow::RequestStop() {
    if (mStopped || mStopping || !mPid.has_value() || mCore->GetServerEmulator() == nullptr)
        return;
    mStopButton->setEnabled(false);
    mKickButton->setEnabled(false);
    mCommandInput->setEnabled(false);
    if (!KickEveryone()) {
        TerminateNow();
        return;
    }
    mStopping = true;
    mPlayersGoneAtMs = -1;
    mStopClock.start();
    Refresh();
}

void ServerStatusWindow::TerminateNow() {
    mStopping = false;
    ServerEmulator *emu = mCore->GetServerEmulator();
    if (mPid.has_value() && emu != nullptr && emu->StopGameServer(*mPid)) {
        if (!mInvite->isHidden())
            emu->GetPeerTunnelHost()->StopRoom();
        Refresh();
        if (mCloseWhenStopped)
            QTimer::singleShot(0, this, &QWidget::close);
        return;
    }
    mCloseWhenStopped = false;
    mStopButton->setEnabled(true);
    mCommandInput->setEnabled(true);
    QMessageBox::warning(this, "Stop Server", "The server process could not be stopped.");
}

bool ServerStatusWindow::StopServer() {
    ServerEmulator *emu = mCore->GetServerEmulator();
    if (mStopped || !mPid.has_value() || emu == nullptr)
        return true;
    // Nothing else pumps the event loop while the app is quitting, so wait here for the kicks.
    if (mStopping || KickEveryone()) {
        QElapsedTimer clock;
        clock.start();
        qint64 goneAt = -1;
        while (clock.elapsed() < kStopTimeoutMs) {
            mCore->ProcessEvents();
            std::optional<ServerConsoleSession> session = emu->GetServerConsole()->GetSession(mSessionId);
            if (!session.has_value() || session->Players.empty()) {
                if (goneAt < 0)
                    goneAt = clock.elapsed();
                if (clock.elapsed() - goneAt >= kKickGraceMs)
                    break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    mStopping = false;
    const bool stopped = emu->StopGameServer(*mPid);
    if (stopped && !mInvite->isHidden())
        emu->GetPeerTunnelHost()->StopRoom();
    return stopped;
}

void ServerStatusWindow::closeEvent(QCloseEvent *event) {
    // The engine has no window of its own, so this one is the only way to reach the server.
    if (!mStopped && !mPid.has_value()) {
        QMessageBox::information(this, "Stop Server",
            "The game server is still starting. It can be stopped from here once it is running.");
        event->ignore();
        return;
    }
    if (!mStopped) {
        if (!mStopping && QMessageBox::question(this, "Stop Server",
                "Closing this window stops the game server. Stop it?",
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes) {
            mCloseWhenStopped = true;
            RequestStop();
        }
        if (!mStopped) {
            event->ignore();
            return;
        }
    }
    if (ServerEmulator *emu = mCore->GetServerEmulator())
        emu->GetServerConsole()->End(mSessionId);
    event->accept();
}

bool ServerStatusWindow::eventFilter(QObject *watched, QEvent *event) {
    if (watched == mCommandInput && event->type() == QEvent::KeyPress && !mHistory.isEmpty()) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        if (key == Qt::Key_Up || key == Qt::Key_Down) {
            mHistoryIndex = std::clamp(mHistoryIndex + (key == Qt::Key_Up ? -1 : 1), 0, static_cast<int>(mHistory.size()));
            mCommandInput->setText(mHistoryIndex < mHistory.size() ? mHistory[mHistoryIndex] : QString());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}
