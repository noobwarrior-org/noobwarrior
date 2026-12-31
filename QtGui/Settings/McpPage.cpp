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
// File: McpPage.cpp
// Started by: Hattozo
// Started on: 12/16/2026
// Description: Settings page for configuring the Streamable HTTP MCP server.
#include "McpPage.h"
#include "../Application.h"
#include "../Style/FluentIcon.h"

#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/Mcp/McpServer.h>
#include <NoobWarrior/NoobWarrior.h>

#include <QHBoxLayout>
#include <QIntValidator>

using namespace NoobWarrior;

McpPage::McpPage(QWidget *parent) : SettingsPage(parent) {
    Init();
    InitWidgets();
}

const QString McpPage::GetTitle() {
    return "MCP Server";
}

const QString McpPage::GetDescription() {
    return "Configure the MCP server so AI tools and agents can inspect and control noobWarrior.";
}

const QIcon McpPage::GetIcon() {
    return FluentIcon("plug_connected", ":/images/silk/plugin.png");
}

void McpPage::InitWidgets() {
    mForm = new QFormLayout();

    mEnabledInput = new QCheckBox("Enable HTTP MCP server", this);
    connect(mEnabledInput, &QCheckBox::toggled, this, [this]() {
        UpdateFieldState();
    });

    mAddressInput = new QLineEdit(this);
    mAddressInput->setPlaceholderText("127.0.0.1");

    mPortInput = new QLineEdit(this);
    mPortInput->setValidator(new QIntValidator(1, 65535, mPortInput));
    mPortInput->setPlaceholderText("9090");

    auto *tokenRow = new QHBoxLayout();
    tokenRow->setContentsMargins(0, 0, 0, 0);
    mTokenInput = new QLineEdit(this);
    mTokenInput->setEchoMode(QLineEdit::Password);
    mTokenInput->setPlaceholderText("Optional bearer token (leave empty for no auth)");

    mToggleTokenVisibilityBtn = new QPushButton("Show", this);
    connect(mToggleTokenVisibilityBtn, &QPushButton::clicked, this, [this]() {
        const bool hidden = mTokenInput->echoMode() == QLineEdit::Password;
        mTokenInput->setEchoMode(hidden ? QLineEdit::Normal : QLineEdit::Password);
        mToggleTokenVisibilityBtn->setText(hidden ? "Hide" : "Show");
    });

    mGenerateTokenBtn = new QPushButton("Generate", this);
    connect(mGenerateTokenBtn, &QPushButton::clicked, this, [this]() {
        std::string token = AuthUtil::RandomHex(24);
        if (!token.empty()) {
            mTokenInput->setText(QString::fromStdString(token));
            mTokenInput->setEchoMode(QLineEdit::Normal);
            mToggleTokenVisibilityBtn->setText("Hide");
        }
    });

    tokenRow->addWidget(mTokenInput, 1);
    tokenRow->addWidget(mToggleTokenVisibilityBtn);
    tokenRow->addWidget(mGenerateTokenBtn);

    mStatusLabel = new QLabel(this);
    mStatusLabel->setWordWrap(true);
    mStatusLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

    mForm->addRow(mEnabledInput);
    mForm->addRow("Bind Address:", mAddressInput);
    mForm->addRow("Port:", mPortInput);
    mForm->addRow("Bearer Token:", tokenRow);
    mForm->addRow("Status:", mStatusLabel);

    Layout->addLayout(mForm);
    Layout->addStretch();

    UpdateStatusLabel();
}

void McpPage::UpdateFieldState() {
    const bool enabled = mEnabledInput->isChecked();
    mAddressInput->setEnabled(enabled);
    mPortInput->setEnabled(enabled);
    mTokenInput->setEnabled(enabled);
    mToggleTokenVisibilityBtn->setEnabled(enabled);
    mGenerateTokenBtn->setEnabled(enabled);
}

void McpPage::UpdateStatusLabel() {
    if (gApp == nullptr || gApp->GetCore() == nullptr)
        return;
    McpServer *mcp = gApp->GetCore()->GetMcpServer();
    if (mcp != nullptr && mcp->IsRunning()) {
        mStatusLabel->setText(QString("Running at http://%1:%2/mcp (%3 tools, %4 resources)")
            .arg(QString::fromStdString(mcp->GetAddress()))
            .arg(mcp->GetBoundPort())
            .arg(mcp->GetToolCount())
            .arg(mcp->GetResourceCount()));
    } else {
        mStatusLabel->setText("Stopped");
    }
}

void McpPage::Deserialize(Registry *reg) {
    const bool enabled = reg->GetKeyValue<bool>("mcp.enabled").value_or(false);
    const std::string address = reg->GetKeyValue<std::string>("mcp.address").value_or("127.0.0.1");
    const uint16_t port = reg->GetKeyValue<uint16_t>("mcp.port").value_or(9090);
    const std::string token = reg->GetKeyValue<std::string>("mcp.token").value_or("");

    mEnabledInput->setChecked(enabled);
    mAddressInput->setText(QString::fromStdString(address));
    mPortInput->setText(QString::number(port));
    mTokenInput->setText(QString::fromStdString(token));
    UpdateFieldState();
    UpdateStatusLabel();
}

void McpPage::Serialize(Registry *reg) {
    const bool enabled = mEnabledInput->isChecked();
    std::string address = mAddressInput->text().trimmed().toStdString();
    if (address.empty())
        address = "127.0.0.1";

    bool portOk = false;
    int portVal = mPortInput->text().toInt(&portOk);
    uint16_t port = (portOk && portVal >= 1 && portVal <= 65535)
                        ? static_cast<uint16_t>(portVal)
                        : static_cast<uint16_t>(9090);

    const std::string token = mTokenInput->text().toStdString();

    reg->SetKeyValue("mcp.enabled", enabled);
    reg->SetKeyValue("mcp.address", address);
    reg->SetKeyValue("mcp.port", port);
    reg->SetKeyValue("mcp.token", token);

    // Apply immediately so toggling or changing port/token takes effect without restarting.
    if (gApp != nullptr && gApp->GetCore() != nullptr) {
        if (McpServer *mcp = gApp->GetCore()->GetMcpServer(); mcp != nullptr) {
            const bool needsRestart = mcp->IsRunning() &&
                                      (mcp->GetAddress() != address || mcp->GetBoundPort() != port);
            mcp->SetToken(token);
            if (!enabled) {
                mcp->Stop();
            } else if (!mcp->IsRunning() || needsRestart) {
                mcp->Stop();
                mcp->Start(address, port);
            }
        }
    }
    UpdateStatusLabel();
}
