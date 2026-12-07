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
// File: Backend.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Rasterizer backends. "software" is a multithreaded CPU rasterizer that works
//              everywhere; "opengl" renders offscreen on the GPU (WGL on Windows, EGL on Linux and
//              Android). Both shade identically, so either can stand in for the other.
#pragma once
#include <NoobWarrior/Render/Scene.h>

#include <memory>
#include <string>

namespace NoobWarrior::Render {
enum class BackendType { Auto, Software, OpenGL };

const char *BackendTypeName(BackendType type);
BackendType ParseBackendType(const std::string &name);

// A backend is not thread-safe, and the OpenGL one is bound to the thread that created it: create
// it on the thread that will render with it.
class Backend {
public:
    virtual ~Backend() = default;
    virtual BackendType GetType() const = 0;
    // Human-readable, e.g. the GL renderer string. For logs and the SDK status bar.
    virtual std::string Describe() const = 0;

    // Draws the scene into a width x height image. The background is composited after drawing,
    // so a transparent background leaves alpha in the result.
    virtual bool Draw(const Scene &scene, const Camera &camera, int width, int height, Image &out, std::string *error) = 0;
};

std::unique_ptr<Backend> CreateSoftwareBackend(int threads = 0);
// Null when no GPU context can be created here; *error says why.
std::unique_ptr<Backend> CreateOpenGlBackend(std::string *error = nullptr);
// Auto tries OpenGL and falls back to software.
std::unique_ptr<Backend> CreateBackend(BackendType type, std::string *error = nullptr);

// Shared by the backends: lays the background under a drawn image with straight alpha.
void CompositeBackground(Image &image, const Background &background);
}
