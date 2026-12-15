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
// File: OpenGlBackend.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: GPU rasterizer. Renders into an offscreen framebuffer on a context created without
//              any window system: WGL with a hidden window on Windows, EGL pbuffers on Linux and
//              Android (libEGL loaded at runtime, so a machine without it still runs). GL entry
//              points are loaded by hand to avoid another dependency. macOS has no GPU path.
#include <NoobWarrior/Render/Backend.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define NW_GLAPI __stdcall
#define NW_GL_WGL 1
#elif defined(__linux__) || defined(__ANDROID__)
#include <dlfcn.h>
#define NW_GLAPI
#define NW_GL_EGL 1
#else
#define NW_GLAPI
#endif

using namespace NoobWarrior::Render;

#if defined(NW_GL_WGL) || defined(NW_GL_EGL)
namespace {
using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLfloat = float;
using GLchar = char;
using GLsizeiptr = std::ptrdiff_t;

constexpr GLenum GL_COLOR_BUFFER_BIT = 0x4000, GL_DEPTH_BUFFER_BIT = 0x0100, GL_TRIANGLES = 0x0004;
constexpr GLenum GL_UNSIGNED_INT = 0x1405, GL_FLOAT = 0x1406, GL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum GL_DEPTH_TEST = 0x0B71, GL_BLEND = 0x0BE2, GL_CULL_FACE = 0x0B44;
constexpr GLenum GL_ONE = 1, GL_ONE_MINUS_SRC_ALPHA = 0x0303, GL_LESS = 0x0201, GL_LEQUAL = 0x0203;
constexpr GLenum GL_TEXTURE_2D = 0x0DE1, GL_RGBA = 0x1908, GL_RGBA8 = 0x8058;
constexpr GLenum GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_MAG_FILTER = 0x2800;
constexpr GLenum GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803;
constexpr GLenum GL_LINEAR = 0x2601, GL_REPEAT = 0x2901, GL_CLAMP_TO_EDGE = 0x812F;
constexpr GLenum GL_LINEAR_MIPMAP_LINEAR = 0x2703, GL_TEXTURE_MAX_ANISOTROPY = 0x84FE;
constexpr GLenum GL_ARRAY_BUFFER = 0x8892, GL_ELEMENT_ARRAY_BUFFER = 0x8893, GL_STATIC_DRAW = 0x88E4;
constexpr GLenum GL_FRAGMENT_SHADER = 0x8B30, GL_VERTEX_SHADER = 0x8B31;
constexpr GLenum GL_COMPILE_STATUS = 0x8B81, GL_LINK_STATUS = 0x8B82;
constexpr GLenum GL_FRAMEBUFFER = 0x8D40, GL_RENDERBUFFER = 0x8D41;
constexpr GLenum GL_COLOR_ATTACHMENT0 = 0x8CE0, GL_DEPTH_ATTACHMENT = 0x8D00, GL_DEPTH_COMPONENT24 = 0x81A6;
constexpr GLenum GL_FRAMEBUFFER_COMPLETE = 0x8CD5, GL_TEXTURE0 = 0x84C0, GL_MAX_RENDERBUFFER_SIZE = 0x84E8;
constexpr GLenum GL_VERSION = 0x1F02, GL_RENDERER = 0x1F01, GL_PACK_ALIGNMENT = 0x0D05, GL_UNPACK_ALIGNMENT = 0x0CF5;

#define NW_GL_FUNCS(X) \
    X(void, Clear, GLbitfield) \
    X(void, ClearColor, GLfloat, GLfloat, GLfloat, GLfloat) \
    X(void, Viewport, GLint, GLint, GLsizei, GLsizei) \
    X(void, Enable, GLenum) \
    X(void, Disable, GLenum) \
    X(void, BlendFunc, GLenum, GLenum) \
    X(void, DepthFunc, GLenum) \
    X(void, DepthMask, GLboolean) \
    X(void, ReadPixels, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) \
    X(void, PixelStorei, GLenum, GLint) \
    X(void, GetIntegerv, GLenum, GLint *) \
    X(const unsigned char *, GetString, GLenum) \
    X(void, Finish) \
    X(void, GenTextures, GLsizei, GLuint *) \
    X(void, DeleteTextures, GLsizei, const GLuint *) \
    X(void, BindTexture, GLenum, GLuint) \
    X(void, TexImage2D, GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *) \
    X(void, TexParameteri, GLenum, GLenum, GLint) \
    X(void, TexParameterf, GLenum, GLenum, GLfloat) \
    X(void, GenerateMipmap, GLenum) \
    X(void, DrawElements, GLenum, GLsizei, GLenum, const void *) \
    X(void, ActiveTexture, GLenum) \
    X(void, GenFramebuffers, GLsizei, GLuint *) \
    X(void, DeleteFramebuffers, GLsizei, const GLuint *) \
    X(void, BindFramebuffer, GLenum, GLuint) \
    X(void, FramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint) \
    X(GLenum, CheckFramebufferStatus, GLenum) \
    X(void, GenRenderbuffers, GLsizei, GLuint *) \
    X(void, DeleteRenderbuffers, GLsizei, const GLuint *) \
    X(void, BindRenderbuffer, GLenum, GLuint) \
    X(void, RenderbufferStorage, GLenum, GLenum, GLsizei, GLsizei) \
    X(GLuint, CreateShader, GLenum) \
    X(void, ShaderSource, GLuint, GLsizei, const GLchar *const *, const GLint *) \
    X(void, CompileShader, GLuint) \
    X(void, GetShaderiv, GLuint, GLenum, GLint *) \
    X(void, GetShaderInfoLog, GLuint, GLsizei, GLsizei *, GLchar *) \
    X(void, DeleteShader, GLuint) \
    X(GLuint, CreateProgram) \
    X(void, AttachShader, GLuint, GLuint) \
    X(void, BindAttribLocation, GLuint, GLuint, const GLchar *) \
    X(void, LinkProgram, GLuint) \
    X(void, GetProgramiv, GLuint, GLenum, GLint *) \
    X(void, GetProgramInfoLog, GLuint, GLsizei, GLsizei *, GLchar *) \
    X(void, DeleteProgram, GLuint) \
    X(void, UseProgram, GLuint) \
    X(GLint, GetUniformLocation, GLuint, const GLchar *) \
    X(void, Uniform1i, GLint, GLint) \
    X(void, Uniform1f, GLint, GLfloat) \
    X(void, Uniform2f, GLint, GLfloat, GLfloat) \
    X(void, Uniform3f, GLint, GLfloat, GLfloat, GLfloat) \
    X(void, Uniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat) \
    X(void, UniformMatrix3fv, GLint, GLsizei, GLboolean, const GLfloat *) \
    X(void, UniformMatrix4fv, GLint, GLsizei, GLboolean, const GLfloat *) \
    X(void, GenVertexArrays, GLsizei, GLuint *) \
    X(void, DeleteVertexArrays, GLsizei, const GLuint *) \
    X(void, BindVertexArray, GLuint) \
    X(void, GenBuffers, GLsizei, GLuint *) \
    X(void, DeleteBuffers, GLsizei, const GLuint *) \
    X(void, BindBuffer, GLenum, GLuint) \
    X(void, BufferData, GLenum, GLsizeiptr, const void *, GLenum) \
    X(void, EnableVertexAttribArray, GLuint) \
    X(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)

struct GlApi {
#define NW_DECLARE(ret, name, ...) ret(NW_GLAPI *name)(__VA_ARGS__) = nullptr;
    NW_GL_FUNCS(NW_DECLARE)
#undef NW_DECLARE

    template <typename Loader>
    bool Load(Loader &&load, std::string &missing) {
#define NW_LOAD(ret, name, ...)                                                            \
        name = reinterpret_cast<decltype(name)>(load("gl" #name));                         \
        if (name == nullptr) { missing = "gl" #name; return false; }
        NW_GL_FUNCS(NW_LOAD)
#undef NW_LOAD
        return true;
    }
};

// Same shading as SoftwareBackend::Shade; keep the two in step.
const char *kVertexShader = R"(
in vec3 aPos;
in vec3 aNormal;
in vec2 aUv;
in vec4 aColor;
uniform mat4 uMvp;
uniform mat4 uWorld;
uniform mat3 uNormalMat;
out vec3 vNormal;
out vec3 vWorld;
out vec2 vUv;
out vec3 vColor;
void main() {
    gl_Position = uMvp * vec4(aPos, 1.0);
    vNormal = uNormalMat * aNormal;
    vWorld = (uWorld * vec4(aPos, 1.0)).xyz;
    vUv = aUv;
    vColor = aColor.rgb;
}
)";

const char *kFragmentShader = R"(
in vec3 vNormal;
in vec3 vWorld;
in vec2 vUv;
in vec3 vColor;
out vec4 fragColor;
uniform vec3 uColor;
uniform float uOpacity;
uniform int uMode;
uniform sampler2D uTex;
uniform int uUnlit;
uniform int uBlend;
uniform vec3 uAmbient;
uniform vec3 uSunColor;
uniform vec3 uSunDir;
uniform vec3 uCamPos;
uniform int uPhysical;
uniform vec3 uBackLight;
uniform float uExposure;
uniform vec4 uTone;
uniform float uToneScale;
uniform vec2 uUvScale;
uniform int uNormalMode;
uniform int uHasNormalMap;
uniform int uHasDetail;
uniform int uPlanar;
uniform sampler2D uNormalMap;
uniform sampler2D uDetailMap;
uniform mat3 uFrameR;
uniform vec3 uFramePos;
uniform vec3 uTangent;
uniform vec2 uFaceStuds;
uniform vec2 uMapScale;
uniform vec2 uDetailScale;
uniform float uDetailStrength;
uniform vec2 uUvOffset;
float flatness(vec2 xy) {
    return sqrt(clamp(1.0 - dot(xy, xy), 0.0, 1.0));
}
vec3 perturb(vec3 n) {
    vec2 studs;
    vec3 uW;
    vec3 vW = vec3(0.0);
    if (uPlanar == 1) {
        mat3 toLocal = transpose(uFrameR);
        vec3 local = toLocal * (vWorld - uFramePos);
        vec3 ln = toLocal * n;
        vec3 m = abs(ln);
        vec3 ua = vec3(ln.z >= 0.0 ? 1.0 : -1.0, 0.0, 0.0);
        vec3 va = vec3(0.0, -1.0, 0.0);
        if (m.y >= m.x && m.y >= m.z) {
            ua = vec3(-1.0, 0.0, 0.0);
            va = vec3(0.0, 0.0, ln.y >= 0.0 ? -1.0 : 1.0);
        } else if (m.x >= m.z) {
            ua = vec3(0.0, 0.0, ln.x >= 0.0 ? -1.0 : 1.0);
        }
        studs = vec2(dot(local, ua), dot(local, va));
        uW = uFrameR * ua;
        vW = uFrameR * va;
    } else {
        studs = vUv * uFaceStuds;
        uW = uTangent;
    }
    vec3 t0 = uW - n * dot(n, uW);
    if (dot(t0, t0) < 1e-8)
        return n;
    vec3 T = normalize(t0);
    vec2 xy = vec2(0.0);
    float z;
    vec3 B;
    if (uNormalMode == 1) {
        if (uHasNormalMap == 1) {
            vec4 t = texture(uNormalMap, studs * uMapScale);
            xy = vec2(t.a * 2.0 - 1.0, 1.0 - t.g * 2.0);
        }
        z = flatness(xy);
        if (uHasDetail == 1) {
            vec4 d = texture(uDetailMap, studs * uDetailScale);
            xy += vec2(d.a * 2.0 - 1.0, 1.0 - d.g * 2.0) * uDetailStrength;
        }
        B = cross(T, n);
    } else {
        if (uHasNormalMap == 1)
            xy = texture(uNormalMap, studs * uMapScale).rg * 2.0 - 1.0;
        z = flatness(xy);
        if (uHasDetail == 1)
            xy -= (texture(uDetailMap, studs * uDetailScale).rg * 2.0 - 1.0) * uDetailStrength;
        vec3 b0 = n * dot(n, vW) - vW;
        if (dot(b0, b0) < 1e-8)
            return n;
        B = normalize(b0);
    }
    vec3 o = xy.x * T + xy.y * B + z * n;
    return dot(o, o) > 1e-8 ? normalize(o) : n;
}
void main() {
    vec3 base = uColor * vColor;
    float alpha = uOpacity;
    if (uMode != 0) {
        vec4 t = texture(uTex, vUv * uUvScale + uUvOffset);
        if (uMode == 2) {
            base = mix(base, t.rgb, t.a);
        } else if (uMode == 4) {
            base *= t.rgb * 2.0;
        } else {
            base *= t.rgb;
            alpha *= t.a;
        }
    }
    vec3 color = base;
    if (uUnlit == 0) {
        vec3 n = normalize(vNormal);
        vec3 toEye = normalize(uCamPos - vWorld);
        if (dot(n, toEye) < 0.0)
            n = -n;
        if (uNormalMode != 0)
            n = perturb(n);
        if (uPhysical == 1) {
            float ndl = dot(n, uSunDir);
            vec3 light = uAmbient + uSunColor * max(ndl, 0.0) + uBackLight * max(-ndl, 0.0);
            vec3 x = max(base * base * light * uExposure, vec3(0.0));
            color = clamp(uToneScale * x * (x * uTone.x + uTone.y) / (x * (x * uTone.x + uTone.z) + uTone.w), 0.0, 1.0);
        } else {
            float diffuse = max(dot(n, uSunDir), 0.0);
            vec3 h = normalize(toEye + uSunDir);
            float spec = diffuse > 0.0 ? 0.12 * pow(max(dot(n, h), 0.0), 24.0) : 0.0;
            color = base * (uAmbient + uSunColor * diffuse) + vec3(spec);
        }
    }
    color = min(color, vec3(1.0));
    if (uBlend == 0) {
        if (alpha < 0.5)
            discard;
        fragColor = vec4(color, 1.0);
    } else {
        if (alpha < 0.004)
            discard;
        fragColor = vec4(color * alpha, alpha);
    }
}
)";

int ModeIndex(TextureMode mode) {
    switch (mode) {
    case TextureMode::Multiply: return 1;
    case TextureMode::Overlay:  return 2;
    case TextureMode::Decal:    return 3;
    case TextureMode::Surface:  return 4;
    default:                    return 0;
    }
}

// Owns the platform context; MakeCurrent binds it to the calling thread.
class GlContext {
public:
    virtual ~GlContext() = default;
    virtual bool IsEs() const = 0;
    virtual void *GetProc(const char *name) = 0;
};

#if defined(NW_GL_WGL)
class WglContext : public GlContext {
public:
    ~WglContext() override {
        if (mContext) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(mContext);
        }
        if (mDc)
            ReleaseDC(mWindow, mDc);
        if (mWindow)
            DestroyWindow(mWindow);
    }

    bool Create(std::string &error) {
        // The built-in STATIC class saves registering a window class; the window is never shown.
        mWindow = CreateWindowExW(0, L"STATIC", L"noobWarrior renderer", WS_POPUP, 0, 0, 1, 1,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!mWindow) { error = "CreateWindowEx failed"; return false; }
        mDc = GetDC(mWindow);
        PIXELFORMATDESCRIPTOR pfd {};
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 32;
        pfd.cDepthBits = 24;
        pfd.iLayerType = PFD_MAIN_PLANE;
        const int format = ChoosePixelFormat(mDc, &pfd);
        if (format == 0 || !SetPixelFormat(mDc, format, &pfd)) { error = "no OpenGL pixel format"; return false; }

        HGLRC legacy = wglCreateContext(mDc);
        if (!legacy || !wglMakeCurrent(mDc, legacy)) {
            if (legacy) wglDeleteContext(legacy);
            error = "wglCreateContext failed";
            return false;
        }
        using CreateAttribs = HGLRC(WINAPI *)(HDC, HGLRC, const int *);
        auto createAttribs = reinterpret_cast<CreateAttribs>(wglGetProcAddress("wglCreateContextAttribsARB"));
        if (createAttribs) {
            const int attribs[] = {0x2091, 3, 0x2092, 3, 0x9126, 0x1, 0}; // 3.3 core
            if (HGLRC core = createAttribs(mDc, nullptr, attribs)) {
                wglMakeCurrent(nullptr, nullptr);
                wglDeleteContext(legacy);
                legacy = core;
                if (!wglMakeCurrent(mDc, core)) { wglDeleteContext(core); error = "wglMakeCurrent failed"; return false; }
            }
        }
        mContext = legacy;
        mOpenGl32 = GetModuleHandleW(L"opengl32.dll");
        return true;
    }

    bool IsEs() const override { return false; }
    void *GetProc(const char *name) override {
        PROC p = wglGetProcAddress(name);
        const auto v = reinterpret_cast<intptr_t>(p);
        if (p == nullptr || v == 1 || v == 2 || v == 3 || v == -1)
            p = mOpenGl32 ? GetProcAddress(mOpenGl32, name) : nullptr;
        return reinterpret_cast<void *>(p);
    }

private:
    HWND mWindow {};
    HDC mDc {};
    HGLRC mContext {};
    HMODULE mOpenGl32 {};
};
#endif

#if defined(NW_GL_EGL)
class EglContext : public GlContext {
public:
    using EGLDisplay = void *;
    using EGLConfig = void *;
    using EGLContext = void *;
    using EGLSurface = void *;
    using EGLint = int32_t;
    using EGLBoolean = unsigned int;

    ~EglContext() override {
        if (mDisplay) {
            if (mMakeCurrent) mMakeCurrent(mDisplay, nullptr, nullptr, nullptr);
            if (mContext && mDestroyContext) mDestroyContext(mDisplay, mContext);
            if (mSurface && mDestroySurface) mDestroySurface(mDisplay, mSurface);
            if (mTerminate) mTerminate(mDisplay);
        }
        if (mGlLib) dlclose(mGlLib);
        if (mEgl) dlclose(mEgl);
    }

    bool Create(std::string &error) {
        for (const char *name : {"libEGL.so.1", "libEGL.so"})
            if ((mEgl = dlopen(name, RTLD_NOW | RTLD_LOCAL)) != nullptr)
                break;
        if (!mEgl) { error = "libEGL not found"; return false; }

        auto sym = [&](const char *n) { return dlsym(mEgl, n); };
        auto getDisplay = reinterpret_cast<EGLDisplay (*)(void *)>(sym("eglGetDisplay"));
        auto initialize = reinterpret_cast<EGLBoolean (*)(EGLDisplay, EGLint *, EGLint *)>(sym("eglInitialize"));
        auto bindApi = reinterpret_cast<EGLBoolean (*)(unsigned int)>(sym("eglBindAPI"));
        auto chooseConfig = reinterpret_cast<EGLBoolean (*)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *)>(sym("eglChooseConfig"));
        auto createContext = reinterpret_cast<EGLContext (*)(EGLDisplay, EGLConfig, EGLContext, const EGLint *)>(sym("eglCreateContext"));
        auto createPbuffer = reinterpret_cast<EGLSurface (*)(EGLDisplay, EGLConfig, const EGLint *)>(sym("eglCreatePbufferSurface"));
        mMakeCurrent = reinterpret_cast<decltype(mMakeCurrent)>(sym("eglMakeCurrent"));
        mGetProcAddress = reinterpret_cast<decltype(mGetProcAddress)>(sym("eglGetProcAddress"));
        mDestroyContext = reinterpret_cast<decltype(mDestroyContext)>(sym("eglDestroyContext"));
        mDestroySurface = reinterpret_cast<decltype(mDestroySurface)>(sym("eglDestroySurface"));
        mTerminate = reinterpret_cast<decltype(mTerminate)>(sym("eglTerminate"));
        if (!getDisplay || !initialize || !bindApi || !chooseConfig || !createContext || !createPbuffer || !mMakeCurrent || !mGetProcAddress) {
            error = "libEGL is missing entry points";
            return false;
        }

        mDisplay = getDisplay(nullptr);
        EGLint major = 0, minor = 0;
        if (!mDisplay || !initialize(mDisplay, &major, &minor)) { error = "eglInitialize failed"; mDisplay = nullptr; return false; }

#if defined(__ANDROID__)
        mEs = true;
#else
        mEs = !bindApi(0x30A2); // EGL_OPENGL_API; fall back to GLES 3 when desktop GL isn't offered
#endif
        if (mEs && !bindApi(0x30A0)) { error = "eglBindAPI failed"; return false; }

        const EGLint configAttribs[] = {0x3033, 0x0001,                       // SURFACE_TYPE = PBUFFER
                                        0x3040, mEs ? 0x0040 : 0x0008,        // RENDERABLE_TYPE
                                        0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8, 0x3025, 24,
                                        0x3038};
        EGLConfig config = nullptr;
        EGLint count = 0;
        if (!chooseConfig(mDisplay, configAttribs, &config, 1, &count) || count < 1) { error = "no EGL config"; return false; }

        const EGLint glAttribs[] = {0x3098, 3, 0x30FB, 3, 0x30FD, 0x1, 0x3038}; // 3.3 core
        const EGLint esAttribs[] = {0x3098, 3, 0x3038};                         // ES 3.0
        mContext = createContext(mDisplay, config, nullptr, mEs ? esAttribs : glAttribs);
        if (!mContext) { error = "eglCreateContext failed"; return false; }
        const EGLint pbufferAttribs[] = {0x3057, 1, 0x3056, 1, 0x3038};
        mSurface = createPbuffer(mDisplay, config, pbufferAttribs);
        if (!mSurface || !mMakeCurrent(mDisplay, mSurface, mSurface, mContext)) { error = "eglMakeCurrent failed"; return false; }

        // Pre-1.5 EGL may not hand out core entry points, so keep the GL library itself around.
        static const char *const esLibs[] = {"libGLESv2.so.2", "libGLESv2.so", nullptr};
        static const char *const glLibs[] = {"libOpenGL.so.0", "libGL.so.1", "libGL.so", nullptr};
        for (const char *const *name = mEs ? esLibs : glLibs; *name && !mGlLib; ++name)
            mGlLib = dlopen(*name, RTLD_NOW | RTLD_LOCAL);
        return true;
    }

    bool IsEs() const override { return mEs; }
    void *GetProc(const char *name) override {
        if (mGlLib)
            if (void *p = dlsym(mGlLib, name))
                return p;
        return mGetProcAddress ? mGetProcAddress(name) : nullptr;
    }

private:
    void *mEgl {};
    void *mGlLib {};
    bool mEs {};
    EGLDisplay mDisplay {};
    EGLContext mContext {};
    EGLSurface mSurface {};
    EGLBoolean (*mMakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) {};
    void *(*mGetProcAddress)(const char *) {};
    EGLBoolean (*mDestroyContext)(EGLDisplay, EGLContext) {};
    EGLBoolean (*mDestroySurface)(EGLDisplay, EGLSurface) {};
    EGLBoolean (*mTerminate)(EGLDisplay) {};
};
#endif

class OpenGlBackend : public Backend {
public:
    ~OpenGlBackend() override {
        if (!mContext)
            return;
        for (auto &[key, mesh] : mMeshes)
            FreeMesh(mesh);
        for (auto &[key, tex] : mTextures)
            gl.DeleteTextures(1, &tex.Name);
        DestroyTarget();
        if (mProgram)
            gl.DeleteProgram(mProgram);
    }

    bool Init(std::unique_ptr<GlContext> context, std::string &error) {
        mContext = std::move(context);
        std::string missing;
        if (!gl.Load([&](const char *n) { return mContext->GetProc(n); }, missing)) {
            error = "OpenGL 3.3 / GLES 3 entry point missing: " + missing;
            return false;
        }
        const char *version = reinterpret_cast<const char *>(gl.GetString(GL_VERSION));
        const char *renderer = reinterpret_cast<const char *>(gl.GetString(GL_RENDERER));
        mDescription = std::string("opengl (") + (renderer ? renderer : "?") + ", " + (version ? version : "?") + ")";

        const std::string header = mContext->IsEs() ? "#version 300 es\nprecision highp float;\n" : "#version 330 core\n";
        const GLuint vs = Compile(GL_VERTEX_SHADER, header + kVertexShader, error);
        const GLuint fs = vs ? Compile(GL_FRAGMENT_SHADER, header + kFragmentShader, error) : 0;
        if (!vs || !fs) {
            if (vs) gl.DeleteShader(vs);
            return false;
        }
        mProgram = gl.CreateProgram();
        gl.AttachShader(mProgram, vs);
        gl.AttachShader(mProgram, fs);
        gl.BindAttribLocation(mProgram, 0, "aPos");
        gl.BindAttribLocation(mProgram, 1, "aNormal");
        gl.BindAttribLocation(mProgram, 2, "aUv");
        gl.BindAttribLocation(mProgram, 3, "aColor");
        gl.LinkProgram(mProgram);
        gl.DeleteShader(vs);
        gl.DeleteShader(fs);
        GLint linked = 0;
        gl.GetProgramiv(mProgram, GL_LINK_STATUS, &linked);
        if (!linked) {
            char log[1024] {};
            gl.GetProgramInfoLog(mProgram, sizeof(log) - 1, nullptr, log);
            error = std::string("shader link failed: ") + log;
            return false;
        }
        gl.GetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &mMaxSize);
        mU.Mvp = gl.GetUniformLocation(mProgram, "uMvp");
        mU.World = gl.GetUniformLocation(mProgram, "uWorld");
        mU.NormalMat = gl.GetUniformLocation(mProgram, "uNormalMat");
        mU.Color = gl.GetUniformLocation(mProgram, "uColor");
        mU.Opacity = gl.GetUniformLocation(mProgram, "uOpacity");
        mU.Mode = gl.GetUniformLocation(mProgram, "uMode");
        mU.Tex = gl.GetUniformLocation(mProgram, "uTex");
        mU.NormalMode = gl.GetUniformLocation(mProgram, "uNormalMode");
        mU.HasNormalMap = gl.GetUniformLocation(mProgram, "uHasNormalMap");
        mU.HasDetail = gl.GetUniformLocation(mProgram, "uHasDetail");
        mU.Planar = gl.GetUniformLocation(mProgram, "uPlanar");
        mU.NormalMap = gl.GetUniformLocation(mProgram, "uNormalMap");
        mU.DetailMap = gl.GetUniformLocation(mProgram, "uDetailMap");
        mU.FrameR = gl.GetUniformLocation(mProgram, "uFrameR");
        mU.FramePos = gl.GetUniformLocation(mProgram, "uFramePos");
        mU.Tangent = gl.GetUniformLocation(mProgram, "uTangent");
        mU.FaceStuds = gl.GetUniformLocation(mProgram, "uFaceStuds");
        mU.MapScale = gl.GetUniformLocation(mProgram, "uMapScale");
        mU.DetailScale = gl.GetUniformLocation(mProgram, "uDetailScale");
        mU.DetailStrength = gl.GetUniformLocation(mProgram, "uDetailStrength");
        mU.Unlit = gl.GetUniformLocation(mProgram, "uUnlit");
        mU.Blend = gl.GetUniformLocation(mProgram, "uBlend");
        mU.Ambient = gl.GetUniformLocation(mProgram, "uAmbient");
        mU.SunColor = gl.GetUniformLocation(mProgram, "uSunColor");
        mU.SunDir = gl.GetUniformLocation(mProgram, "uSunDir");
        mU.CamPos = gl.GetUniformLocation(mProgram, "uCamPos");
        mU.Physical = gl.GetUniformLocation(mProgram, "uPhysical");
        mU.BackLight = gl.GetUniformLocation(mProgram, "uBackLight");
        mU.Exposure = gl.GetUniformLocation(mProgram, "uExposure");
        mU.Tone = gl.GetUniformLocation(mProgram, "uTone");
        mU.ToneScale = gl.GetUniformLocation(mProgram, "uToneScale");
        mU.UvScale = gl.GetUniformLocation(mProgram, "uUvScale");
        mU.UvOffset = gl.GetUniformLocation(mProgram, "uUvOffset");
        return true;
    }

    BackendType GetType() const override { return BackendType::OpenGL; }
    std::string Describe() const override { return mDescription; }

    bool Draw(const Scene &scene, const Camera &camera, int width, int height, Image &out, std::string *error) override {
        if (width <= 0 || height <= 0 || width > mMaxSize || height > mMaxSize) {
            if (error) *error = "image size exceeds the GPU's limit";
            return false;
        }
        if (!EnsureTarget(width, height)) {
            if (error) *error = "could not create an offscreen framebuffer";
            return false;
        }
        PruneCaches();

        gl.BindFramebuffer(GL_FRAMEBUFFER, mFbo);
        gl.Viewport(0, 0, width, height);
        gl.ClearColor(0, 0, 0, 0);
        gl.DepthMask(1);
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.Disable(GL_CULL_FACE);
        gl.UseProgram(mProgram);
        gl.ActiveTexture(GL_TEXTURE0);
        gl.Uniform1i(mU.Tex, 0);
        gl.Uniform1i(mU.NormalMap, 1);
        gl.Uniform1i(mU.DetailMap, 2);

        const Matrix4 view = Matrix4::FromCFrame(camera.CFrame.Inverse());
        const Matrix4 proj = Matrix4::Perspective(Radians(camera.FieldOfView), static_cast<float>(width) / height, camera.Near, camera.Far);
        const Matrix4 viewProj = proj * view;
        const Vector3 camPos = camera.CFrame.Position;
        const Lighting &l = scene.Lighting;
        gl.Uniform3f(mU.Ambient, l.Ambient.R, l.Ambient.G, l.Ambient.B);
        gl.Uniform3f(mU.SunColor, l.SunColor.R, l.SunColor.G, l.SunColor.B);
        const Vector3 sunDir = SunDirectionFor(l, camera);
        gl.Uniform3f(mU.SunDir, sunDir.X, sunDir.Y, sunDir.Z);
        gl.Uniform3f(mU.CamPos, camPos.X, camPos.Y, camPos.Z);
        gl.Uniform1i(mU.Physical, l.Physical ? 1 : 0);
        gl.Uniform3f(mU.BackLight, l.BackLight.R, l.BackLight.G, l.BackLight.B);
        gl.Uniform1f(mU.Exposure, l.Exposure);
        gl.Uniform4f(mU.Tone, l.Tone.A, l.Tone.B, l.Tone.C, l.Tone.D);
        gl.Uniform1f(mU.ToneScale, l.Tone.Scale);

        mBoundVao = 0;
        mBoundTex = 0;
        mTranslucent.clear();
        gl.DepthFunc(GL_LESS);
        gl.Disable(GL_BLEND);
        gl.Uniform1i(mU.Blend, 0);
        for (size_t i = 0; i < scene.Items.size(); ++i) {
            const DrawItem &item = scene.Items[i];
            if (!item.Mesh || item.Mesh->Empty() || item.Material.Transparency >= 0.999f)
                continue;
            const Matrix4 mvp = viewProj * item.World;
            if (BoundsOutsideFrustum(item.Mesh->Bounds, mvp))
                continue;
            if (ItemIsTranslucent(item.Material)) {
                const Vector3 d = item.World.PointToWorldSpace(item.Mesh->Bounds.Center()) - camPos;
                mTranslucent.push_back({d.Dot(d), i});
                continue;
            }
            DrawOne(item, mvp);
        }

        // Back to front by item; the software backend sorts by triangle, which only differs where
        // translucent meshes interpenetrate.
        if (!mTranslucent.empty()) {
            std::stable_sort(mTranslucent.begin(), mTranslucent.end(), [](auto &a, auto &b) { return a.first > b.first; });
            gl.Enable(GL_BLEND);
            gl.BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            gl.DepthMask(0);
            gl.DepthFunc(GL_LEQUAL);
            gl.Uniform1i(mU.Blend, 1);
            for (auto &[distanceSq, index] : mTranslucent) {
                const DrawItem &item = scene.Items[index];
                DrawOne(item, viewProj * item.World);
            }
            gl.DepthMask(1);
            gl.Disable(GL_BLEND);
        }
        if (mBoundVao != 0)
            gl.BindVertexArray(0);

        out = Image(width, height);
        gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
        mReadback.resize(out.Pixels.size());
        gl.ReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, mReadback.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

        // Rows come back bottom-up and premultiplied.
        const size_t stride = static_cast<size_t>(width) * 4;
        for (int y = 0; y < height; ++y) {
            const uint8_t *src = &mReadback[stride * (height - 1 - y)];
            uint8_t *dst = &out.Pixels[stride * y];
            for (int x = 0; x < width; ++x) {
                const uint8_t *s = src + x * 4;
                uint8_t *d = dst + x * 4;
                const uint8_t a = s[3];
                if (a == 255) {
                    std::memcpy(d, s, 4);
                } else if (a == 0) {
                    d[0] = d[1] = d[2] = d[3] = 0;
                } else {
                    const int half = a >> 1;
                    d[0] = static_cast<uint8_t>(std::min(255, (s[0] * 255 + half) / a));
                    d[1] = static_cast<uint8_t>(std::min(255, (s[1] * 255 + half) / a));
                    d[2] = static_cast<uint8_t>(std::min(255, (s[2] * 255 + half) / a));
                    d[3] = a;
                }
            }
        }
        CompositeBackground(out, scene.Background);
        return true;
    }

private:
    struct GpuMesh {
        std::weak_ptr<const Mesh> Owner;
        GLuint Vao {}, Vbo {}, Ibo {};
        GLsizei Count {};
    };
    struct GpuTexture {
        std::weak_ptr<const Image> Owner;
        GLuint Name {};
        GLint Wrap {0};
    };
    struct Uniforms {
        GLint Mvp {-1}, World {-1}, NormalMat {-1};
        GLint NormalMode {-1}, HasNormalMap {-1}, HasDetail {-1}, Planar {-1}, NormalMap {-1}, DetailMap {-1};
        GLint FrameR {-1}, FramePos {-1}, Tangent {-1}, FaceStuds {-1}, MapScale {-1}, DetailScale {-1}, DetailStrength {-1};
        GLint Color {-1}, Opacity {-1}, Mode {-1}, Tex {-1}, Unlit {-1}, Blend {-1};
        GLint Ambient {-1}, SunColor {-1}, SunDir {-1}, CamPos {-1};
        GLint Physical {-1}, BackLight {-1}, Exposure {-1}, Tone {-1}, ToneScale {-1};
        GLint UvScale {-1}, UvOffset {-1};
    };

    GlApi gl;
    std::unique_ptr<GlContext> mContext;
    std::string mDescription;
    GLuint mProgram {};
    Uniforms mU;
    GLint mMaxSize {4096};
    GLuint mFbo {}, mColorRb {}, mDepthRb {};
    int mTargetW {}, mTargetH {};
    GLuint mBoundVao {}, mBoundTex {};
    std::unordered_map<const Mesh *, GpuMesh> mMeshes;
    std::unordered_map<const Image *, GpuTexture> mTextures;
    std::unordered_map<const Image *, std::pair<std::weak_ptr<const Image>, bool>> mTranslucencyCache;
    std::vector<std::pair<float, size_t>> mTranslucent;
    std::vector<uint8_t> mReadback;

    static bool BoundsOutsideFrustum(const Region3 &bounds, const Matrix4 &mvp) {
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

    GLuint Compile(GLenum type, const std::string &source, std::string &error) {
        const GLuint shader = gl.CreateShader(type);
        const char *src = source.c_str();
        gl.ShaderSource(shader, 1, &src, nullptr);
        gl.CompileShader(shader);
        GLint ok = 0;
        gl.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024] {};
            gl.GetShaderInfoLog(shader, sizeof(log) - 1, nullptr, log);
            error = std::string("shader compile failed: ") + log;
            gl.DeleteShader(shader);
            return 0;
        }
        return shader;
    }

    void DestroyTarget() {
        if (mFbo) gl.DeleteFramebuffers(1, &mFbo);
        if (mColorRb) gl.DeleteRenderbuffers(1, &mColorRb);
        if (mDepthRb) gl.DeleteRenderbuffers(1, &mDepthRb);
        mFbo = mColorRb = mDepthRb = 0;
        mTargetW = mTargetH = 0;
    }

    bool EnsureTarget(int w, int h) {
        if (mFbo && mTargetW == w && mTargetH == h)
            return true;
        DestroyTarget();
        gl.GenFramebuffers(1, &mFbo);
        gl.GenRenderbuffers(1, &mColorRb);
        gl.GenRenderbuffers(1, &mDepthRb);
        gl.BindRenderbuffer(GL_RENDERBUFFER, mColorRb);
        gl.RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
        gl.BindRenderbuffer(GL_RENDERBUFFER, mDepthRb);
        gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        gl.BindFramebuffer(GL_FRAMEBUFFER, mFbo);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, mColorRb);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, mDepthRb);
        const bool complete = gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        if (!complete) {
            DestroyTarget();
            return false;
        }
        mTargetW = w;
        mTargetH = h;
        return true;
    }

    void FreeMesh(GpuMesh &m) {
        gl.DeleteVertexArrays(1, &m.Vao);
        gl.DeleteBuffers(1, &m.Vbo);
        gl.DeleteBuffers(1, &m.Ibo);
    }

    // GPU copies live as long as the scene that owns the mesh or image, so an interactive preview
    // re-rendering the same scene uploads once.
    void PruneCaches() {
        for (auto it = mMeshes.begin(); it != mMeshes.end();) {
            if (it->second.Owner.expired()) { FreeMesh(it->second); it = mMeshes.erase(it); }
            else ++it;
        }
        for (auto it = mTextures.begin(); it != mTextures.end();) {
            if (it->second.Owner.expired()) { gl.DeleteTextures(1, &it->second.Name); it = mTextures.erase(it); }
            else ++it;
        }
        for (auto it = mTranslucencyCache.begin(); it != mTranslucencyCache.end();) {
            if (it->second.first.expired()) it = mTranslucencyCache.erase(it);
            else ++it;
        }
    }

    const GpuMesh &Upload(const MeshPtr &mesh) {
        auto it = mMeshes.find(mesh.get());
        if (it != mMeshes.end() && !it->second.Owner.expired())
            return it->second;
        if (it != mMeshes.end()) {
            FreeMesh(it->second);
            mMeshes.erase(it);
        }
        GpuMesh gm;
        gm.Owner = mesh;
        gm.Count = static_cast<GLsizei>(mesh->Indices.size());
        gl.GenVertexArrays(1, &gm.Vao);
        gl.BindVertexArray(gm.Vao);
        gl.GenBuffers(1, &gm.Vbo);
        gl.BindBuffer(GL_ARRAY_BUFFER, gm.Vbo);
        gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh->Vertices.size() * sizeof(Vertex)), mesh->Vertices.data(), GL_STATIC_DRAW);
        gl.GenBuffers(1, &gm.Ibo);
        gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, gm.Ibo);
        gl.BufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh->Indices.size() * sizeof(uint32_t)), mesh->Indices.data(), GL_STATIC_DRAW);
        const GLsizei stride = static_cast<GLsizei>(sizeof(Vertex));
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 3, GL_FLOAT, 0, stride, reinterpret_cast<const void *>(offsetof(Vertex, Pos)));
        gl.EnableVertexAttribArray(1);
        gl.VertexAttribPointer(1, 3, GL_FLOAT, 0, stride, reinterpret_cast<const void *>(offsetof(Vertex, Normal)));
        gl.EnableVertexAttribArray(2);
        gl.VertexAttribPointer(2, 2, GL_FLOAT, 0, stride, reinterpret_cast<const void *>(offsetof(Vertex, Uv)));
        gl.EnableVertexAttribArray(3);
        gl.VertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, 1, stride, reinterpret_cast<const void *>(offsetof(Vertex, Rgba)));
        mBoundVao = gm.Vao;
        return mMeshes[mesh.get()] = gm;
    }

    GpuTexture &UploadTexture(const ImagePtr &image) {
        auto it = mTextures.find(image.get());
        if (it != mTextures.end() && !it->second.Owner.expired())
            return it->second;
        if (it != mTextures.end()) {
            gl.DeleteTextures(1, &it->second.Name);
            mTextures.erase(it);
        }
        GpuTexture t;
        t.Owner = image;
        gl.GenTextures(1, &t.Name);
        gl.BindTexture(GL_TEXTURE_2D, t.Name);
        mBoundTex = t.Name;
        gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image->Width, image->Height, 0, GL_RGBA, GL_UNSIGNED_BYTE, image->Pixels.data());
        gl.GenerateMipmap(GL_TEXTURE_2D);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.TexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, 8.0f);
        return mTextures[image.get()] = t;
    }

    void BindRepeating(GLenum unit, const ImagePtr &image) {
        gl.ActiveTexture(unit);
        GpuTexture &tex = UploadTexture(image);
        gl.BindTexture(GL_TEXTURE_2D, tex.Name);
        if (tex.Wrap != GL_REPEAT) {
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            tex.Wrap = GL_REPEAT;
        }
        gl.ActiveTexture(GL_TEXTURE0);
        mBoundTex = 0;
    }

    void BindNormals(const DrawItem &item, const Material &m) {
        const NormalMapping *nm = m.Unlit ? nullptr : m.Normals.get();
        gl.Uniform1i(mU.NormalMode, nm ? (nm->Encoding == NormalEncoding::AlphaGreen ? 1 : 2) : 0);
        if (!nm)
            return;
        const bool hasMap = nm->Map && !nm->Map->Empty();
        const bool hasDetail = nm->Detail && !nm->Detail->Empty();
        gl.Uniform1i(mU.HasNormalMap, hasMap ? 1 : 0);
        gl.Uniform1i(mU.HasDetail, hasDetail ? 1 : 0);
        if (hasMap)
            BindRepeating(GL_TEXTURE0 + 1, nm->Map);
        if (hasDetail)
            BindRepeating(GL_TEXTURE0 + 2, nm->Detail);
        gl.Uniform1i(mU.Planar, nm->Planar ? 1 : 0);
        gl.UniformMatrix3fv(mU.FrameR, 1, 1, nm->Frame.R.M.data());
        gl.Uniform3f(mU.FramePos, nm->Frame.Position.X, nm->Frame.Position.Y, nm->Frame.Position.Z);
        Vector3 t = item.World.VectorToWorldSpace(nm->Tangent);
        t = t.Dot(t) > 1e-12f ? t.Unit() : Vector3(1, 0, 0);
        gl.Uniform3f(mU.Tangent, t.X, t.Y, t.Z);
        gl.Uniform2f(mU.FaceStuds, nm->FaceStuds.X, nm->FaceStuds.Y);
        gl.Uniform2f(mU.MapScale, nm->MapScale.X, nm->MapScale.Y);
        gl.Uniform2f(mU.DetailScale, nm->DetailScale.X, nm->DetailScale.Y);
        gl.Uniform1f(mU.DetailStrength, nm->DetailStrength);
    }

    void DrawOne(const DrawItem &item, const Matrix4 &mvp) {
        const Material &m = item.Material;
        const GpuMesh &gm = Upload(item.Mesh);
        const Matrix3 nm = item.World.NormalMatrix();
        gl.UniformMatrix4fv(mU.Mvp, 1, 1, mvp.M.data());
        gl.UniformMatrix4fv(mU.World, 1, 1, item.World.M.data());
        gl.UniformMatrix3fv(mU.NormalMat, 1, 1, nm.M.data());
        gl.Uniform3f(mU.Color, m.Color.R, m.Color.G, m.Color.B);
        gl.Uniform1f(mU.Opacity, 1.0f - m.Transparency);
        gl.Uniform1i(mU.Unlit, m.Unlit ? 1 : 0);
        gl.Uniform2f(mU.UvScale, m.UvScale.X, m.UvScale.Y);
        gl.Uniform2f(mU.UvOffset, m.UvOffset.X, m.UvOffset.Y);
        const bool textured = m.Texture && !m.Texture->Empty() && m.Mode != TextureMode::None;
        gl.Uniform1i(mU.Mode, textured ? ModeIndex(m.Mode) : 0);
        if (textured) {
            GpuTexture &tex = UploadTexture(m.Texture);
            if (mBoundTex != tex.Name) {
                gl.BindTexture(GL_TEXTURE_2D, tex.Name);
                mBoundTex = tex.Name;
            }
            const GLint wrap = m.Tile ? GL_REPEAT : GL_CLAMP_TO_EDGE;
            if (tex.Wrap != wrap) {
                gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
                gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
                tex.Wrap = wrap;
            }
        }
        BindNormals(item, m);
        if (mBoundVao != gm.Vao) {
            gl.BindVertexArray(gm.Vao);
            mBoundVao = gm.Vao;
        }
        gl.DrawElements(GL_TRIANGLES, gm.Count, GL_UNSIGNED_INT, nullptr);
    }
};
}

std::unique_ptr<Backend> NoobWarrior::Render::CreateOpenGlBackend(std::string *error) {
    std::string err;
#if defined(NW_GL_WGL)
    auto context = std::make_unique<WglContext>();
#else
    auto context = std::make_unique<EglContext>();
#endif
    if (!context->Create(err)) {
        if (error) *error = err;
        return nullptr;
    }
    auto backend = std::make_unique<OpenGlBackend>();
    if (!backend->Init(std::move(context), err)) {
        if (error) *error = err;
        return nullptr;
    }
    return backend;
}
#else
std::unique_ptr<Backend> NoobWarrior::Render::CreateOpenGlBackend(std::string *error) {
    if (error)
        *error = "hardware rendering is not available on this platform";
    return nullptr;
}
#endif
