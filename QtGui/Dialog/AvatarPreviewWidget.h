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
// File: AvatarPreviewWidget.h
// Started by: Hattozo
// Started on: 12/7/2026
// Description: Interactive 3D avatar preview backed by Core's RenderService.
#pragma once
#include <NoobWarrior/Render/Avatar.h>

#include <QImage>
#include <QPoint>
#include <QWidget>

#include <memory>
#include <string>

class QTimer;
class QToolButton;

namespace NoobWarrior {
class AvatarPreviewWidget : public QWidget {
    Q_OBJECT
public:
    explicit AvatarPreviewWidget(QWidget *parent = nullptr);
    ~AvatarPreviewWidget() override;

    void SetAvatar(const Render::AvatarDescription &avatar);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    struct State;
    std::shared_ptr<State> mState;
    std::shared_ptr<bool> mAlive;

    Render::AvatarDescription mPendingAvatar;
    std::string mAvatarKey;
    Render::AvatarView mView {Render::AvatarView::FullBody};
    QTimer *mDebounceTimer {nullptr};
    QToolButton *mFullBodyBtn {nullptr};
    QToolButton *mHeadshotBtn {nullptr};

    QImage mImage;
    QString mStatus;
    float mYaw {0}, mPitch {0}, mZoom {1};
    bool mDragging {false};
    QPoint mLastMouse;
    bool mBusy {false};
    bool mDirty {false};
    bool mDirtyFast {false};

    void CommitPendingAvatar();
    void RequestRender(bool fast);
};
}
