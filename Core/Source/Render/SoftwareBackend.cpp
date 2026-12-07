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
// File: SoftwareBackend.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: CPU rasterizer. Triangles are set up once, then each thread fills its own band of
//              rows, so no two threads ever touch the same pixel. Shading matches OpenGlBackend's
//              fragment shader term for term.
#include <NoobWarrior/Render/Backend.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>

using namespace NoobWarrior::Render;

namespace {
constexpr int kAttrs = 11; // normal xyz, world xyz, uv, rgb
constexpr float kInv255 = 1.0f / 255.0f;

struct ClipVertex {
    Vector4 Clip;
    float Attr[kAttrs];
};

struct ItemInfo {
    bool HasTexture {false};
    bool HasVertexColor {false};
    bool Unlit {false};
    bool Translucent {false};
};

struct ScreenTriangle {
    int MinX, MaxX, MinY, MaxY;
    float X[3], Y[3], Z[3], InvW[3];
    float InvArea;
    float Dl0Dx, Dl1Dx;
    float Attr[3][kAttrs]; // already divided by w
    float Flip;            // -1 when the triangle faces away, for two-sided lighting
    float SortKey;
    int Item;
};

struct Sampler {
    const Image *Tex;
    bool Tile;

    void Sample(float u, float v, float out[4]) const {
        const int w = Tex->Width, h = Tex->Height;
        const float x = u * w - 0.5f, y = v * h - 0.5f;
        const float fx = std::floor(x), fy = std::floor(y);
        const float tx = x - fx, ty = y - fy;
        int ix0 = static_cast<int>(fx), iy0 = static_cast<int>(fy);
        int ix1, iy1;
        if (Tile) {
            ix0 %= w; if (ix0 < 0) ix0 += w;
            iy0 %= h; if (iy0 < 0) iy0 += h;
            ix1 = (ix0 + 1 == w) ? 0 : ix0 + 1;
            iy1 = (iy0 + 1 == h) ? 0 : iy0 + 1;
        } else {
            ix1 = std::clamp(ix0 + 1, 0, w - 1);
            ix0 = std::clamp(ix0, 0, w - 1);
            iy1 = std::clamp(iy0 + 1, 0, h - 1);
            iy0 = std::clamp(iy0, 0, h - 1);
        }
        const uint8_t *row0 = Tex->Pixels.data() + static_cast<size_t>(iy0) * w * 4;
        const uint8_t *row1 = Tex->Pixels.data() + static_cast<size_t>(iy1) * w * 4;
        const uint8_t *a = row0 + ix0 * 4, *b = row0 + ix1 * 4;
        const uint8_t *c = row1 + ix0 * 4, *d = row1 + ix1 * 4;
        for (int k = 0; k < 4; ++k) {
            const float top = a[k] + (b[k] - a[k]) * tx;
            const float bot = c[k] + (d[k] - c[k]) * tx;
            out[k] = (top + (bot - top) * ty) * kInv255;
        }
    }
};

bool BoundsOutsideFrustum(const Region3 &bounds, const Matrix4 &mvp) {
    if (!bounds.Valid())
        return false;
    int allOut = 0x3F;
    for (int i = 0; i < 8; ++i) {
        const Vector4 p = mvp * Vector4 {(i & 1) ? bounds.Max.X : bounds.Min.X,
                                         (i & 2) ? bounds.Max.Y : bounds.Min.Y,
                                         (i & 4) ? bounds.Max.Z : bounds.Min.Z, 1.0f};
        int code = 0;
        if (p.X < -p.W) code |= 1;
        if (p.X >  p.W) code |= 2;
        if (p.Y < -p.W) code |= 4;
        if (p.Y >  p.W) code |= 8;
        if (p.Z < -p.W) code |= 16;
        if (p.Z >  p.W) code |= 32;
        allOut &= code;
        if (allOut == 0)
            return false;
    }
    return true;
}

// Clip against the near plane only (z >= -w); the rasterizer clamps to the screen, and nothing
// behind the camera can reach it once this has run.
int ClipNear(const ClipVertex in[3], ClipVertex out[4]) {
    int count = 0;
    for (int i = 0; i < 3; ++i) {
        const ClipVertex &a = in[i], &b = in[(i + 1) % 3];
        const float da = a.Clip.Z + a.Clip.W, db = b.Clip.Z + b.Clip.W;
        if (da >= 0)
            out[count++] = a;
        if ((da >= 0) != (db >= 0)) {
            const float t = da / (da - db);
            ClipVertex &v = out[count++];
            v.Clip = {a.Clip.X + (b.Clip.X - a.Clip.X) * t, a.Clip.Y + (b.Clip.Y - a.Clip.Y) * t,
                      a.Clip.Z + (b.Clip.Z - a.Clip.Z) * t, a.Clip.W + (b.Clip.W - a.Clip.W) * t};
            for (int k = 0; k < kAttrs; ++k)
                v.Attr[k] = a.Attr[k] + (b.Attr[k] - a.Attr[k]) * t;
        }
    }
    return count;
}

class SoftwareBackend : public Backend {
public:
    explicit SoftwareBackend(int threads) : mThreads(threads) {}

    ~SoftwareBackend() override {
        if (!mPool.empty()) {
            {
                std::lock_guard lock(mPoolMutex);
                mPoolStop = true;
            }
            mPoolCv.notify_all();
            for (std::thread &t : mPool)
                if (t.joinable())
                    t.join();
        }
    }

    BackendType GetType() const override { return BackendType::Software; }
    std::string Describe() const override {
        return "software (" + std::to_string(ThreadCount()) + " threads)";
    }

    bool Draw(const Scene &scene, const Camera &camera, int width, int height, Image &out, std::string *error) override {
        if (width <= 0 || height <= 0 || width > 8192 || height > 8192) {
            if (error) *error = "bad image size";
            return false;
        }
        PruneTranslucencyCache();

        const Matrix4 view = Matrix4::FromCFrame(camera.CFrame.Inverse());
        const Matrix4 proj = Matrix4::Perspective(Radians(camera.FieldOfView), static_cast<float>(width) / height, camera.Near, camera.Far);
        const Matrix4 viewProj = proj * view;
        const Vector3 camPos = camera.CFrame.Position;
        const Vector3 sunDir = SunDirectionFor(scene.Lighting, camera);

        mOpaque.clear();
        mTranslucent.clear();
        mItemInfo.assign(scene.Items.size(), ItemInfo {});

        for (size_t itemIndex = 0; itemIndex < scene.Items.size(); ++itemIndex) {
            const DrawItem &item = scene.Items[itemIndex];
            if (!item.Mesh || item.Mesh->Empty() || item.Material.Transparency >= 0.999f)
                continue;
            const Matrix4 mvp = viewProj * item.World;
            const Mesh &mesh = *item.Mesh;
            if (BoundsOutsideFrustum(mesh.Bounds, mvp))
                continue;

            const Matrix3 normalMatrix = item.World.NormalMatrix();
            ItemInfo &info = mItemInfo[itemIndex];
            info.HasTexture = item.Material.Texture && !item.Material.Texture->Empty() && item.Material.Mode != TextureMode::None;
            info.Unlit = item.Material.Unlit;
            info.Translucent = ItemIsTranslucent(item.Material);

            mVerts.resize(mesh.Vertices.size());
            bool anyColor = false;
            for (size_t i = 0; i < mesh.Vertices.size(); ++i) {
                const Vertex &v = mesh.Vertices[i];
                ClipVertex &cv = mVerts[i];
                cv.Clip = mvp * Vector4 {v.Pos.X, v.Pos.Y, v.Pos.Z, 1};
                if (!info.Unlit) {
                    const Vector3 n = (normalMatrix * v.Normal).Unit();
                    const Vector3 w = item.World.PointToWorldSpace(v.Pos);
                    cv.Attr[0] = n.X; cv.Attr[1] = n.Y; cv.Attr[2] = n.Z;
                    cv.Attr[3] = w.X; cv.Attr[4] = w.Y; cv.Attr[5] = w.Z;
                } else {
                    cv.Attr[0] = cv.Attr[1] = cv.Attr[2] = 0.0f;
                    cv.Attr[3] = cv.Attr[4] = cv.Attr[5] = 0.0f;
                }
                cv.Attr[6] = v.Uv.X;
                cv.Attr[7] = v.Uv.Y;
                if (v.Rgba[0] != 255 || v.Rgba[1] != 255 || v.Rgba[2] != 255)
                    anyColor = true;
                cv.Attr[8] = v.Rgba[0] * kInv255;
                cv.Attr[9] = v.Rgba[1] * kInv255;
                cv.Attr[10] = v.Rgba[2] * kInv255;
            }
            info.HasVertexColor = anyColor;

            auto &target = info.Translucent ? mTranslucent : mOpaque;
            for (size_t f = 0; f + 2 < mesh.Indices.size(); f += 3) {
                const ClipVertex &v0 = mVerts[mesh.Indices[f]];
                const ClipVertex &v1 = mVerts[mesh.Indices[f + 1]];
                const ClipVertex &v2 = mVerts[mesh.Indices[f + 2]];
                if ((v0.Clip.X < -v0.Clip.W && v1.Clip.X < -v1.Clip.W && v2.Clip.X < -v2.Clip.W) ||
                    (v0.Clip.X >  v0.Clip.W && v1.Clip.X >  v1.Clip.W && v2.Clip.X >  v2.Clip.W) ||
                    (v0.Clip.Y < -v0.Clip.W && v1.Clip.Y < -v1.Clip.W && v2.Clip.Y < -v2.Clip.W) ||
                    (v0.Clip.Y >  v0.Clip.W && v1.Clip.Y >  v1.Clip.W && v2.Clip.Y >  v2.Clip.W) ||
                    (v0.Clip.Z < -v0.Clip.W && v1.Clip.Z < -v1.Clip.W && v2.Clip.Z < -v2.Clip.W) ||
                    (v0.Clip.Z >  v0.Clip.W && v1.Clip.Z >  v1.Clip.W && v2.Clip.Z >  v2.Clip.W))
                    continue;

                float flip = 1.0f;
                if (!info.Unlit) {
                    const Vector3 avgN(v0.Attr[0] + v1.Attr[0] + v2.Attr[0],
                                       v0.Attr[1] + v1.Attr[1] + v2.Attr[1],
                                       v0.Attr[2] + v1.Attr[2] + v2.Attr[2]);
                    const Vector3 centroid((v0.Attr[3] + v1.Attr[3] + v2.Attr[3]) * (1.0f / 3.0f),
                                           (v0.Attr[4] + v1.Attr[4] + v2.Attr[4]) * (1.0f / 3.0f),
                                           (v0.Attr[5] + v1.Attr[5] + v2.Attr[5]) * (1.0f / 3.0f));
                    flip = avgN.Dot(camPos - centroid) < 0 ? -1.0f : 1.0f;
                }

                const ClipVertex tri[3] = {v0, v1, v2};
                ClipVertex poly[4];
                const int count = ClipNear(tri, poly);
                for (int k = 1; k + 1 < count; ++k) {
                    const ClipVertex *pv[3] = {&poly[0], &poly[k], &poly[k + 1]};
                    ScreenTriangle st;
                    float keySum = 0;
                    for (int j = 0; j < 3; ++j) {
                        const float invW = 1.0f / std::max(pv[j]->Clip.W, 1e-6f);
                        st.X[j] = (pv[j]->Clip.X * invW * 0.5f + 0.5f) * width;
                        st.Y[j] = (0.5f - pv[j]->Clip.Y * invW * 0.5f) * height;
                        st.Z[j] = pv[j]->Clip.Z * invW;
                        st.InvW[j] = invW;
                        for (int a = 0; a < kAttrs; ++a)
                            st.Attr[j][a] = pv[j]->Attr[a] * invW;
                        keySum += pv[j]->Clip.W;
                    }
                    const float area = (st.X[1] - st.X[0]) * (st.Y[2] - st.Y[0]) - (st.Y[1] - st.Y[0]) * (st.X[2] - st.X[0]);
                    if (std::abs(area) < 1e-9f)
                        continue;
                    const float minXf = std::min({st.X[0], st.X[1], st.X[2]});
                    const float maxXf = std::max({st.X[0], st.X[1], st.X[2]});
                    const float minYf = std::min({st.Y[0], st.Y[1], st.Y[2]});
                    const float maxYf = std::max({st.Y[0], st.Y[1], st.Y[2]});
                    st.MinX = std::max(0, static_cast<int>(std::floor(minXf)));
                    st.MaxX = std::min(width - 1, static_cast<int>(std::ceil(maxXf)));
                    st.MinY = std::max(0, static_cast<int>(std::floor(minYf)));
                    st.MaxY = std::min(height - 1, static_cast<int>(std::ceil(maxYf)));
                    if (st.MinX > st.MaxX || st.MinY > st.MaxY)
                        continue;
                    st.InvArea = 1.0f / area;
                    st.Dl0Dx = (st.Y[1] - st.Y[2]) * st.InvArea;
                    st.Dl1Dx = (st.Y[2] - st.Y[0]) * st.InvArea;
                    st.Flip = flip;
                    st.SortKey = keySum;
                    st.Item = static_cast<int>(itemIndex);
                    target.push_back(st);
                }
            }
        }
        std::stable_sort(mTranslucent.begin(), mTranslucent.end(),
                         [](const ScreenTriangle &a, const ScreenTriangle &b) { return a.SortKey > b.SortKey; });

        const size_t pixelCount = static_cast<size_t>(width) * height;
        mFrameColor.resize(pixelCount * 4);
        mFrameDepth.resize(pixelCount);
        out = Image(width, height);

        const int threads = std::max(1, std::min(ThreadCount(), height / 8));
        const int band = (height + threads - 1) / threads;
        const int numBands = (height + band - 1) / band;

        mOpaqueBins.resize(numBands);
        mTranslucentBins.resize(numBands);
        for (int b = 0; b < numBands; ++b) {
            mOpaqueBins[b].clear();
            mTranslucentBins[b].clear();
        }
        for (uint32_t i = 0; i < static_cast<uint32_t>(mOpaque.size()); ++i) {
            const int b0 = mOpaque[i].MinY / band;
            const int b1 = std::min(numBands - 1, mOpaque[i].MaxY / band);
            for (int b = b0; b <= b1; ++b)
                mOpaqueBins[b].push_back(i);
        }
        for (uint32_t i = 0; i < static_cast<uint32_t>(mTranslucent.size()); ++i) {
            const int b0 = mTranslucent[i].MinY / band;
            const int b1 = std::min(numBands - 1, mTranslucent[i].MaxY / band);
            for (int b = b0; b <= b1; ++b)
                mTranslucentBins[b].push_back(i);
        }

        BandJob job {&scene, &sunDir, &camPos, &out, width, height, band, numBands};
        if (numBands <= 1) {
            RunBand(job, 0);
        } else {
            EnsurePool(ThreadCount() - 1);
            {
                std::lock_guard lock(mPoolMutex);
                mCurrentJob = &job;
                mRemaining = numBands - 1;
                ++mGeneration;
            }
            mPoolCv.notify_all();
            RunBand(job, 0);
            std::unique_lock lock(mPoolMutex);
            mDoneCv.wait(lock, [this] { return mRemaining == 0; });
            mCurrentJob = nullptr;
        }
        return true;
    }

private:
    struct BandJob {
        const Scene *ScenePtr;
        const Vector3 *SunDir;
        const Vector3 *CamPos;
        Image *Out;
        int Width, Height, Band, NumBands;
    };

    int mThreads;
    std::vector<float> mFrameColor; // premultiplied RGBA
    std::vector<float> mFrameDepth;
    std::vector<ClipVertex> mVerts;
    std::vector<ItemInfo> mItemInfo;
    std::vector<ScreenTriangle> mOpaque, mTranslucent;
    std::vector<std::vector<uint32_t>> mOpaqueBins, mTranslucentBins;
    std::unordered_map<const Image *, std::pair<std::weak_ptr<const Image>, bool>> mTranslucencyCache;

    std::vector<std::thread> mPool;
    std::mutex mPoolMutex;
    std::condition_variable mPoolCv;
    std::condition_variable mDoneCv;
    const BandJob *mCurrentJob {nullptr};
    uint64_t mGeneration {0};
    int mRemaining {0};
    bool mPoolStop {false};

    int ThreadCount() const {
        if (mThreads > 0)
            return mThreads;
        return static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 1u, 16u));
    }

    void EnsurePool(int count) {
        if (static_cast<int>(mPool.size()) >= count)
            return;
        for (int i = static_cast<int>(mPool.size()); i < count; ++i) {
            const int bandIndex = i + 1;
            mPool.emplace_back([this, bandIndex] {
                uint64_t seen = 0;
                for (;;) {
                    const BandJob *job = nullptr;
                    {
                        std::unique_lock lock(mPoolMutex);
                        mPoolCv.wait(lock, [this, seen] { return mPoolStop || mGeneration != seen; });
                        if (mPoolStop)
                            break;
                        seen = mGeneration;
                        job = mCurrentJob;
                    }
                    if (job && bandIndex < job->NumBands) {
                        RunBand(*job, bandIndex);
                        std::lock_guard lock(mPoolMutex);
                        if (--mRemaining == 0)
                            mDoneCv.notify_one();
                    }
                }
            });
        }
    }

    void PruneTranslucencyCache() {
        for (auto it = mTranslucencyCache.begin(); it != mTranslucencyCache.end();) {
            if (it->second.first.expired())
                it = mTranslucencyCache.erase(it);
            else
                ++it;
        }
    }

    bool ItemIsTranslucent(const Material &mat) {
        if (mat.Transparency > 0.001f)
            return true;
        if (!mat.Texture || (mat.Mode != TextureMode::Multiply && mat.Mode != TextureMode::Decal))
            return false;
        auto it = mTranslucencyCache.find(mat.Texture.get());
        if (it != mTranslucencyCache.end() && !it->second.first.expired())
            return it->second.second;
        const bool translucent = mat.Texture->HasTranslucency();
        mTranslucencyCache[mat.Texture.get()] = {mat.Texture, translucent};
        return translucent;
    }

    void RunBand(const BandJob &job, int bandIndex) {
        const int y0 = bandIndex * job.Band;
        const int y1 = std::min(job.Height, y0 + job.Band);
        if (y0 >= y1)
            return;
        const size_t firstPx = static_cast<size_t>(y0) * job.Width;
        const size_t pxCount = static_cast<size_t>(y1 - y0) * job.Width;
        std::fill_n(mFrameColor.data() + firstPx * 4, pxCount * 4, 0.0f);
        std::fill_n(mFrameDepth.data() + firstPx, pxCount, std::numeric_limits<float>::infinity());

        const Scene &scene = *job.ScenePtr;
        const Vector3 &sunDir = *job.SunDir;
        const Vector3 &camPos = *job.CamPos;
        for (uint32_t idx : mOpaqueBins[bandIndex])
            Rasterize(mOpaque[idx], scene, mItemInfo[mOpaque[idx].Item], sunDir, camPos, job.Width, y0, y1, false);
        for (uint32_t idx : mTranslucentBins[bandIndex])
            Rasterize(mTranslucent[idx], scene, mItemInfo[mTranslucent[idx].Item], sunDir, camPos, job.Width, y0, y1, true);

        const Background &bg = scene.Background;
        Image &out = *job.Out;
        for (int y = y0; y < y1; ++y) {
            float bgc[3] {};
            uint8_t bg8[3] {};
            if (!bg.Transparent) {
                const float t = job.Height > 1 ? static_cast<float>(y) / (job.Height - 1) : 0.0f;
                const Color3 b = bg.Top.Lerp(bg.Bottom, t);
                bgc[0] = b.R * 255.0f; bgc[1] = b.G * 255.0f; bgc[2] = b.B * 255.0f;
                bg8[0] = static_cast<uint8_t>(std::clamp(bgc[0] + 0.5f, 0.0f, 255.0f));
                bg8[1] = static_cast<uint8_t>(std::clamp(bgc[1] + 0.5f, 0.0f, 255.0f));
                bg8[2] = static_cast<uint8_t>(std::clamp(bgc[2] + 0.5f, 0.0f, 255.0f));
            }
            const float *srcRow = &mFrameColor[static_cast<size_t>(y) * job.Width * 4];
            uint8_t *dstRow = out.At(0, y);
            for (int x = 0; x < job.Width; ++x) {
                const float *c = srcRow + x * 4;
                uint8_t *p = dstRow + x * 4;
                const float a = std::clamp(c[3], 0.0f, 1.0f);
                if (bg.Transparent) {
                    if (a >= 1.0f) {
                        p[0] = static_cast<uint8_t>(std::clamp(c[0], 0.0f, 1.0f) * 255.0f + 0.5f);
                        p[1] = static_cast<uint8_t>(std::clamp(c[1], 0.0f, 1.0f) * 255.0f + 0.5f);
                        p[2] = static_cast<uint8_t>(std::clamp(c[2], 0.0f, 1.0f) * 255.0f + 0.5f);
                        p[3] = 255;
                    } else if (a > 0.0f) {
                        const float invA = 1.0f / a;
                        p[0] = static_cast<uint8_t>(std::clamp(c[0] * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
                        p[1] = static_cast<uint8_t>(std::clamp(c[1] * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
                        p[2] = static_cast<uint8_t>(std::clamp(c[2] * invA, 0.0f, 1.0f) * 255.0f + 0.5f);
                        p[3] = static_cast<uint8_t>(a * 255.0f + 0.5f);
                    } else {
                        p[0] = p[1] = p[2] = p[3] = 0;
                    }
                } else {
                    if (a >= 1.0f) {
                        p[0] = static_cast<uint8_t>(std::clamp(c[0], 0.0f, 1.0f) * 255.0f + 0.5f);
                        p[1] = static_cast<uint8_t>(std::clamp(c[1], 0.0f, 1.0f) * 255.0f + 0.5f);
                        p[2] = static_cast<uint8_t>(std::clamp(c[2], 0.0f, 1.0f) * 255.0f + 0.5f);
                    } else if (a <= 0.0f) {
                        p[0] = bg8[0]; p[1] = bg8[1]; p[2] = bg8[2];
                    } else {
                        const float invA = 1.0f - a;
                        p[0] = static_cast<uint8_t>(std::clamp(c[0] * 255.0f + bgc[0] * invA + 0.5f, 0.0f, 255.0f));
                        p[1] = static_cast<uint8_t>(std::clamp(c[1] * 255.0f + bgc[1] * invA + 0.5f, 0.0f, 255.0f));
                        p[2] = static_cast<uint8_t>(std::clamp(c[2] * 255.0f + bgc[2] * invA + 0.5f, 0.0f, 255.0f));
                    }
                    p[3] = 255;
                }
            }
        }
    }

    static void Shade(const Material &mat, const ItemInfo &info, const Lighting &lighting, const Vector3 &sunDir,
                      const Vector3 &camPos, float flip, const float attr[kAttrs], float out[4]) {
        Color3 base = info.HasVertexColor ? (mat.Color * Color3(attr[8], attr[9], attr[10])) : mat.Color;
        // Vertex alpha is ignored: meshes in the wild store 0 there without meaning transparent.
        float alpha = 1.0f - mat.Transparency;
        if (info.HasTexture) {
            float t[4];
            Sampler {mat.Texture.get(), mat.Tile}.Sample(attr[6] * mat.UvScale.X + mat.UvOffset.X,
                                                         attr[7] * mat.UvScale.Y + mat.UvOffset.Y, t);
            if (mat.Mode == TextureMode::Overlay) {
                base = base.Lerp(Color3(t[0], t[1], t[2]), t[3]);
            } else if (mat.Mode == TextureMode::Surface) {
                base = base * Color3(t[0] * 2, t[1] * 2, t[2] * 2);
            } else {
                base = base * Color3(t[0], t[1], t[2]);
                alpha *= t[3];
            }
        }
        Color3 color = base;
        if (!info.Unlit) {
            const Vector3 n = Vector3(attr[0], attr[1], attr[2]).Unit() * flip;
            const float diffuse = std::max(n.Dot(sunDir), 0.0f);
            float spec = 0.0f;
            if (diffuse > 0.0f) {
                const Vector3 toEye = (camPos - Vector3(attr[3], attr[4], attr[5])).Unit();
                const Vector3 half = (toEye + sunDir).Unit();
                const float ndoth = n.Dot(half);
                if (ndoth > 0.0f) {
                    const float s2 = ndoth * ndoth;
                    const float s4 = s2 * s2;
                    const float s8 = s4 * s4;
                    spec = 0.12f * (s8 * s8) * s8;
                }
            }
            color = base * (lighting.Ambient + lighting.SunColor * diffuse) + Color3(spec, spec, spec);
        }
        out[0] = std::min(color.R, 1.0f);
        out[1] = std::min(color.G, 1.0f);
        out[2] = std::min(color.B, 1.0f);
        out[3] = std::clamp(alpha, 0.0f, 1.0f);
    }

    void Rasterize(const ScreenTriangle &st, const Scene &scene, const ItemInfo &info, const Vector3 &sunDir,
                   const Vector3 &camPos, int width, int bandY0, int bandY1, bool blend) {
        const int x0 = st.MinX, x1 = st.MaxX;
        const int y0 = std::max(bandY0, st.MinY);
        const int y1 = std::min(bandY1 - 1, st.MaxY);
        if (x0 > x1 || y0 > y1)
            return;

        const DrawItem &item = scene.Items[st.Item];
        const float px0 = x0 + 0.5f;
        const float x1_0 = st.X[1], y1_0 = st.Y[1], x2_0 = st.X[2], y2_0 = st.Y[2], x0_0 = st.X[0], y0_0 = st.Y[0];

        for (int y = y0; y <= y1; ++y) {
            const float py = y + 0.5f;
            float l0 = ((x1_0 - px0) * (y2_0 - py) - (y1_0 - py) * (x2_0 - px0)) * st.InvArea;
            float l1 = ((x2_0 - px0) * (y0_0 - py) - (y2_0 - py) * (x0_0 - px0)) * st.InvArea;
            const size_t rowBase = static_cast<size_t>(y) * width;
            bool entered = false;

            for (int x = x0; x <= x1; ++x, l0 += st.Dl0Dx, l1 += st.Dl1Dx) {
                const float l2 = 1.0f - l0 - l1;
                if (l0 < 0.0f || l1 < 0.0f || l2 < 0.0f) {
                    if (entered)
                        break;
                    continue;
                }
                entered = true;
                const float z = l0 * st.Z[0] + l1 * st.Z[1] + l2 * st.Z[2];
                if (z < -1.0f || z > 1.0f)
                    continue;
                const size_t idx = rowBase + x;
                float &depth = mFrameDepth[idx];
                if (blend ? z > depth : z >= depth)
                    continue;

                const float w = 1.0f / (l0 * st.InvW[0] + l1 * st.InvW[1] + l2 * st.InvW[2]);
                float attr[kAttrs];
                if (!info.Unlit) {
                    for (int a = 0; a < 6; ++a)
                        attr[a] = (l0 * st.Attr[0][a] + l1 * st.Attr[1][a] + l2 * st.Attr[2][a]) * w;
                }
                if (info.HasTexture) {
                    attr[6] = (l0 * st.Attr[0][6] + l1 * st.Attr[1][6] + l2 * st.Attr[2][6]) * w;
                    attr[7] = (l0 * st.Attr[0][7] + l1 * st.Attr[1][7] + l2 * st.Attr[2][7]) * w;
                }
                if (info.HasVertexColor) {
                    attr[8] = (l0 * st.Attr[0][8] + l1 * st.Attr[1][8] + l2 * st.Attr[2][8]) * w;
                    attr[9] = (l0 * st.Attr[0][9] + l1 * st.Attr[1][9] + l2 * st.Attr[2][9]) * w;
                    attr[10] = (l0 * st.Attr[0][10] + l1 * st.Attr[1][10] + l2 * st.Attr[2][10]) * w;
                }

                float c[4];
                Shade(item.Material, info, scene.Lighting, sunDir, camPos, st.Flip, attr, c);
                float *dst = &mFrameColor[idx * 4];
                if (!blend) {
                    // Cutout for opaque textures that still carry a few transparent texels.
                    if (c[3] < 0.5f)
                        continue;
                    dst[0] = c[0]; dst[1] = c[1]; dst[2] = c[2]; dst[3] = 1.0f;
                    depth = z;
                } else {
                    if (c[3] < 0.004f)
                        continue;
                    const float a = c[3];
                    const float invA = 1.0f - a;
                    dst[0] = c[0] * a + dst[0] * invA;
                    dst[1] = c[1] * a + dst[1] * invA;
                    dst[2] = c[2] * a + dst[2] * invA;
                    dst[3] = a + dst[3] * invA;
                }
            }
        }
    }
};
}

std::unique_ptr<Backend> NoobWarrior::Render::CreateSoftwareBackend(int threads) {
    return std::make_unique<SoftwareBackend>(threads);
}
