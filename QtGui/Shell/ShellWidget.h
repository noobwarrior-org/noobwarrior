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
// File: ShellWidget.h
// Started by: Hattozo
// Started on: 12/16/2026
// Description: Terminal-style noobWarrior shell that drives a Core Console directly.
#pragma once

#include <QWidget>

#include <memory>
#include <ostream>
#include <string_view>

namespace NoobWarrior {
class Console;
class ShellTerminal;
class ShellOutputBuf;

class ShellWidget : public QWidget {
    Q_OBJECT
public:
    explicit ShellWidget(QWidget *parent = nullptr);
    ~ShellWidget() override;

    void Clear();
    void Restart();

private:
    struct OutputState;

    void StartConsole();
    bool Submit(const QString &line);
    void Interrupt();
    void EndOfInput();
    void ReportClosed();
    void WriteOutput(std::string_view bytes);

    ShellTerminal *mTerminal { nullptr };
    std::shared_ptr<OutputState> mOutputState;
    std::unique_ptr<ShellOutputBuf> mOutBuf;
    std::unique_ptr<std::ostream> mOut;
    std::unique_ptr<Console> mConsole;
    bool mClosing { false };
};
}
