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
// File: FluentIcon.cpp
// Started by: Hattozo
// Started on: 12/16/2026
// Description: Monochrome Fluent System Icons tinted with the current palette
#include "FluentIcon.h"

#include <QGuiApplication>
#include <QHash>
#include <QIconEngine>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPixmapCache>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>
#include <memory>

namespace NoobWarrior {
namespace {
QRgb AccentFor(QStringView name) {
    static const QHash<QString, QRgb> accents = {
        {"globe", 0x3b8eea}, {"globe_add", 0x3b8eea}, {"app_generic", 0x3b8eea}, {"cloud_arrow_up", 0x3b8eea},
        {"person", 0x3b8eea}, {"person_add", 0x3b8eea}, {"person_accounts", 0x3b8eea}, {"person_arrow_right", 0x3b8eea},
        {"question_circle", 0x3b8eea}, {"arrow_undo", 0x3b8eea}, {"arrow_redo", 0x3b8eea}, {"save", 0x3b8eea},
        {"save_edit", 0x3b8eea}, {"document_search", 0x3b8eea},
        {"games", 0x9b6bdf}, {"people_team", 0x9b6bdf}, {"clothes_hanger", 0x9b6bdf},
        {"toolbox", 0xe8912d}, {"database", 0xe8912d}, {"database_lightning", 0xe8912d}, {"box_multiple", 0xc27c3a},
        {"folder", 0xd9a521}, {"folder_open", 0xd9a521}, {"key_multiple", 0xd9a521}, {"ribbon_add", 0xd9a521},
        {"window_dev_tools", 0x2fa7a0}, {"text_bullet_list_tree", 0x2fa7a0}, {"server", 0x2fa7a0}, {"plug_connected", 0x2fa7a0},
        {"desktop_pulse", 0xe0584f}, {"eraser", 0xe0584f}, {"dismiss", 0xe0584f}, {"person_delete", 0xe0584f},
        {"document_dismiss", 0xe0584f}, {"sign_out", 0xe0584f},
        {"puzzle_piece", 0x4caf50}, {"checkmark", 0x4caf50}, {"document_add", 0x4caf50}, {"cube_add", 0x4caf50},
        {"cube_multiple", 0x4caf50},
        {"ticket_diagonal", 0xd6589b},
        {"apps_list", 0x3b8eea}, {"search", 0x3b8eea}, {"home", 0x3b8eea}, {"person_info", 0x3b8eea},
        {"arrow_left", 0x3b8eea}, {"arrow_right", 0x3b8eea}, {"arrow_up", 0x3b8eea}, {"arrow_upload", 0x3b8eea},
        {"arrow_import", 0x3b8eea}, {"cloud_arrow_down", 0x3b8eea}, {"copy", 0x3b8eea}, {"copy_add", 0x3b8eea},
        {"eye", 0x3b8eea}, {"speaker_2", 0x3b8eea}, {"pause", 0x3b8eea}, {"contact_card", 0x3b8eea},
        {"history", 0x9b6bdf}, {"camera", 0x9b6bdf},
        {"box", 0xc27c3a}, {"clipboard_paste", 0xc27c3a},
        {"database_warning", 0xe8912d}, {"database_arrow_right", 0xe8912d},
        {"lock_closed", 0xd9a521}, {"flash", 0xd9a521}, {"folder_add", 0xd9a521}, {"rename", 0xd9a521},
        {"alert", 0xd9a521}, {"app_folder", 0xd9a521}, {"ribbon", 0xd9a521},
        {"power", 0xe0584f}, {"delete", 0xe0584f}, {"group_dismiss", 0xe0584f},
        {"door_arrow_right", 0x4caf50}, {"arrow_clockwise", 0x4caf50}, {"arrow_download", 0x4caf50},
        {"cube_link", 0x4caf50}, {"cube", 0x4caf50}, {"group", 0x4caf50}, {"play", 0x4caf50},
        {"circle_small_filled", 0x4caf50},
    };
    return accents.value(name.toString(), 0);
}

QColor TintForMode(QIcon::Mode mode, QRgb accent) {
    const QPalette palette = QGuiApplication::palette();
    switch (mode) {
    case QIcon::Disabled: return palette.color(QPalette::Disabled, QPalette::WindowText);
    case QIcon::Selected: return palette.color(QPalette::Active, QPalette::HighlightedText);
    default: break;
    }
    if (accent == 0)
        return palette.color(QPalette::Active, QPalette::WindowText);
    const QColor color = QColor::fromRgb(accent);
    return palette.color(QPalette::Window).lightness() < 128 ? color.lighter(130) : color;
}

class FluentIconEngine : public QIconEngine {
public:
    FluentIconEngine(const QString &name, const QString &path) : mPath(path), mAccent(AccentFor(name)), mRenderer(std::make_shared<QSvgRenderer>(path)) {}

    QIconEngine *clone() const override { return new FluentIconEngine(*this); }
    QString key() const override { return QStringLiteral("NoobWarriorFluentIcon"); }
    bool isNull() override { return !mRenderer->isValid(); }

    QSize actualSize(const QSize &size, QIcon::Mode, QIcon::State) override {
        const int side = std::min(size.width(), size.height());
        return {side, side};
    }

    QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override {
        return {{16, 16}, {20, 20}, {24, 24}, {32, 32}, {48, 48}};
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State, qreal scale) override {
        const int side = std::min(size.width(), size.height());
        if (side <= 0 || !mRenderer->isValid())
            return {};
        const int pixels = static_cast<int>(std::lround(side * scale));
        const QColor tint = TintForMode(mode, mAccent);
        const QString cacheKey = QStringLiteral("nwfluent:%1:%2:%3").arg(mPath).arg(pixels).arg(tint.rgba());

        QPixmap result;
        if (!QPixmapCache::find(cacheKey, &result)) {
            QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            mRenderer->render(&painter, QRectF(0, 0, pixels, pixels));
            painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            painter.fillRect(image.rect(), tint);
            painter.end();
            result = QPixmap::fromImage(std::move(image));
            QPixmapCache::insert(cacheKey, result);
        }
        result.setDevicePixelRatio(scale);
        return result;
    }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal scale = painter->device() != nullptr ? painter->device()->devicePixelRatioF() : 1.0;
        const QPixmap pm = scaledPixmap(rect.size(), mode, state, scale);
        const QSize logical = pm.deviceIndependentSize().toSize();
        painter->drawPixmap(QRect(rect.x() + (rect.width() - logical.width()) / 2,
                                  rect.y() + (rect.height() - logical.height()) / 2,
                                  logical.width(), logical.height()), pm);
    }

private:
    QString mPath;
    QRgb mAccent;
    std::shared_ptr<QSvgRenderer> mRenderer;
};
}

QIcon FluentIcon(const QString &name) {
    return QIcon(new FluentIconEngine(name, QStringLiteral(":/images/fluent/%1.svg").arg(name)));
}
}
