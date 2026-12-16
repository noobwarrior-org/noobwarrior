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
// File: McpPage.h
// Started by: Hattozo
// Started on: 12/16/2026
// Description: Settings page for configuring the Streamable HTTP MCP server.
#pragma once
#include "SettingsPage.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

namespace NoobWarrior {
class McpPage : public SettingsPage {
    Q_OBJECT
public:
    explicit McpPage(QWidget *parent = nullptr);

    const QString GetTitle() override;
    const QString GetDescription() override;
    const QIcon GetIcon() override;

    void Deserialize(Registry *reg) override;
    void Serialize(Registry *reg) override;

protected:
    void InitWidgets();
    void UpdateFieldState();
    void UpdateStatusLabel();

private:
    QFormLayout *mForm { nullptr };
    QCheckBox *mEnabledInput { nullptr };
    QLineEdit *mAddressInput { nullptr };
    QLineEdit *mPortInput { nullptr };
    QLineEdit *mTokenInput { nullptr };
    QPushButton *mToggleTokenVisibilityBtn { nullptr };
    QPushButton *mGenerateTokenBtn { nullptr };
    QLabel *mStatusLabel { nullptr };
};
}
