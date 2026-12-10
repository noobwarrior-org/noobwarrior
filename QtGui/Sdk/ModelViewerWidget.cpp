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
// File: ModelViewerWidget.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: The scene is built once on the render worker and kept there; orbiting only
//              re-renders it. Results come back on the Core event loop, which QtGui pumps on the
//              GUI thread, so the widget can be updated straight from the callback.
#include "ModelViewerWidget.h"
#include "Application.h"

#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/Render/RenderService.h>

#include <algorithm>

#include <QFileDialog>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <chrono>
#include <functional>
#include <string>

using namespace NoobWarrior;
using namespace NoobWarrior::Render;

// Shared with jobs on the render worker. Scene, Built, Failed and Error are only touched there;
// the GUI reads Failed/Error only after a job's result has come back.
struct ModelViewerWidget::State {
    std::function<bool(ResourceCache &, Scene &, std::string *)> Build;
    AssetLookup Lookup;
    Scene Content;
    Region3 Bounds;
    bool Built {false};
    bool Failed {false};
    std::string Error;
};

namespace {
struct OrbitParams {
    float Yaw, Pitch, Zoom;
    bool Saved;
};

// Orbits relative to where the thumbnail camera would stand, so (0, 0, 1) is the thumbnail view.
Camera OrbitCamera(const Scene &scene, const Region3 &bounds, const OrbitParams &p, float aspect) {
    if (p.Saved && scene.SavedCamera)
        return *scene.SavedCamera;
    const Camera base = Cameras::Thumbnail(bounds, scene.Pivot, aspect);
    const Vector3 focus = bounds.Valid() ? bounds.Center() : Vector3();
    const float distance = (base.CFrame.Position - focus).Magnitude();
    const float baseYaw = scene.Pivot.LookVector().Z <= 0 ? -153.659f : 26.341f;
    return Cameras::Orbit(focus, baseYaw + p.Yaw, std::clamp(-23.927f + p.Pitch, -89.0f, 89.0f), distance * p.Zoom);
}

QImage ToQImage(const Image &img) {
    return QImage(img.Pixels.data(), img.Width, img.Height, img.Width * 4, QImage::Format_RGBA8888).copy();
}
}

ModelViewerWidget::ModelViewerWidget(QWidget *parent) : QWidget(parent), mAlive(std::make_shared<bool>(true)) {
    setMinimumSize(240, 200);
    setMouseTracking(false);
    setFocusPolicy(Qt::StrongFocus);

    auto *bar = new QHBoxLayout();
    bar->setContentsMargins(6, 6, 6, 6);
    auto *reset = new QToolButton();
    reset->setText("Reset View");
    mSavedCameraButton = new QToolButton();
    mSavedCameraButton->setText("Saved Camera");
    mSavedCameraButton->setCheckable(true);
    mSavedCameraButton->setToolTip("Look through the place's own Workspace camera");
    mSaveImageButton = new QToolButton();
    mSaveImageButton->setText("Save Image...");
    bar->addWidget(reset);
    bar->addWidget(mSavedCameraButton);
    bar->addStretch(1);
    bar->addWidget(mSaveImageButton);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(bar);
    layout->addStretch(1);

    connect(reset, &QToolButton::clicked, this, [this]() {
        mYaw = mPitch = 0;
        mZoom = 1;
        mUseSavedCamera = false;
        mSavedCameraButton->setChecked(false);
        RequestRender(false);
    });
    connect(mSavedCameraButton, &QToolButton::toggled, this, [this](bool on) {
        mUseSavedCamera = on;
        RequestRender(false);
    });
    connect(mSaveImageButton, &QToolButton::clicked, this, [this]() {
        const QString path = QFileDialog::getSaveFileName(this, "Save Image", "render.png", "PNG image (*.png)");
        if (path.isEmpty())
            return;
        const QImage image = GrabImage(1024, 1024);
        if (image.isNull() || !image.save(path, "PNG"))
            QMessageBox::warning(this, "Save Image", "The image could not be rendered or saved.");
    });
}

ModelViewerWidget::~ModelViewerWidget() {
    mAlive.reset();
}

void ModelViewerWidget::Reset(std::shared_ptr<State> state, bool keepView) {
    mState = std::move(state);
    if (!keepView) {
        mImage = QImage();
        mStatus = "Loading...";
        mYaw = mPitch = 0;
        mZoom = 1;
    }
    update();
    RequestRender(false);
}

void ModelViewerWidget::SetFile(std::vector<unsigned char> bytes, bool keepView) {
    auto state = std::make_shared<State>();
    state->Build = [bytes = std::move(bytes)](ResourceCache &resources, Scene &scene, std::string *error) {
        return BuildFileScene(bytes, resources, scene, error);
    };
    Reset(std::move(state), keepView);
}

void ModelViewerWidget::SetAsset(EmuDb *db, int64_t assetId) {
    auto state = std::make_shared<State>();
    state->Build = [assetId](ResourceCache &resources, Scene &scene, std::string *error) {
        return BuildAssetScene(assetId, resources, scene, error);
    };
    if (RenderService *svc = gApp->GetCore()->GetRenderService())
        state->Lookup = svc->LookupPreferring(db);
    Reset(std::move(state), false);
}

void ModelViewerWidget::RequestRender(bool fast) {
    RenderService *svc = gApp->GetCore()->GetRenderService();
    if (!mState || svc == nullptr)
        return;
    if (mBusy) {
        // One render in flight at a time; the newest request wins when it lands.
        mDirty = true;
        mDirtyFast = fast;
        return;
    }
    const QSize size = this->size() * devicePixelRatioF();
    if (size.width() < 16 || size.height() < 16)
        return;

    mBusy = true;
    std::shared_ptr<State> state = mState;
    const OrbitParams params {mYaw, mPitch, mZoom, mUseSavedCamera};
    RenderOptions opts = svc->DefaultOptions(size.width(), size.height());
    if (fast)
        opts.Supersample = 1;
    const auto started = std::chrono::steady_clock::now();
    std::weak_ptr<bool> alive = mAlive;

    svc->RunAsync(
        [state, params, opts](Backend &backend, AssetSource &source) -> RenderResult {
            if (!state->Built) {
                state->Built = true;
                ResourceCache resources(source);
                state->Failed = !state->Build(resources, state->Content, &state->Error);
                if (!state->Failed)
                    state->Bounds = state->Content.Bounds();
            }
            RenderResult r;
            if (state->Failed) {
                r.Error = state->Error;
                return r;
            }
            RenderOptions o = opts;
            o.CameraOverride = OrbitCamera(state->Content, state->Bounds, params, static_cast<float>(o.Width) / o.Height);
            return RenderScene(backend, state->Content, o);
        },
        [this, alive, state, started, svc](RenderResult r) {
            if (alive.expired())
                return;
            mBusy = false;
            if (state != mState)
                return RequestRender(false);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
            if (r.Ok) {
                mImage = ToQImage(r.Picture);
                mImage.setDevicePixelRatio(devicePixelRatioF());
                mStatus = QString("%1 ms - %2").arg(ms).arg(QString::fromStdString(svc->BackendDescription()));
            } else {
                mImage = QImage();
                mStatus = QString("Could not render: %1").arg(QString::fromStdString(r.Error));
            }
            update();
            if (mDirty) {
                mDirty = false;
                RequestRender(mDirtyFast);
            }
        },
        state->Lookup);
}

QImage ModelViewerWidget::GrabImage(int width, int height) {
    RenderService *svc = gApp->GetCore()->GetRenderService();
    if (!mState || svc == nullptr)
        return {};
    std::shared_ptr<State> state = mState;
    const OrbitParams params {mYaw, mPitch, mZoom, mUseSavedCamera};
    RenderOptions opts = svc->DefaultOptions(width, height);
    const RenderResult r = svc->Run(
        [state, params, opts](Backend &backend, AssetSource &source) -> RenderResult {
            if (!state->Built) {
                state->Built = true;
                ResourceCache resources(source);
                state->Failed = !state->Build(resources, state->Content, &state->Error);
                if (!state->Failed)
                    state->Bounds = state->Content.Bounds();
            }
            if (state->Failed)
                return {};
            RenderOptions o = opts;
            o.CameraOverride = OrbitCamera(state->Content, state->Bounds, params, static_cast<float>(o.Width) / o.Height);
            return RenderScene(backend, state->Content, o);
        },
        state->Lookup);
    return r.Ok ? ToQImage(r.Picture) : QImage();
}

void ModelViewerWidget::paintEvent(QPaintEvent *) {
    QPainter p(this);
    QLinearGradient bg(0, 0, 0, height());
    bg.setColorAt(0, QColor(58, 62, 70));
    bg.setColorAt(1, QColor(32, 34, 39));
    p.fillRect(rect(), bg);
    if (!mImage.isNull())
        p.drawImage(QPoint(0, 0), mImage);
    p.setPen(QColor(220, 220, 220));
    p.drawText(rect().adjusted(8, 0, -8, -6), Qt::AlignBottom | Qt::AlignLeft, mStatus);
}

void ModelViewerWidget::resizeEvent(QResizeEvent *) {
    RequestRender(false);
}

void ModelViewerWidget::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton || event->button() == Qt::RightButton) {
        mDragging = true;
        mLastMouse = event->position().toPoint();
    }
}

void ModelViewerWidget::mouseMoveEvent(QMouseEvent *event) {
    if (!mDragging)
        return;
    const QPoint delta = event->position().toPoint() - mLastMouse;
    mLastMouse = event->position().toPoint();
    mYaw -= delta.x() * 0.5f;
    mPitch = std::clamp(mPitch - delta.y() * 0.4f, -65.0f, 112.0f);
    if (mUseSavedCamera) {
        mUseSavedCamera = false;
        mSavedCameraButton->setChecked(false);
    }
    RequestRender(true);
}

void ModelViewerWidget::mouseReleaseEvent(QMouseEvent *) {
    if (mDragging) {
        mDragging = false;
        RequestRender(false);
    }
}

void ModelViewerWidget::mouseDoubleClickEvent(QMouseEvent *) {
    mYaw = mPitch = 0;
    mZoom = 1;
    RequestRender(false);
}

void ModelViewerWidget::wheelEvent(QWheelEvent *event) {
    const float steps = event->angleDelta().y() / 120.0f;
    mZoom = std::clamp(mZoom * std::pow(0.88f, steps), 0.05f, 8.0f);
    RequestRender(false);
}
