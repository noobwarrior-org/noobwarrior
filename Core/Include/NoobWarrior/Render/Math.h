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
// File: Math.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Vector, matrix and CFrame math for the place/avatar renderer, named after their Roblox
//              counterparts. Coordinates follow Roblox: right-handed, +Y up, an object's front is -Z.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace NoobWarrior::Render {
constexpr float kPi = 3.14159265358979323846f;

inline float Radians(float degrees) { return degrees * kPi / 180.0f; }

struct Vector2 {
    float X {}, Y {};
};

struct Vector3 {
    float X {}, Y {}, Z {};
    constexpr Vector3() = default;
    constexpr Vector3(float x, float y, float z) : X(x), Y(y), Z(z) {}
    constexpr Vector3 operator+(const Vector3 &o) const { return {X + o.X, Y + o.Y, Z + o.Z}; }
    constexpr Vector3 operator-(const Vector3 &o) const { return {X - o.X, Y - o.Y, Z - o.Z}; }
    constexpr Vector3 operator-() const { return {-X, -Y, -Z}; }
    constexpr Vector3 operator*(float s) const { return {X * s, Y * s, Z * s}; }
    constexpr Vector3 operator*(const Vector3 &o) const { return {X * o.X, Y * o.Y, Z * o.Z}; }
    constexpr Vector3 operator/(float s) const { return {X / s, Y / s, Z / s}; }
    Vector3 &operator+=(const Vector3 &o) { X += o.X; Y += o.Y; Z += o.Z; return *this; }
    constexpr float Dot(const Vector3 &o) const { return X * o.X + Y * o.Y + Z * o.Z; }
    constexpr Vector3 Cross(const Vector3 &o) const { return {Y * o.Z - Z * o.Y, Z * o.X - X * o.Z, X * o.Y - Y * o.X}; }
    float Magnitude() const { return std::sqrt(Dot(*this)); }
    Vector3 Unit() const {
        const float m = Magnitude();
        return m > 1e-12f ? *this / m : Vector3();
    }
    constexpr Vector3 Lerp(const Vector3 &goal, float alpha) const { return *this + (goal - *this) * alpha; }
    Vector3 Min(const Vector3 &o) const { return {std::min(X, o.X), std::min(Y, o.Y), std::min(Z, o.Z)}; }
    Vector3 Max(const Vector3 &o) const { return {std::max(X, o.X), std::max(Y, o.Y), std::max(Z, o.Z)}; }
};

struct Vector4 {
    float X {}, Y {}, Z {}, W {};
};

struct Color3 {
    float R {1}, G {1}, B {1};
    constexpr Color3() = default;
    constexpr Color3(float r, float g, float b) : R(r), G(g), B(b) {}
    static constexpr Color3 FromRGB(int r, int g, int b) { return {r / 255.0f, g / 255.0f, b / 255.0f}; }
    // 0xRRGGBB, the packing UserCharacterBodyColor and Color3uint8 columns use.
    static constexpr Color3 FromHex(int packed) {
        return FromRGB((packed >> 16) & 0xFF, (packed >> 8) & 0xFF, packed & 0xFF);
    }
    constexpr Color3 operator*(const Color3 &o) const { return {R * o.R, G * o.G, B * o.B}; }
    constexpr Color3 operator*(float s) const { return {R * s, G * s, B * s}; }
    constexpr Color3 operator+(const Color3 &o) const { return {R + o.R, G + o.G, B + o.B}; }
    constexpr Color3 Lerp(const Color3 &goal, float alpha) const {
        return {R + (goal.R - R) * alpha, G + (goal.G - G) * alpha, B + (goal.B - B) * alpha};
    }
};

// Row-major 3x3 rotation, laid out like a CFrame's R00..R22.
struct Matrix3 {
    std::array<float, 9> M {{1, 0, 0, 0, 1, 0, 0, 0, 1}};

    float operator()(int r, int c) const { return M[r * 3 + c]; }
    float &operator()(int r, int c) { return M[r * 3 + c]; }

    Vector3 operator*(const Vector3 &v) const {
        return {M[0] * v.X + M[1] * v.Y + M[2] * v.Z,
                M[3] * v.X + M[4] * v.Y + M[5] * v.Z,
                M[6] * v.X + M[7] * v.Y + M[8] * v.Z};
    }
    Matrix3 operator*(const Matrix3 &o) const {
        Matrix3 r;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                r(i, j) = (*this)(i, 0) * o(0, j) + (*this)(i, 1) * o(1, j) + (*this)(i, 2) * o(2, j);
        return r;
    }
    Matrix3 Transposed() const {
        Matrix3 r;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                r(i, j) = (*this)(j, i);
        return r;
    }
    Vector3 Column(int c) const { return {M[c], M[3 + c], M[6 + c]}; }

    static Matrix3 RotationX(float a) {
        const float c = std::cos(a), s = std::sin(a);
        Matrix3 r; r.M = {1, 0, 0, 0, c, -s, 0, s, c}; return r;
    }
    static Matrix3 RotationY(float a) {
        const float c = std::cos(a), s = std::sin(a);
        Matrix3 r; r.M = {c, 0, s, 0, 1, 0, -s, 0, c}; return r;
    }
    static Matrix3 RotationZ(float a) {
        const float c = std::cos(a), s = std::sin(a);
        Matrix3 r; r.M = {c, -s, 0, s, c, 0, 0, 0, 1}; return r;
    }
};

// A rigid transform, the same thing a Roblox CFrame is.
struct CFrame {
    Matrix3 R;
    Vector3 Position;

    CFrame() = default;
    CFrame(const Vector3 &p) : Position(p) {}
    CFrame(const Matrix3 &r, const Vector3 &p) : R(r), Position(p) {}

    // Components in CFrame order: X, Y, Z, R00, R01, R02, R10, ... R22.
    static CFrame FromComponents(const std::array<float, 12> &c) {
        CFrame f;
        f.Position = {c[0], c[1], c[2]};
        for (int i = 0; i < 9; ++i)
            f.R.M[i] = c[3 + i];
        return f;
    }
    // CFrame.Angles: X, then Y, then Z.
    static CFrame Angles(float rx, float ry, float rz) {
        return {Matrix3::RotationX(rx) * Matrix3::RotationY(ry) * Matrix3::RotationZ(rz), {}};
    }
    // CFrame.fromOrientation, the order the Orientation property uses: Y, then X, then Z.
    static CFrame FromOrientation(float rx, float ry, float rz) {
        return {Matrix3::RotationY(ry) * Matrix3::RotationX(rx) * Matrix3::RotationZ(rz), {}};
    }

    CFrame operator*(const CFrame &o) const { return {R * o.R, R * o.Position + Position}; }
    Vector3 PointToWorldSpace(const Vector3 &v) const { return R * v + Position; }
    Vector3 VectorToWorldSpace(const Vector3 &v) const { return R * v; }
    CFrame Inverse() const {
        const Matrix3 rt = R.Transposed();
        return {rt, rt * -Position};
    }
    CFrame Rotation() const { return {R, {}}; }
    Vector3 LookVector() const { return -R.Column(2); }
    Vector3 RightVector() const { return R.Column(0); }
    Vector3 UpVector() const { return R.Column(1); }
};

// Row-major 4x4, column vectors (p' = M * p).
struct Matrix4 {
    std::array<float, 16> M {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};

    float operator()(int r, int c) const { return M[r * 4 + c]; }
    float &operator()(int r, int c) { return M[r * 4 + c]; }

    Matrix4 operator*(const Matrix4 &o) const {
        Matrix4 r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) {
                float s = 0;
                for (int k = 0; k < 4; ++k)
                    s += (*this)(i, k) * o(k, j);
                r(i, j) = s;
            }
        return r;
    }
    Vector4 operator*(const Vector4 &v) const {
        return {M[0] * v.X + M[1] * v.Y + M[2] * v.Z + M[3] * v.W,
                M[4] * v.X + M[5] * v.Y + M[6] * v.Z + M[7] * v.W,
                M[8] * v.X + M[9] * v.Y + M[10] * v.Z + M[11] * v.W,
                M[12] * v.X + M[13] * v.Y + M[14] * v.Z + M[15] * v.W};
    }

    // Scale is applied before rotation, so a unit mesh can be stretched to a part's size.
    static Matrix4 FromCFrame(const CFrame &cf, const Vector3 &scale = {1, 1, 1}) {
        Matrix4 m;
        const float p[3] = {cf.Position.X, cf.Position.Y, cf.Position.Z};
        for (int r = 0; r < 3; ++r) {
            m(r, 0) = cf.R(r, 0) * scale.X;
            m(r, 1) = cf.R(r, 1) * scale.Y;
            m(r, 2) = cf.R(r, 2) * scale.Z;
            m(r, 3) = p[r];
        }
        return m;
    }
    static Matrix4 Translation(const Vector3 &t) {
        Matrix4 m;
        m(0, 3) = t.X; m(1, 3) = t.Y; m(2, 3) = t.Z;
        return m;
    }
    static Matrix4 Scale(const Vector3 &s) {
        Matrix4 m;
        m(0, 0) = s.X; m(1, 1) = s.Y; m(2, 2) = s.Z;
        return m;
    }
    static Matrix4 Perspective(float fovYRadians, float aspect, float zNear, float zFar) {
        const float f = 1.0f / std::tan(fovYRadians * 0.5f);
        Matrix4 m;
        m.M = {f / aspect, 0, 0, 0,
               0, f, 0, 0,
               0, 0, (zFar + zNear) / (zNear - zFar), (2 * zFar * zNear) / (zNear - zFar),
               0, 0, -1, 0};
        return m;
    }

    Vector3 PointToWorldSpace(const Vector3 &v) const {
        return {M[0] * v.X + M[1] * v.Y + M[2] * v.Z + M[3],
                M[4] * v.X + M[5] * v.Y + M[6] * v.Z + M[7],
                M[8] * v.X + M[9] * v.Y + M[10] * v.Z + M[11]};
    }
    Vector3 VectorToWorldSpace(const Vector3 &v) const {
        return {M[0] * v.X + M[1] * v.Y + M[2] * v.Z,
                M[4] * v.X + M[5] * v.Y + M[6] * v.Z,
                M[8] * v.X + M[9] * v.Y + M[10] * v.Z};
    }
    // Normals need the inverse transpose of the upper 3x3 once a non-uniform scale is involved.
    Matrix3 NormalMatrix() const {
        const float a = M[0], b = M[1], c = M[2], d = M[4], e = M[5], f = M[6], g = M[8], h = M[9], i = M[10];
        const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
        const float det = a * A + b * B + c * C;
        const float inv = std::abs(det) > 1e-20f ? 1.0f / det : 0.0f;
        Matrix3 r;
        r.M = {A * inv, B * inv, C * inv,
               -(b * i - c * h) * inv, (a * i - c * g) * inv, -(a * h - b * g) * inv,
               (b * f - c * e) * inv, -(a * f - c * d) * inv, (a * e - b * d) * inv};
        return r;
    }
};

// An axis-aligned box. Roblox's Region3 is the same idea; this one keeps its corners rather than a
// CFrame and Size because that is what accumulating bounds needs.
struct Region3 {
    Vector3 Min {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vector3 Max {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};

    bool Valid() const { return Min.X <= Max.X && Min.Y <= Max.Y && Min.Z <= Max.Z; }
    void Add(const Vector3 &p) { Min = Min.Min(p); Max = Max.Max(p); }
    void Add(const Region3 &o) { if (o.Valid()) { Add(o.Min); Add(o.Max); } }
    Vector3 Center() const { return (Min + Max) * 0.5f; }
    Vector3 Size() const { return Max - Min; }
};
}
