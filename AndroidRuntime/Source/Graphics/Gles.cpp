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
// File: Gles.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Loads ANGLE, registers the generated GLES/EGL thunks as bionic
//              symbols, and implements the entry points that need translation:
//              ANativeWindow is a Win32 window, and callbacks the engine hands
//              to EGL/GLES are dropped because ANGLE would call them with the
//              Windows calling convention.
#include "Gles.h"
#include "../Window.h"
#include "../Jni.h"
#include "../Platform.h"
#include "../Runtime.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <atomic>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace NoobWarrior::Android {

namespace {

#ifdef _WIN32
using LibraryHandle = HMODULE;
void *LibrarySymbol(LibraryHandle m, const char *name) { return (void *)GetProcAddress(m, name); }
#else
using LibraryHandle = void *;
void *LibrarySymbol(LibraryHandle m, const char *name) { return dlsym(m, name); }
#endif

std::mutex sLibMutex;
std::unordered_map<std::string, LibraryHandle> sLibs;

LibraryHandle LoadAngle(const char *library) {
    std::lock_guard lock(sLibMutex);
    auto it = sLibs.find(library);
    if (it != sLibs.end())
        return it->second;
#ifdef _WIN32
    std::wstring path = (ExecutableDir() / (std::string(library) + ".dll")).wstring();
    HMODULE m = LoadLibraryW(path.c_str());
    if (!m)
        Log("[gles] could not load %s.dll next to the runtime (error %lu)", library, GetLastError());
#else
    const std::filesystem::path path = ExecutableDir() / (std::string(library) + ".dylib");
    void *m = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!m)
        Log("[gles] could not load %s.dylib next to the runtime (%s)", library, dlerror());
#endif
    sLibs[library] = m;
    return m;
}


void *FindThunk(const char *name) {
    static const std::unordered_map<std::string, void *> table = [] {
        std::unordered_map<std::string, void *> t;
        for (size_t i = 0; i < kGlesThunkCount; i++)
            t.emplace(kGlesThunks[i].name, kGlesThunks[i].function);
        return t;
    }();
    auto it = table.find(name);
    return it == table.end() ? FindRegisteredSymbol(name) : it->second;
}


}

void RegisterGlesThunks() {
    for (size_t i = 0; i < kGlesThunkCount; i++)
        if (!FindRegisteredSymbol(kGlesThunks[i].name))
            RegisterSymbol(kGlesThunks[i].name, kGlesThunks[i].function);
}

void *ResolveGles(const char *library, const char *name) {
    LibraryHandle m = LoadAngle(library);
    void *p = m ? LibrarySymbol(m, name) : nullptr;
    if (!p && strcmp(library, "libEGL") != 0)
        if (LibraryHandle egl = LoadAngle("libEGL"))
            p = LibrarySymbol(egl, name);
    if (!p)
        Log("[gles] %s is not provided by ANGLE", name);
    return p;
}


}

using namespace NoobWarrior::Android;

namespace {

using EglPtr = void *;
using EglGetDisplayFn = EglPtr (*)(EglPtr);
using EglCreateWindowSurfaceFn = EglPtr (*)(EglPtr, EglPtr, EglPtr, const int32_t *);

}

BIONIC_FN(void *, eglGetProcAddress, const char *name) {
    void *p = FindRegisteredSymbol(name);
    if (!p)
        p = FindThunk(name);
    Log("[gles] eglGetProcAddress(%s)%s", name, p ? "" : " has no thunk");
    return p;
}

BIONIC_FN(void *, eglGetDisplay, void *native) {
    static auto fn = (EglGetDisplayFn)ResolveGles("libEGL", "eglGetDisplay");
    return fn ? fn(native) : nullptr;
}

BIONIC_FN(void *, eglCreateWindowSurface, void *dpy, void *config, GameWindow *window, const int32_t *attribs) {
    static auto fn = (EglCreateWindowSurfaceFn)ResolveGles("libEGL", "eglCreateWindowSurface");
    if (!fn || !window)
        return nullptr;
    void *surface = fn(dpy, config, window->nativeHandle, attribs);
    Log("[gles] eglCreateWindowSurface -> %p (%dx%d)", surface, window->width.load(), window->height.load());
    return surface;
}

BIONIC_FN(void, glDebugMessageCallback, void *, const void *) {}
BIONIC_FN(void, glDebugMessageCallbackKHR, void *, const void *) {}
BIONIC_FN(void, eglSetBlobCacheFuncsANDROID, void *, void *, void *) {}
BIONIC_FN(int32_t, eglDebugMessageControlKHR, void *, const int64_t *) { return 0x3000; }

BIONIC_FN(GameWindow *, ANativeWindow_fromSurface, void *, JObject *surface) {
    if (!surface)
        return nullptr;
    auto it = surface->fields.find("nwWindow");
    return it == surface->fields.end() ? nullptr : (GameWindow *)(uintptr_t)it->second.i;
}
BIONIC_FN(void, ANativeWindow_acquire, GameWindow *w) {
    if (w) w->refs++;
}
BIONIC_FN(void, ANativeWindow_release, GameWindow *w) {
    if (w) w->refs--;
}
BIONIC_FN(int32_t, ANativeWindow_getWidth, GameWindow *w) { return GameWindowWidth(w); }
BIONIC_FN(int32_t, ANativeWindow_getHeight, GameWindow *w) { return GameWindowHeight(w); }

extern "C" SYSV uint32_t nw_eglSwapBuffers(void *, void *);
extern "C" SYSV uint32_t nw_eglMakeCurrent(void *, void *, void *, void *);
extern "C" SYSV void *nw_eglCreateContext(void *, void *, void *, const int32_t *);
extern "C" SYSV uint32_t nw_eglChooseConfig(void *, const int32_t *, void **, int32_t, int32_t *);
extern "C" SYSV int32_t nw_eglGetError();

namespace {
std::atomic<long> sSwaps{0};
}


BIONIC_FN(uint32_t, eglSwapBuffers, void *dpy, void *surface) {
    uint32_t r = nw_eglSwapBuffers(dpy, surface);
    long n = ++sSwaps;
    if (n <= 3 || (n % 600) == 0 || !r)
        Log("[gles] eglSwapBuffers #%ld surface=%p -> %u%s", n, surface, r, r ? "" : " (failed)");
    if (r)
        MarkAppSurfacePresented();
    return r;
}

BIONIC_FN(uint32_t, eglMakeCurrent, void *dpy, void *draw, void *read, void *ctx) {
    uint32_t r = nw_eglMakeCurrent(dpy, draw, read, ctx);
    Log("[gles] eglMakeCurrent draw=%p ctx=%p -> %u (error 0x%x)", draw, ctx, r, r ? 0x3000 : nw_eglGetError());
    return r;
}

BIONIC_FN(void *, eglCreateContext, void *dpy, void *config, void *share, const int32_t *attribs) {
    void *c = nw_eglCreateContext(dpy, config, share, attribs);
    Log("[gles] eglCreateContext -> %p (error 0x%x)", c, c ? 0x3000 : nw_eglGetError());
    return c;
}

BIONIC_FN(uint32_t, eglChooseConfig, void *dpy, const int32_t *attribs, void **configs, int32_t size, int32_t *count) {
    uint32_t r = nw_eglChooseConfig(dpy, attribs, configs, size, count);
    Log("[gles] eglChooseConfig -> %u, %d configs", r, count ? *count : -1);
    return r;
}

extern "C" SYSV void nw_glClear(uint32_t);
extern "C" SYSV void nw_glDrawElements(uint32_t, int32_t, uint32_t, const void *);
extern "C" SYSV uint32_t nw_eglSwapBuffersWithDamageKHR(void *, void *, const int32_t *, int32_t);
extern "C" SYSV uint32_t nw_eglSwapBuffersWithDamageEXT(void *, void *, const int32_t *, int32_t);

namespace {
std::atomic<long> sClears{0}, sDraws{0};
}

BIONIC_FN(void, glClear, uint32_t mask) {
    long n = ++sClears;
    if (n <= 3 || n % 600 == 0)
        Log("[gles] glClear #%ld (thread %lu)", n, (unsigned long)HostThreadId());
    nw_glClear(mask);
}
BIONIC_FN(void, glDrawElements, uint32_t mode, int32_t count, uint32_t type, const void *idx) {
    long n = ++sDraws;
    if (n == 1 || n % 5000 == 0)
        Log("[gles] glDrawElements #%ld", n);
    nw_glDrawElements(mode, count, type, idx);
}
BIONIC_FN(uint32_t, eglSwapBuffersWithDamageKHR, void *d, void *s, const int32_t *r, int32_t n) {
    Log("[gles] eglSwapBuffersWithDamageKHR");
    return nw_eglSwapBuffersWithDamageKHR(d, s, r, n);
}
BIONIC_FN(uint32_t, eglSwapBuffersWithDamageEXT, void *d, void *s, const int32_t *r, int32_t n) {
    Log("[gles] eglSwapBuffersWithDamageEXT");
    return nw_eglSwapBuffersWithDamageEXT(d, s, r, n);
}
