# Rendering
noobWarrior draws its own pictures of avatars, places, models and catalog items. They show up in the avatar editor's preview, as headshots and full-body pictures, as thumbnails for assets that have none, and in the SDK's 3D preview. Nothing here needs an engine to be running. Everything lives in `Core/Source/Render/` and `Core/Include/NoobWarrior/Render/`.

# The pieces
| File | What it does |
| --- | --- |
| `Math.h` | `Vector3`, `Matrix3`, `CFrame`, `Color3` and the rest, named after their Roblox counterparts. Coordinates are Roblox's: +Y up, an object's front is -Z. |
| `Image` | RGBA8 images. stb_image decodes PNG, JPEG, BMP, TGA and GIF, there is a DXT1/3/5 reader for engine `.dds` files and for KTX 1.1 (the container Roblox's asset delivery serves textures in, so many stored image assets are KTX), and zlib encodes PNGs. |
| `Mesh` | The Roblox mesh formats and the primitive shapes. |
| `Scene` | What a backend draws: meshes with materials, lighting, a background, the place's saved camera and a pivot. Also holds the thumbnail camera. |
| `Backend` | The software and OpenGL rasterizers. |
| `AssetSource`, `ResourceCache` | Where asset bytes come from, and a per-render cache of decoded meshes and images. |
| `SceneBuilder` | Turns a `RobloxFile` tree into a scene. |
| `Avatar` | Builds an R6 or R15 character from an avatar description. |
| `Renderer` | The entry points: `RenderFile`, `RenderAsset`, `RenderAvatar`, with supersampling and camera choice. |
| `RenderService` | The Core service: a worker thread, a render cache and automatic thumbnails. |

# Backends
`render.backend` chooses between `software`, `opengl` and `auto`. Auto tries OpenGL first and falls back to software.

- **software** is a multithreaded scanline rasterizer that splits the image into bands of rows, one per thread, so no two threads touch the same pixel. Interpolation is perspective-correct. Translucent triangles are sorted back to front and blended after the opaque ones.
- **opengl** renders into an offscreen framebuffer. On Windows it creates a context with WGL and a hidden window. On Linux and Android it uses an EGL pbuffer, loading `libEGL` at runtime so a machine without it still starts. macOS has no GPU path. The GL entry points are loaded by hand (`NW_GL_FUNCS`), so there is no loader dependency. It asks for OpenGL 3.3 core, or GLES 3.0 on Android.

Both shade the same way, and `SoftwareBackend::Shade` and the fragment shader in `OpenGlBackend.cpp` must stay term-for-term identical. The `Render.BackendsAgree` test compares them. A backend is not thread-safe, and the OpenGL one belongs to the thread that created it.

Supersampling (`render.supersample`, default 2) renders the image larger and box-filters it down, weighting by alpha so transparent edges don't darken.

# Threads
Rendering runs on `RenderService`'s worker thread, but SQLite connections belong to the event loop. So the worker never reads a database. Every asset it needs goes through a fetch channel to whichever thread is servicing the job:

- `RunAsync` posts each fetch to the event loop and calls `done` there. The HTTP handlers, LHP's `send_rendered_avatar` and the SDK viewer use it.
- `Run` blocks, answering the job's fetches on the calling thread while it waits. The Luau `render` library and `EmuDb:RenderThumbnailForAsset` use it. On the event loop it also answers fetches for async jobs queued ahead of it, which would otherwise wait on a loop that is blocked.

Never call `Run` from the worker itself. Engine content is plain files, so the worker reads those directly.

# Building scenes
`SceneBuilder` reads properties by their serialized names (`size`, `Color3uint8`, `shape`), because that is what files store. For a place, only `Workspace` is drawn. The scene also picks up `Lighting` (ambient colours, brightness and the sun's position from `ClockTime`) and the first `Camera` in `Workspace`.

| Content | Drawn as |
| --- | --- |
| Part | Block, ball (sized by the smallest dimension), cylinder along X, wedge or corner wedge. |
| SpecialMesh | `FileMesh` uses mesh units in studs times `Scale`. The other mesh types are primitives sized by `size * Scale`. |
| Head mesh type | A cylinder that rolls over into a quarter-circle fillet, `2 * 0.48125 * min(X, Z)` wide, or a plain cylinder when more than 2.83 times taller than wide. These numbers come from Vanadium's `Geometry/Shapes.cpp`. |
| MeshPart | The mesh's bounding box stretched to `Size`. A texture is painted over the part's colour. |
| Decal, Texture | Projected onto the faces of the part's mesh that point the decal's way, lifted 0.01 studs off the surface. A Texture tiles by `StudsPerTileU/V`. |
| Surfaces | Studs, inlets, weld/glue and universal on plain blocks (not trusses). Each face is a separate quad that tiles a section of the engine's `PlatformContent/pc/textures/studs.dds`. That atlas is four 128x512 sections, each 2 studs wide and 8 tall, applied as a x2 detail multiply. Without an engine, an atlas is drawn in code. |
| Hinge, Motor | A yellow 0.4x1x0.4 peg standing out of the face, and a grey 0.8x0.3x0.8 disc under it for motors. |
| R6 body parts | A plain block named `Torso`, `Left Arm`, `Right Arm`, `Left Leg` or `Right Leg` whose Model has a Humanoid is drawn with the engine's bevelled body mesh (every edge bevelled 0.065 studs at the R6 size) and shows no surfaces. |

Terrain, unions and negates (CSG) are skipped, and so are meshes that fail to load. Meshes with bones are drawn in their bind pose.

# Mesh formats
`Meshes::Parse` reads every version in the [FileMesh spec](https://devforum.roblox.com/t/roblox-filemesh-format-specification/326114). For 1.00 and 1.01, V is flipped and 1.00 is halved. For 2.00, 36 and 40 byte vertices. For 3.xx and later, only the first LOD's faces are kept. For 4.xx and 5.00, the skinning data is skipped. For 6.00 and 7.00, the `COREMESH` and `LODS` chunks are read. A 7.00 `COREMESH` version 2 is Draco-compressed and is refused, which is why most dynamic heads don't draw.

# The thumbnail camera
`Cameras::Thumbnail` places the camera the way ThumbnailGenerator did ([devforum](https://devforum.roblox.com/t/how-does-the-thumbnailgenerator-service-set-the-cameras-positionangle-relative-to-a-models-size/2862899/3)). The orientation is fixed at (-23.927, -153.659, 0) for content facing -Z, or (-23.927, 26.341, 0) for content facing +Z. The camera then backs off from the centre of the extents by Studio's zoom-to-extents distance, `(|size| / 2) / tan(fov / 2)`, with a 70 degree field of view. Which way content faces comes from its `HumanoidRootPart`, `Torso` or `UpperTorso`, then `WorldPivotData`, then its first part. Roblox's own thumbnail mannequins face +Z with an identity pivot, which is why the body parts come first.

Avatar headshots are a different shot (`Cameras::Headshot`), matching the ones in that thread. The camera faces the head from just above (8 degrees) and is framed on the head alone. The head spans about 85% of the frame, so hats can run off the top and the shoulders show at the bottom.

Thumbnails are lit from above the camera and a little to its left, whichever way the subject faces (`Lighting::FollowsCamera`). A place keeps its own sun.

# Avatars
`AvatarDescription` comes from the avatar-fetch JSON (`AvatarAppearance::BuildAvatarFetchJsonForUser`) or from the avatar editor's JSON. Each worn asset is classified by what it contains, not by its asset type:

- An Accessory, Hat or Accoutrement is worn. It goes on the body attachment matching one of its Handle's attachments, or for a legacy hat at `Head * (0, Head.Size.Y / 2, 0) * AttachmentPoint:Inverse()`.
- A Tool is held in the right hand, with the arm raised and the RightGrip weld (`C0 = (0, -Size.Y / 2, 0) * Angles(-pi/2, 0, 0)`, `C1 = Grip`).
- A Shirt or Pants is mapped onto the body with the classic 585x559 template. Pants go under the shirt on the torso. A ShirtGraphic is a decal on the front of the torso.
- A Decal is the face, and a SpecialMesh is the head.
- CharacterMesh objects replace R6 limbs. The MeshParts in `R15ArtistIntent` (or `R15Fixed`) replace R15 parts, which are then put together by matching their rig attachments, starting from the lower torso.

The R6 body attachment positions are the ones Roblox's mannequin carries (`content/models/Thumbnails/Mannequins/R6.rbxmx`). The blocky R15 body has the R6 silhouette cut into segments, scaled by the height, width, depth and head scales. Proportion and body type are not applied. The default face is `rbxasset://textures/face.png`. Without an engine, one is drawn in code.

# Engine content
`rbxasset://` paths and the surface atlas come from an engine's `content` folder. Set it with `render.content_dir`, or leave that empty to use the newest installed engine that has `content/textures/face.png`.

# Where pictures are used
| Where | What |
| --- | --- |
| `/emu-thumbnail` | Headshot and avatar types for an account with no stored picture. Assets that have no thumbnail and are a renderable type (places, models, packages, meshes, accessories, gear, heads). |
| `GET /emu/v1/render/avatar` | `userId`, `view=full` or `headshot`, `size`. Without `userId`, the signed-in user. |
| `POST /emu/v1/render/avatar` | The avatar editor's unsaved state. Signed-in users only. |
| `GET /emu/v1/render/asset` | `id`, `size`. |
| `/v1/avatar/render` | The same POST, as a Lua page, for the master server. Uses `send_rendered_avatar`, so it renders off the event loop like the native route. |
| `/fed/v1/headshot` | The master server's public headshot endpoint. Renders on demand through `send_rendered_avatar` when an account has no stored headshot and `emu.auth.enable_custom_pfp` is off. |

Renders are cached in memory by appearance, view and size. An avatar's cache key includes everything that changes the picture, so saving never serves a stale one.

# Automatic thumbnails
`EmuDb::AttachBlobHashToAsset` calls a process-wide hook that `RenderService` installs. When `render.auto_thumbnails` is on and the asset is a renderable type with no thumbnail, the service renders one and stores it as the asset's autogenerated thumbnail. A place also gets a 768x432 carousel picture through its saved camera. The work is deferred to the next event-loop turn, and only writes made on the event loop count: background writers like the asset enricher fetch Roblox's own thumbnails. Before writing, the database is checked to still be open (`EmuDb::GetLifetimeToken`) and to allow runtime writes.

# Tools
`noobwarrior-render` (target `NoobWarrior.RenderTool`, built only when named) renders without starting Core:

```sh
cmake --build build --target NoobWarrior.RenderTool
./build/RenderTool/noobwarrior-render --content <engine>/content place.rbxl out.png
./build/RenderTool/noobwarrior-render --db items.nwdb --view headshot avatar:editor.json head.png
./build/RenderTool/noobwarrior-render --db items.nwdb asset:1028826 hat.png
./build/RenderTool/noobwarrior-render image:<engine>/PlatformContent/pc/textures/studs.dds studs.png
```

In the SDK, Tools > Preview Roblox File shows a 3D view beside the explorer, and it re-renders after edits. Saved assets get Preview in 3D and Render Thumbnail buttons.
