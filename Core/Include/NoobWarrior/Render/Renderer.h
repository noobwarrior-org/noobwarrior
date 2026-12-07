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
// File: Renderer.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: The renderer's front door: render a place or model file, an asset by id, or an
//              avatar, with supersampling and the thumbnail camera taken care of. Everything here
//              is synchronous and runs on the calling thread with the backend it is handed.
#pragma once
#include <NoobWarrior/Render/AssetSource.h>
#include <NoobWarrior/Render/Avatar.h>
#include <NoobWarrior/Render/Backend.h>

#include <optional>
#include <string>

namespace NoobWarrior::Render {
enum class CameraMode {
    Thumbnail, // ThumbnailGenerator placement
    Saved,     // the place's own Workspace.CurrentCamera, falling back to Thumbnail
};

struct RenderOptions {
    int Width {420};
    int Height {420};
    // Rendered at this many times the size and filtered down, for antialiasing.
    int Supersample {2};
    CameraMode Camera {CameraMode::Thumbnail};
    // Overrides the background a scene chose: true forces transparent, false forces the sky.
    std::optional<bool> TransparentBackground;
    // Set to draw from a fixed camera instead (interactive previews).
    std::optional<Render::Camera> CameraOverride;
};

struct RenderResult {
    bool Ok {false};
    Image Picture;
    std::string Error;
    std::vector<std::string> Missing; // content that could not be loaded
};

Camera ChooseCamera(const Scene &scene, const RenderOptions &options);
RenderResult RenderScene(Backend &backend, const Scene &scene, const RenderOptions &options);

// A place (.rbxl/.rbxlx), model (.rbxm/.rbxmx) or mesh file's bytes.
bool BuildFileScene(const Bytes &data, ResourceCache &resources, Scene &scene, std::string *error);
RenderResult RenderFile(Backend &backend, const Bytes &data, AssetSource &source, const RenderOptions &options);

// An asset by id, framed like a catalog thumbnail: clothing, faces and body parts are worn by a
// grey mannequin, meshes and models are drawn on their own, images are returned resized.
bool BuildAssetScene(int64_t assetId, ResourceCache &resources, Scene &scene, std::string *error);
RenderResult RenderAsset(Backend &backend, int64_t assetId, AssetSource &source, const RenderOptions &options);

RenderResult RenderAvatar(Backend &backend, const AvatarDescription &avatar, AvatarView view, AssetSource &source,
                          const RenderOptions &options);
std::string SerializeAvatarSceneJson(const AvatarDescription &avatar, AssetSource &source, std::string *error = nullptr);
}
