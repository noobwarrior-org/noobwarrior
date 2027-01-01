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
// File: DirectConnectDialog.cpp
// Started by: Hattozo
// Started on: 4/24/2026
// Description:
#include "DirectConnectDialog.h"
#include "../Application.h"

#include <QMessageBox>
#include <QUrl>

using namespace NoobWarrior;

DirectConnectDialog::DirectConnectDialog(QWidget *parent, QString master) : QDialog(parent), mMaster(std::move(master)) {
    setWindowTitle("Direct Connect");
    InitWidgets();
}

void DirectConnectDialog::InitWidgets() {
    mLayout = new QVBoxLayout(this);

    auto *lol = new QLabel("Enter a host:port, invite code (NW-XXXX-XXXX@master), or invite link", this);
    mLayout->addWidget(lol);

    mIpInput = new QLineEdit();
    mLayout->addWidget(mIpInput);

    mButtonBox = new QDialogButtonBox();
    mButtonBox->addButton("Join", QDialogButtonBox::AcceptRole);
    mButtonBox->addButton("Cancel", QDialogButtonBox::RejectRole);

    connect(mButtonBox, &QDialogButtonBox::accepted, [this]() {
        const QString target = mIpInput->text().trimmed();
        const QUrl url(target);
        if (target.startsWith("NW-", Qt::CaseInsensitive)) {
            gApp->JoinRoom(mMaster, target);
            return accept();
        }
        if (url.scheme() == "noobwarrior" && url.host() == "join") {
            gApp->HandleLaunchUrl(target);
            return accept();
        }
        if (url.scheme() == "https" || url.scheme() == "http") {
            const int pos = url.path().lastIndexOf("/room/");
            if (pos < 0) {
                QMessageBox::warning(this, "Join", "The invite link needs a room code.");
                return;
            }
            QString code = url.path().mid(pos + 6);
            while (code.endsWith('/'))
                code.chop(1);
            QUrl master = url.adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment);
            master.setPath(url.path().left(pos));
            gApp->JoinRoom(master.toString(), code);
            return accept();
        }
        QStringList list = target.split(":");
        if (list.at(0).isEmpty()) {
            QMessageBox::critical(this, "Error", "No IP address entered!");
            return;
        }
        QString ipAddress = list.at(0);
        uint16_t port = 53640;
        if (list.size() > 1) {
            QString portStr = list.at(1);
            if (portStr.toUInt() > 65535) {
                QMessageBox::critical(this, "Error", "Port number out of range!");
                return;
            }
            bool ok = false;
            port = portStr.toUInt(&ok);
            if (!ok || !port || list.size() > 2) {
                QMessageBox::critical(this, "Error", "Please enter a valid port number!");
                return;
            }
        }

        gApp->ConnectToServer(ipAddress.toStdString(), port);
        accept();
    });

    connect(mButtonBox, &QDialogButtonBox::rejected, [this]() {
        close();
    });

    mLayout->addWidget(mButtonBox);
}