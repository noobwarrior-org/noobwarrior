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
// File: Mesh.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Roblox mesh decoding and primitive shape generation.
#include <NoobWarrior/Render/Mesh.h>

#include <draco/compression/decode.h>
#include <draco/mesh/mesh.h>

#include <cstdlib>
#include <cstring>
#include <string_view>

using namespace NoobWarrior::Render;

void Mesh::ComputeBounds() {
    Bounds = {};
    for (const Vertex &v : Vertices)
        Bounds.Add(v.Pos);
}

namespace {
struct Reader {
    const unsigned char *Data;
    size_t Size;
    size_t Offset {0};
    bool Ok {true};

    bool Has(size_t n) const { return Ok && Offset + n <= Size; }
    template <typename T>
    T Read() {
        T v {};
        if (!Has(sizeof(T))) {
            Ok = false;
            return v;
        }
        std::memcpy(&v, Data + Offset, sizeof(T));
        Offset += sizeof(T);
        return v;
    }
    void Skip(size_t n) {
        if (!Has(n)) {
            Ok = false;
            return;
        }
        Offset += n;
    }
};

bool Fail(std::string *error, const char *message) {
    if (error)
        *error = message;
    return false;
}

// The layout every binary version shares: position, normal, uv, then (when the vertex is big
// enough) a packed tangent and an RGBA tint.
bool ReadVertices(Reader &r, uint32_t count, size_t stride, Mesh &out) {
    if (stride < 32 || count > 10'000'000 || !r.Has(static_cast<size_t>(count) * stride))
        return false;
    out.Vertices.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        const size_t start = r.Offset;
        Vertex &v = out.Vertices[i];
        v.Pos = {r.Read<float>(), r.Read<float>(), r.Read<float>()};
        v.Normal = {r.Read<float>(), r.Read<float>(), r.Read<float>()};
        // Binary meshes already put v = 0 at the top of the texture, which is what Vertex wants.
        v.Uv = {r.Read<float>(), r.Read<float>()};
        if (stride >= 40) {
            r.Skip(4);
            for (int c = 0; c < 4; ++c)
                v.Rgba[c] = r.Read<uint8_t>();
        }
        r.Offset = start + stride;
    }
    return r.Ok;
}

bool ReadFaces(Reader &r, uint32_t count, size_t stride, Mesh &out) {
    if (stride < 12 || count > 20'000'000 || !r.Has(static_cast<size_t>(count) * stride))
        return false;
    out.Indices.resize(static_cast<size_t>(count) * 3);
    for (uint32_t i = 0; i < count; ++i) {
        const size_t start = r.Offset;
        for (int k = 0; k < 3; ++k)
            out.Indices[i * 3 + k] = r.Read<uint32_t>();
        r.Offset = start + stride;
    }
    return r.Ok;
}

// Keeps only the faces of the highest-detail LOD: [lods[0], lods[1]).
void KeepFirstLod(Mesh &mesh, const std::vector<uint32_t> &lods) {
    if (lods.size() < 2)
        return;
    const size_t faceCount = mesh.Indices.size() / 3;
    const size_t begin = std::min<size_t>(lods[0], faceCount);
    const size_t end = std::min<size_t>(lods[1], faceCount);
    if (end <= begin)
        return;
    mesh.Indices = std::vector<uint32_t>(mesh.Indices.begin() + begin * 3, mesh.Indices.begin() + end * 3);
}

bool ParseText(std::string_view text, bool halfScale, Mesh &out, std::string *error) {
    // "version 1.0x\n<faces>\n[px,py,pz][nx,ny,nz][u,v,w]..." with three vertices per face.
    size_t pos = text.find('\n');
    if (pos == std::string_view::npos)
        return Fail(error, "truncated text mesh");
    pos = text.find('\n', pos + 1);
    if (pos == std::string_view::npos)
        return Fail(error, "truncated text mesh");

    std::vector<float> numbers;
    numbers.reserve(9 * 3 * 1024);
    std::string token;
    for (size_t i = pos + 1; i < text.size(); ++i) {
        const char c = text[i];
        if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E') {
            token.push_back(c);
            continue;
        }
        if (!token.empty()) {
            numbers.push_back(std::strtof(token.c_str(), nullptr));
            token.clear();
        }
    }
    if (!token.empty())
        numbers.push_back(std::strtof(token.c_str(), nullptr));

    const size_t vertexCount = (numbers.size() / 9 / 3) * 3;
    if (vertexCount == 0)
        return Fail(error, "text mesh has no faces");
    const float scale = halfScale ? 0.5f : 1.0f;
    out.Vertices.resize(vertexCount);
    out.Indices.resize(vertexCount);
    for (size_t i = 0; i < vertexCount; ++i) {
        const float *n = &numbers[i * 9];
        Vertex &v = out.Vertices[i];
        v.Pos = Vector3(n[0], n[1], n[2]) * scale;
        v.Normal = {n[3], n[4], n[5]};
        // The text format stores v bottom-up, unlike every binary version.
        v.Uv = {n[6], 1.0f - n[7]};
        out.Indices[i] = static_cast<uint32_t>(i);
    }
    return true;
}

bool DecodeDracoCoreMesh(const unsigned char *data, size_t size, Mesh &out, std::string *error) {
    draco::DecoderBuffer buffer;
    buffer.Init(reinterpret_cast<const char *>(data), size);
    draco::Decoder decoder;
    auto decoded = decoder.DecodeMeshFromBuffer(&buffer);
    if (!decoded.ok() || !decoded.value())
        return Fail(error, "Draco mesh decode failed");

    const draco::Mesh &dm = *decoded.value();
    const uint32_t numPoints = dm.num_points();
    const uint32_t numFaces = dm.num_faces();
    const draco::PointAttribute *posAttr = dm.GetNamedAttribute(draco::GeometryAttribute::POSITION);
    if (!posAttr || numPoints == 0 || numFaces == 0 || numPoints > 10'000'000 || numFaces > 20'000'000)
        return Fail(error, "Draco mesh has no geometry");

    const draco::PointAttribute *normAttr = dm.GetNamedAttribute(draco::GeometryAttribute::NORMAL);
    const draco::PointAttribute *uvAttr = dm.GetNamedAttribute(draco::GeometryAttribute::TEX_COORD);
    const draco::PointAttribute *colAttr = dm.GetNamedAttribute(draco::GeometryAttribute::COLOR);

    out.Vertices.resize(numPoints);
    for (uint32_t i = 0; i < numPoints; ++i) {
        const draco::PointIndex pi(i);
        Vertex &v = out.Vertices[i];
        float pos[3] {};
        posAttr->ConvertValue<float, 3>(posAttr->mapped_index(pi), pos);
        v.Pos = {pos[0], pos[1], pos[2]};
        if (normAttr) {
            float n[3] {};
            normAttr->ConvertValue<float, 3>(normAttr->mapped_index(pi), n);
            v.Normal = {n[0], n[1], n[2]};
        }
        if (uvAttr) {
            float uv[2] {};
            uvAttr->ConvertValue<float, 2>(uvAttr->mapped_index(pi), uv);
            v.Uv = {uv[0], uv[1]};
        }
        if (colAttr) {
            if (colAttr->data_type() == draco::DT_FLOAT32) {
                float c[4] {1.0f, 1.0f, 1.0f, 1.0f};
                const int comps = std::min<int>(4, colAttr->num_components());
                colAttr->ConvertValue<float>(colAttr->mapped_index(pi), comps, c);
                for (int k = 0; k < 4; ++k)
                    v.Rgba[k] = static_cast<uint8_t>(std::clamp(c[k] * 255.0f + 0.5f, 0.0f, 255.0f));
            } else {
                uint8_t c[4] {255, 255, 255, 255};
                const int comps = std::min<int>(4, colAttr->num_components());
                colAttr->ConvertValue<uint8_t>(colAttr->mapped_index(pi), comps, c);
                for (int k = 0; k < 4; ++k)
                    v.Rgba[k] = c[k];
            }
        }
    }

    out.Indices.resize(static_cast<size_t>(numFaces) * 3);
    for (uint32_t f = 0; f < numFaces; ++f) {
        const auto &face = dm.face(draco::FaceIndex(f));
        out.Indices[f * 3 + 0] = face[0].value();
        out.Indices[f * 3 + 1] = face[1].value();
        out.Indices[f * 3 + 2] = face[2].value();
    }

    if (!normAttr) {
        for (size_t f = 0; f + 2 < out.Indices.size(); f += 3) {
            const uint32_t i0 = out.Indices[f], i1 = out.Indices[f + 1], i2 = out.Indices[f + 2];
            if (i0 >= numPoints || i1 >= numPoints || i2 >= numPoints)
                continue;
            const Vector3 fn = (out.Vertices[i1].Pos - out.Vertices[i0].Pos).Cross(out.Vertices[i2].Pos - out.Vertices[i0].Pos);
            out.Vertices[i0].Normal += fn;
            out.Vertices[i1].Normal += fn;
            out.Vertices[i2].Normal += fn;
        }
    }
    return true;
}

bool ParseChunked(Reader &r, Mesh &out, std::string *error) {
    std::vector<uint32_t> lods;
    bool haveCore = false;
    while (r.Has(16)) {
        char type[9] {};
        std::memcpy(type, r.Data + r.Offset, 8);
        r.Skip(8);
        const uint32_t version = r.Read<uint32_t>();
        const uint32_t size = r.Read<uint32_t>();
        if (!r.Has(size))
            return Fail(error, "truncated mesh chunk");
        Reader chunk {r.Data + r.Offset, size};
        r.Skip(size);

        const std::string_view name(type, strnlen(type, 8));
        if (name == "COREMESH") {
            if (version == 1) {
                const uint32_t numVerts = chunk.Read<uint32_t>();
                if (!ReadVertices(chunk, numVerts, 40, out))
                    return Fail(error, "bad COREMESH vertices");
                const uint32_t numFaces = chunk.Read<uint32_t>();
                if (!ReadFaces(chunk, numFaces, 12, out))
                    return Fail(error, "bad COREMESH faces");
                haveCore = true;
            } else if (version == 2) {
                const uint32_t dracoSize = chunk.Read<uint32_t>();
                if (!chunk.Ok || !chunk.Has(dracoSize))
                    return Fail(error, "truncated Draco mesh");
                if (!DecodeDracoCoreMesh(chunk.Data + chunk.Offset, dracoSize, out, error))
                    return false;
                haveCore = true;
            } else {
                return Fail(error, "unsupported COREMESH version");
            }
        } else if (name == "LODS" && version == 1) {
            chunk.Skip(2 + 1);
            const uint32_t count = chunk.Read<uint32_t>();
            for (uint32_t i = 0; i < count && chunk.Ok; ++i)
                lods.push_back(chunk.Read<uint32_t>());
        }
    }
    if (!haveCore)
        return Fail(error, "mesh has no COREMESH chunk");
    KeepFirstLod(out, lods);
    return true;
}
}

bool Meshes::Parse(const std::vector<unsigned char> &data, Mesh &out, std::string *error) {
    out = {};
    const std::string_view text(reinterpret_cast<const char *>(data.data()), data.size());
    if (!text.starts_with("version "))
        return Fail(error, "not a Roblox mesh");
    const size_t eol = text.find('\n');
    if (eol == std::string_view::npos || eol > 32)
        return Fail(error, "bad mesh header");
    std::string_view version = text.substr(8, eol - 8);
    while (!version.empty() && (version.back() == '\r' || version.back() == ' '))
        version.remove_suffix(1);

    bool ok = false;
    if (version == "1.00" || version == "1.01") {
        ok = ParseText(text, version == "1.00", out, error);
    } else {
        Reader r {data.data(), data.size(), eol + 1};
        const size_t headerStart = r.Offset;
        if (version == "2.00") {
            const uint16_t headerSize = r.Read<uint16_t>();
            const uint8_t vertexSize = r.Read<uint8_t>();
            const uint8_t faceSize = r.Read<uint8_t>();
            const uint32_t numVerts = r.Read<uint32_t>();
            const uint32_t numFaces = r.Read<uint32_t>();
            r.Offset = headerStart + headerSize;
            ok = r.Ok && ReadVertices(r, numVerts, vertexSize, out) && ReadFaces(r, numFaces, faceSize, out);
        } else if (version == "3.00" || version == "3.01") {
            const uint16_t headerSize = r.Read<uint16_t>();
            const uint8_t vertexSize = r.Read<uint8_t>();
            const uint8_t faceSize = r.Read<uint8_t>();
            const uint16_t lodSize = r.Read<uint16_t>();
            const uint16_t numLods = r.Read<uint16_t>();
            const uint32_t numVerts = r.Read<uint32_t>();
            const uint32_t numFaces = r.Read<uint32_t>();
            r.Offset = headerStart + headerSize;
            ok = r.Ok && ReadVertices(r, numVerts, vertexSize, out) && ReadFaces(r, numFaces, faceSize, out);
            if (ok && lodSize >= 4) {
                std::vector<uint32_t> lods;
                for (uint16_t i = 0; i < numLods && r.Has(lodSize); ++i) {
                    const size_t start = r.Offset;
                    lods.push_back(r.Read<uint32_t>());
                    r.Offset = start + lodSize;
                }
                KeepFirstLod(out, lods);
            }
        } else if (version == "4.00" || version == "4.01" || version == "5.00") {
            const uint16_t headerSize = r.Read<uint16_t>();
            r.Skip(2); // lodType
            const uint32_t numVerts = r.Read<uint32_t>();
            const uint32_t numFaces = r.Read<uint32_t>();
            const uint16_t numLods = r.Read<uint16_t>();
            const uint16_t numBones = r.Read<uint16_t>();
            r.Offset = headerStart + headerSize;
            ok = r.Ok && ReadVertices(r, numVerts, 40, out);
            if (ok && numBones > 0)
                r.Skip(static_cast<size_t>(numVerts) * 8); // skinning envelopes; drawn in bind pose
            ok = ok && r.Ok && ReadFaces(r, numFaces, 12, out);
            if (ok) {
                std::vector<uint32_t> lods;
                for (uint16_t i = 0; i < numLods && r.Has(4); ++i)
                    lods.push_back(r.Read<uint32_t>());
                KeepFirstLod(out, lods);
            }
        } else if (version == "6.00" || version == "7.00") {
            ok = ParseChunked(r, out, error);
        } else {
            return Fail(error, "unsupported mesh version");
        }
        if (!ok && error && error->empty())
            *error = "truncated or malformed mesh";
    }
    if (!ok)
        return false;

    const uint32_t count = static_cast<uint32_t>(out.Vertices.size());
    for (uint32_t index : out.Indices)
        if (index >= count)
            return Fail(error, "mesh face references a missing vertex");
    for (Vertex &v : out.Vertices)
        v.Normal = v.Normal.Unit();
    out.ComputeBounds();
    return !out.Empty() || Fail(error, "mesh is empty");
}

void Meshes::FaceBasis(BoxFace face, Vector3 &normal, Vector3 &right, Vector3 &up) {
    switch (face) {
    case BoxFace::Right:  normal = {1, 0, 0};  up = {0, 1, 0};  break;
    case BoxFace::Top:    normal = {0, 1, 0};  up = {0, 0, 1};  break;
    case BoxFace::Back:   normal = {0, 0, 1};  up = {0, 1, 0};  break;
    case BoxFace::Left:   normal = {-1, 0, 0}; up = {0, 1, 0};  break;
    case BoxFace::Bottom: normal = {0, -1, 0}; up = {0, 0, -1}; break;
    case BoxFace::Front:  normal = {0, 0, -1}; up = {0, 1, 0};  break;
    }
    // Looking at the face from outside: right = forward x up, forward being -normal.
    right = (-normal).Cross(up);
}

namespace {
void AddQuad(Mesh &m, const Vector3 &n, const Vector3 &tl, const Vector3 &tr, const Vector3 &br, const Vector3 &bl, const UvRect &uv) {
    const uint32_t base = static_cast<uint32_t>(m.Vertices.size());
    m.Vertices.push_back({tl, n, {uv.U0, uv.V0}});
    m.Vertices.push_back({tr, n, {uv.U1, uv.V0}});
    m.Vertices.push_back({br, n, {uv.U1, uv.V1}});
    m.Vertices.push_back({bl, n, {uv.U0, uv.V1}});
    m.Indices.insert(m.Indices.end(), {base, base + 3, base + 2, base, base + 2, base + 1});
}

void AddTriangle(Mesh &m, const Vector3 &a, const Vector3 &b, const Vector3 &c) {
    const Vector3 n = (b - a).Cross(c - a).Unit();
    const uint32_t base = static_cast<uint32_t>(m.Vertices.size());
    m.Vertices.push_back({a, n, {0, 0}});
    m.Vertices.push_back({b, n, {1, 0}});
    m.Vertices.push_back({c, n, {0, 1}});
    m.Indices.insert(m.Indices.end(), {base, base + 1, base + 2});
}

MeshPtr Finish(Mesh m) {
    m.ComputeBounds();
    return std::make_shared<const Mesh>(std::move(m));
}

// A surface of revolution around Y: profile(t) gives (radius, y) for t in [0, 1] from bottom to top.
template <typename Profile>
Mesh Revolve(int segments, int rings, Profile profile) {
    Mesh m;
    for (int ring = 0; ring <= rings; ++ring) {
        const float t = static_cast<float>(ring) / rings;
        float radius, y, nr, ny;
        profile(t, radius, y, nr, ny);
        for (int s = 0; s <= segments; ++s) {
            const float a = 2 * kPi * s / segments;
            // Starting at -Z (the front) so a texture's middle faces forward.
            const float sx = -std::sin(a), sz = -std::cos(a);
            m.Vertices.push_back({{sx * radius, y, sz * radius}, Vector3(sx * nr, ny, sz * nr).Unit(),
                                  {static_cast<float>(s) / segments, 1.0f - t}});
        }
    }
    const uint32_t row = segments + 1;
    for (int ring = 0; ring < rings; ++ring)
        for (int s = 0; s < segments; ++s) {
            const uint32_t a = ring * row + s, b = a + 1, c = a + row, d = c + 1;
            m.Indices.insert(m.Indices.end(), {a, b, d, a, d, c});
        }
    return m;
}
}

Mesh Meshes::BoxWithUvs(const std::array<UvRect, 6> &faces) {
    Mesh m;
    for (int f = 0; f < 6; ++f) {
        Vector3 n, r, u;
        FaceBasis(static_cast<BoxFace>(f), n, r, u);
        const Vector3 c = n * 0.5f;
        const Vector3 hr = r * 0.5f, hu = u * 0.5f;
        AddQuad(m, n, c - hr + hu, c + hr + hu, c + hr - hu, c - hr - hu, faces[f]);
    }
    m.ComputeBounds();
    return m;
}

MeshPtr Meshes::Box() {
    static const MeshPtr mesh = Finish(BoxWithUvs({}));
    return mesh;
}

MeshPtr Meshes::Sphere() {
    static const MeshPtr mesh = Finish(Revolve(32, 20, [](float t, float &r, float &y, float &nr, float &ny) {
        const float phi = kPi * (t - 0.5f);
        r = 0.5f * std::cos(phi);
        y = 0.5f * std::sin(phi);
        nr = std::cos(phi);
        ny = std::sin(phi);
    }));
    return mesh;
}

static Mesh CylinderAlongY() {
    Mesh m = Revolve(32, 1, [](float t, float &r, float &y, float &nr, float &ny) {
        r = 0.5f; y = t - 0.5f; nr = 1; ny = 0;
    });
    for (float y : {-0.5f, 0.5f}) {
        const uint32_t center = static_cast<uint32_t>(m.Vertices.size());
        const Vector3 n {0, y > 0 ? 1.0f : -1.0f, 0};
        m.Vertices.push_back({{0, y, 0}, n, {0.5f, 0.5f}});
        for (int s = 0; s <= 32; ++s) {
            const float a = 2 * kPi * s / 32;
            m.Vertices.push_back({{-std::sin(a) * 0.5f, y, -std::cos(a) * 0.5f}, n,
                                  {0.5f - std::sin(a) * 0.5f, 0.5f - std::cos(a) * 0.5f}});
        }
        for (uint32_t s = 0; s < 32; ++s)
            m.Indices.insert(m.Indices.end(), {center, center + 1 + s, center + 2 + s});
    }
    return m;
}

MeshPtr Meshes::CylinderY() {
    static const MeshPtr mesh = Finish(CylinderAlongY());
    return mesh;
}

MeshPtr Meshes::CylinderX() {
    static const MeshPtr mesh = [] {
        Mesh m = CylinderAlongY();
        // Rotate Y onto X: (x, y, z) -> (y, -x, z).
        for (Vertex &v : m.Vertices) {
            v.Pos = {v.Pos.Y, -v.Pos.X, v.Pos.Z};
            v.Normal = {v.Normal.Y, -v.Normal.X, v.Normal.Z};
        }
        return Finish(std::move(m));
    }();
    return mesh;
}

MeshPtr Meshes::Wedge() {
    // The high edge runs along the back-top; the slope faces up and to the front.
    static const MeshPtr mesh = [] {
        Mesh m;
        const Vector3 lbf {-0.5f, -0.5f, -0.5f}, rbf {0.5f, -0.5f, -0.5f};
        const Vector3 lbb {-0.5f, -0.5f, 0.5f}, rbb {0.5f, -0.5f, 0.5f};
        const Vector3 ltb {-0.5f, 0.5f, 0.5f}, rtb {0.5f, 0.5f, 0.5f};
        AddQuad(m, {0, -1, 0}, lbb, rbb, rbf, lbf, {});
        AddQuad(m, {0, 0, 1}, rtb, ltb, lbb, rbb, {});
        AddQuad(m, Vector3(0, 1, -1).Unit(), rtb, ltb, lbf, rbf, {});
        AddTriangle(m, lbf, lbb, ltb);
        AddTriangle(m, rbf, rtb, rbb);
        return Finish(std::move(m));
    }();
    return mesh;
}

MeshPtr Meshes::CornerWedge() {
    // A pyramid over the base whose apex sits above the right-front corner.
    static const MeshPtr mesh = [] {
        Mesh m;
        const Vector3 lbf {-0.5f, -0.5f, -0.5f}, rbf {0.5f, -0.5f, -0.5f};
        const Vector3 lbb {-0.5f, -0.5f, 0.5f}, rbb {0.5f, -0.5f, 0.5f};
        const Vector3 apex {0.5f, 0.5f, -0.5f};
        AddQuad(m, {0, -1, 0}, lbb, rbb, rbf, lbf, {});
        AddTriangle(m, rbf, rbb, apex);
        AddTriangle(m, lbf, rbf, apex);
        AddTriangle(m, lbb, lbf, apex);
        AddTriangle(m, rbb, lbb, apex);
        return Finish(std::move(m));
    }();
    return mesh;
}

MeshPtr Meshes::Head() {
    // The classic head: a cylinder whose top and bottom roll over in a quarter-circle fillet with a
    // radius of a quarter of the head, leaving a flat cap half the head wide (the same profile
    // Vanadium uses). Unit size; SceneBuilder scales it.
    static const MeshPtr mesh = [] {
        constexpr int fillet = 6, segments = 40;
        struct Ring { float Radius, Height, NormalRadius, NormalHeight; };
        std::vector<Ring> rings;
        auto add = [&](int step, float side) {
            const float a = kPi / 2 * static_cast<float>(step) / fillet;
            rings.push_back({0.5f * (1 + std::cos(a)) / 2, side * 0.5f * (1 + std::sin(a)) / 2, std::cos(a), side * std::sin(a)});
        };
        for (int step = fillet; step >= 0; --step)
            add(step, -1.0f);
        for (int step = 0; step <= fillet; ++step)
            add(step, 1.0f);

        Mesh m;
        for (size_t r = 0; r < rings.size(); ++r)
            for (int s = 0; s <= segments; ++s) {
                const float a = 2 * kPi * s / segments;
                const float sx = -std::sin(a), sz = -std::cos(a);
                const Ring &ring = rings[r];
                m.Vertices.push_back({{sx * ring.Radius, ring.Height, sz * ring.Radius},
                                      Vector3(sx * ring.NormalRadius, ring.NormalHeight, sz * ring.NormalRadius).Unit(),
                                      {static_cast<float>(s) / segments, 0.5f - ring.Height}});
            }
        const uint32_t row = segments + 1;
        for (uint32_t r = 0; r + 1 < rings.size(); ++r)
            for (uint32_t s = 0; s < static_cast<uint32_t>(segments); ++s) {
                const uint32_t a = r * row + s, b = a + 1, c = a + row, d = c + 1;
                m.Indices.insert(m.Indices.end(), {a, b, d, a, d, c});
            }
        for (bool top : {false, true}) {
            const Ring &rim = top ? rings.back() : rings.front();
            const uint32_t rimFirst = top ? static_cast<uint32_t>(rings.size() - 1) * row : 0;
            const uint32_t hub = static_cast<uint32_t>(m.Vertices.size());
            m.Vertices.push_back({{0, rim.Height, 0}, {0, top ? 1.0f : -1.0f, 0}, {0.5f, 0.5f - rim.Height}});
            for (uint32_t s = 0; s < static_cast<uint32_t>(segments); ++s)
                m.Indices.insert(m.Indices.end(), {hub, rimFirst + s, rimFirst + s + 1});
        }
        return Finish(std::move(m));
    }();
    return mesh;
}

Mesh Meshes::RoundedBox(const Vector3 &size, float radius, const std::array<UvRect, 6> &faces) {
    const Vector3 h = size * 0.5f;
    const float r = std::max(0.0f, std::min(radius, std::min({h.X, h.Y, h.Z}) * 0.9f));
    const Vector3 inner = h - Vector3(r, r, r);
    // Grid lines across a face: dense where the rim curves, none needed in the flat middle.
    auto ticks = [r](float half) {
        return std::array<float, 8> {-half, -half + r * 0.3f, -half + r * 0.7f, -half + r,
                                     half - r, half - r * 0.7f, half - r * 0.3f, half};
    };
    auto extent = [&](const Vector3 &axis) {
        return std::abs(axis.X) * h.X + std::abs(axis.Y) * h.Y + std::abs(axis.Z) * h.Z;
    };

    Mesh m;
    for (int f = 0; f < 6; ++f) {
        Vector3 n, right, up;
        FaceBasis(static_cast<BoxFace>(f), n, right, up);
        const float hn = extent(n), hr = extent(right), hu = extent(up);
        const auto us = ticks(hr), vs = ticks(hu);
        const UvRect &uv = faces[f];
        const uint32_t base = static_cast<uint32_t>(m.Vertices.size());
        for (int j = 0; j < 8; ++j) {
            const float b = -vs[j]; // top row first
            for (int i = 0; i < 8; ++i) {
                const float a = us[i];
                const Vector3 p = n * hn + right * a + up * b;
                const Vector3 q(std::clamp(p.X, -inner.X, inner.X), std::clamp(p.Y, -inner.Y, inner.Y), std::clamp(p.Z, -inner.Z, inner.Z));
                Vector3 normal = (p - q).Unit();
                if (normal.Dot(normal) < 0.5f)
                    normal = n;
                Vertex v;
                v.Pos = q + normal * r;
                v.Normal = normal;
                v.Uv = {uv.U0 + (a + hr) / (2 * hr) * (uv.U1 - uv.U0), uv.V0 + (hu - b) / (2 * hu) * (uv.V1 - uv.V0)};
                m.Vertices.push_back(v);
            }
        }
        for (uint32_t j = 0; j < 7; ++j)
            for (uint32_t i = 0; i < 7; ++i) {
                const uint32_t tl = base + j * 8 + i, tr = tl + 1, bl = tl + 8, br = bl + 1;
                m.Indices.insert(m.Indices.end(), {tl, bl, br, tl, br, tr});
            }
    }
    m.ComputeBounds();
    return m;
}
