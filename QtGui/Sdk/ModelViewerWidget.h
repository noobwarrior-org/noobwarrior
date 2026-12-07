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
// File: ModelViewerWidget.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: An orbitable 3D view of a place, model, mesh or asset, drawn by Core's renderer.
//              Drag to orbit, scroll to zoom, double-click to go back to the thumbnail angle.
#pragma once
#include <QImage>
#include <QPoint>
#include <QWidget>

#include <cstdint>
#include <memory>
#include <vector>

class QLabel;
class QToolButton;

namespace NoobWarrior {
class EmuDb;

class ModelViewerWidget : public QWidget {
    Q_OBJECT
public:
    explicit ModelViewerWidget(QWidget *parent = nullptr);
    ~ModelViewerWidget() override;

    // A place, model or mesh file's bytes. Content it references comes from the mounted databases.
    void SetFile(std::vector<unsigned char> bytes, bool keepView = false);
    // An asset, looked up in db first and then the mounted databases.
    void SetAsset(EmuDb *db, int64_t assetId);

    // The current view at thumbnail size, for saving.
    QImage GrabImage(int width, int height);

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

    QImage mImage;
    QString mStatus;
    QToolButton *mSavedCameraButton;
    QToolButton *mSaveImageButton;

    float mYaw {0}, mPitch {0}, mZoom {1};
    bool mUseSavedCamera {false};
    bool mDragging {false};
    QPoint mLastMouse;
    bool mBusy {false};
    bool mDirty {false};
    bool mDirtyFast {false};

    void Reset(std::shared_ptr<State> state, bool keepView);
    void RequestRender(bool fast);
};
}
