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
// File: AvatarPreviewWidget.cpp
// Started by: Hattozo
// Started on: 12/7/2026
// Description: Interactive 3D avatar preview for PlayerDialog.
#include "AvatarPreviewWidget.h"
#include "../Application.h"

#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Render/RenderService.h>

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

using namespace NoobWarrior;
using namespace NoobWarrior::Render;

struct AvatarPreviewWidget::State {
    AvatarDescription Avatar;
    AvatarScene BuiltScene;
    Region3 Bounds;
    bool Built {false};
};

namespace {
struct OrbitParams {
    float Yaw, Pitch, Zoom;
    AvatarView View;
};

Camera PreviewCamera(const AvatarScene &avatar, const Region3 &bounds, const OrbitParams &p, float aspect) {
    if (p.View == AvatarView::Headshot && avatar.Head.Valid()) {
        const Camera base = Cameras::Headshot(avatar.Head, avatar.Scene.Pivot, aspect);
        const Vector3 focus = Cameras::HeadshotFocus(avatar.Head);
        const float distance = (base.CFrame.Position - focus).Magnitude();
        const Vector3 look = avatar.Scene.Pivot.LookVector();
        const float baseYaw = std::atan2(look.X, look.Z) * 180.0f / kPi;
        return Cameras::Orbit(focus, baseYaw + p.Yaw, std::clamp(Cameras::kHeadshotPitch + p.Pitch, -85.0f, 85.0f), distance * p.Zoom);
    }
    const Camera base = Cameras::Thumbnail(bounds, avatar.Scene.Pivot, aspect);
    const Vector3 focus = bounds.Valid() ? bounds.Center() : Vector3();
    const float distance = (base.CFrame.Position - focus).Magnitude();
    const float baseYaw = avatar.Scene.Pivot.LookVector().Z <= 0 ? -153.659f : 26.341f;
    return Cameras::Orbit(focus, baseYaw + p.Yaw, std::clamp(-23.927f + p.Pitch, -85.0f, 85.0f), distance * p.Zoom);
}

QImage ToQImage(const Image &img) {
    return QImage(img.Pixels.data(), img.Width, img.Height, img.Width * 4, QImage::Format_RGBA8888).copy();
}
}

AvatarPreviewWidget::AvatarPreviewWidget(QWidget *parent)
    : QWidget(parent), mAlive(std::make_shared<bool>(true)) {
    setMinimumSize(240, 260);
    setCursor(Qt::OpenHandCursor);

    mDebounceTimer = new QTimer(this);
    mDebounceTimer->setSingleShot(true);
    connect(mDebounceTimer, &QTimer::timeout, this, &AvatarPreviewWidget::CommitPendingAvatar);

    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(6, 6, 6, 6);
    bar->setSpacing(4);

    mFullBodyBtn = new QToolButton;
    mFullBodyBtn->setText("Full");
    mFullBodyBtn->setCheckable(true);
    mFullBodyBtn->setChecked(true);

    mHeadshotBtn = new QToolButton;
    mHeadshotBtn->setText("Head");
    mHeadshotBtn->setCheckable(true);

    auto *viewGroup = new QButtonGroup(this);
    viewGroup->addButton(mFullBodyBtn);
    viewGroup->addButton(mHeadshotBtn);

    auto *resetBtn = new QToolButton;
    resetBtn->setText("Reset");
    resetBtn->setToolTip("Reset camera angle");

    bar->addWidget(mFullBodyBtn);
    bar->addWidget(mHeadshotBtn);
    bar->addStretch(1);
    bar->addWidget(resetBtn);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(bar);
    layout->addStretch(1);

    connect(mFullBodyBtn, &QToolButton::toggled, this, [this](bool on) {
        if (!on)
            return;
        mView = AvatarView::FullBody;
        mYaw = mPitch = 0;
        mZoom = 1;
        RequestRender(false);
    });
    connect(mHeadshotBtn, &QToolButton::toggled, this, [this](bool on) {
        if (!on)
            return;
        mView = AvatarView::Headshot;
        mYaw = mPitch = 0;
        mZoom = 1;
        RequestRender(false);
    });
    connect(resetBtn, &QToolButton::clicked, this, [this]() {
        mYaw = mPitch = 0;
        mZoom = 1;
        RequestRender(false);
    });
}

AvatarPreviewWidget::~AvatarPreviewWidget() {
    mAlive.reset();
}

void AvatarPreviewWidget::SetAvatar(const AvatarDescription &avatar) {
    const std::string key = avatar.CacheKey();
    if (key == mAvatarKey && mState)
        return;
    mPendingAvatar = avatar;
    const bool first = !mState;
    mAvatarKey = key;
    if (first) {
        mDebounceTimer->stop();
        CommitPendingAvatar();
    } else {
        mDebounceTimer->start(60);
    }
}

void AvatarPreviewWidget::CommitPendingAvatar() {
    auto state = std::make_shared<State>();
    state->Avatar = mPendingAvatar;
    mState = std::move(state);
    if (mImage.isNull())
        mStatus = "Rendering...";
    update();
    RequestRender(false);
}

void AvatarPreviewWidget::RequestRender(bool fast) {
    RenderService *svc = gApp->GetCore()->GetRenderService();
    if (!mState || svc == nullptr) {
        mStatus = "Renderer unavailable";
        update();
        return;
    }
    if (mBusy) {
        mDirty = true;
        mDirtyFast = fast;
        return;
    }
    const QSize size = this->size() * devicePixelRatioF();
    if (size.width() < 16 || size.height() < 16)
        return;

    mBusy = true;
    std::shared_ptr<State> state = mState;
    const OrbitParams params {mYaw, mPitch, mZoom, mView};
    RenderOptions opts = svc->DefaultOptions(size.width(), size.height());
    if (fast)
        opts.Supersample = 1;
    std::weak_ptr<bool> alive = mAlive;

    svc->RunAsync(
        [state, params, opts](Backend &backend, AssetSource &source) -> RenderResult {
            if (!state->Built) {
                state->Built = true;
                ResourceCache resources(source);
                state->BuiltScene = BuildAvatarScene(state->Avatar, resources);
                state->Bounds = state->BuiltScene.Scene.Bounds();
            }
            RenderOptions o = opts;
            o.CameraOverride = PreviewCamera(state->BuiltScene, state->Bounds, params,
                                             static_cast<float>(o.Width) / o.Height);
            return RenderScene(backend, state->BuiltScene.Scene, o);
        },
        [this, alive, state](RenderResult r) {
            if (alive.expired())
                return;
            mBusy = false;
            if (state != mState) {
                RequestRender(false);
                return;
            }
            if (r.Ok) {
                mImage = ToQImage(r.Picture);
                mImage.setDevicePixelRatio(devicePixelRatioF());
                mStatus.clear();
            } else {
                mStatus = QString("Render failed: %1").arg(QString::fromStdString(r.Error));
            }
            update();
            if (mDirty) {
                mDirty = false;
                RequestRender(mDirtyFast);
            }
        });
}

void AvatarPreviewWidget::paintEvent(QPaintEvent *) {
    QPainter p(this);
    QLinearGradient bg(0, 0, 0, height());
    bg.setColorAt(0, QColor(58, 62, 70));
    bg.setColorAt(1, QColor(32, 34, 39));
    p.fillRect(rect(), bg);
    p.setPen(QColor(25, 27, 31));
    p.drawRect(rect().adjusted(0, 0, -1, -1));

    if (!mImage.isNull())
        p.drawImage(QPoint(0, 0), mImage);
    if (!mStatus.isEmpty()) {
        p.setPen(QColor(210, 210, 215));
        p.drawText(rect().adjusted(8, 0, -8, -6),
                   mImage.isNull() ? Qt::AlignCenter : (Qt::AlignBottom | Qt::AlignLeft), mStatus);
    }
}

void AvatarPreviewWidget::resizeEvent(QResizeEvent *) {
    RequestRender(false);
}

void AvatarPreviewWidget::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton || event->button() == Qt::RightButton) {
        mDragging = true;
        mLastMouse = event->position().toPoint();
        setCursor(Qt::ClosedHandCursor);
    }
}

void AvatarPreviewWidget::mouseMoveEvent(QMouseEvent *event) {
    if (!mDragging)
        return;
    const QPoint delta = event->position().toPoint() - mLastMouse;
    mLastMouse = event->position().toPoint();
    mYaw -= delta.x() * 0.6f;
    mPitch = std::clamp(mPitch - delta.y() * 0.45f, -65.0f, 110.0f);
    RequestRender(true);
}

void AvatarPreviewWidget::mouseReleaseEvent(QMouseEvent *) {
    if (mDragging) {
        mDragging = false;
        setCursor(Qt::OpenHandCursor);
        RequestRender(false);
    }
}

void AvatarPreviewWidget::mouseDoubleClickEvent(QMouseEvent *) {
    mYaw = mPitch = 0;
    mZoom = 1;
    RequestRender(false);
}

void AvatarPreviewWidget::wheelEvent(QWheelEvent *event) {
    const float steps = event->angleDelta().y() / 120.0f;
    mZoom = std::clamp(mZoom * std::pow(0.88f, steps), 0.35f, 3.0f);
    RequestRender(false);
}
