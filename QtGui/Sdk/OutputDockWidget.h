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
// File: OutputDockWidget.h
// Started by: Hattozo
// Started on: 12/16/2026
// Description: Dockable Output window displaying application stdout and stderr.
#pragma once

#include <QDockWidget>
#include <QPlainTextEdit>
#include <QString>

namespace NoobWarrior {
class OutputDockWidget : public QDockWidget {
    Q_OBJECT
public:
    explicit OutputDockWidget(QWidget *parent = nullptr);
    ~OutputDockWidget() override;

    // Installs the stdout/stderr tee once at application startup so early logs are buffered.
    static void InstallStreamCapture();

    void Clear();

private:
    void AppendChunk(const QString &text, bool isStderr);

    QPlainTextEdit *mView { nullptr };
};
}
