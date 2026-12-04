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
// File: GenerateGlesThunks.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Generates System V wrappers for every GLES and EGL entry point so
//              the Android client can call ANGLE. Usage:
//              GenerateGlesThunks <ndk sysroot/usr/include> <output .cpp>
#include "ThunkGen.h"

#include <cstdio>
#include <regex>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace ThunkGen;

namespace {

const std::pair<const char *, const char *> kHeaders[] = {
    {"GLES3/gl32.h", "libGLESv2"},
    {"GLES2/gl2ext.h", "libGLESv2"},
    {"EGL/egl.h", "libEGL"},
    {"EGL/eglext.h", "libEGL"},
};

const std::set<std::string> kHandWritten = {
    "eglGetProcAddress", "eglCreateWindowSurface", "eglCreatePlatformWindowSurface",
    "eglCreatePlatformWindowSurfaceEXT", "eglGetDisplay", "glDebugMessageCallback",
    "glDebugMessageCallbackKHR", "eglSetBlobCacheFuncsANDROID", "eglDebugMessageControlKHR",
};

// The NDK headers pull their types from platform headers that don't build on
// Windows, so the generated file declares them itself.
const char *kTypedefs = R"(typedef unsigned int GLenum;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef void GLvoid;
typedef signed char GLbyte;
typedef unsigned char GLubyte;
typedef short GLshort;
typedef unsigned short GLushort;
typedef int GLint;
typedef unsigned int GLuint;
typedef int GLclampx;
typedef int GLsizei;
typedef float GLfloat;
typedef float GLclampf;
typedef double GLdouble;
typedef double GLclampd;
typedef char GLchar;
typedef char GLcharARB;
typedef unsigned short GLhalf;
typedef int GLfixed;
typedef long long GLintptr;
typedef long long GLsizeiptr;
typedef long long GLint64;
typedef unsigned long long GLuint64;
typedef long long GLint64EXT;
typedef unsigned long long GLuint64EXT;
typedef struct __GLsync *GLsync;
typedef void *GLeglImageOES;
typedef void *GLeglClientBufferEXT;
typedef void *GLDEBUGPROC;
typedef void *GLDEBUGPROCKHR;
typedef void *GLVULKANPROCNV;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;
typedef int EGLint;
typedef long long EGLAttrib;
typedef long long EGLAttribKHR;
typedef void *EGLConfig;
typedef void *EGLContext;
typedef void *EGLDisplay;
typedef void *EGLSurface;
typedef void *EGLClientBuffer;
typedef void *EGLImage;
typedef void *EGLImageKHR;
typedef void *EGLSync;
typedef void *EGLSyncKHR;
typedef void *EGLSyncNV;
typedef void *EGLStreamKHR;
typedef void *EGLDeviceEXT;
typedef void *EGLOutputLayerEXT;
typedef void *EGLOutputPortEXT;
typedef void *EGLObjectKHR;
typedef void *EGLLabelKHR;
typedef void *EGLNativeDisplayType;
typedef void *EGLNativeWindowType;
typedef void *EGLNativePixmapType;
typedef void *EGLNativeFileDescriptorKHR_ptr;
typedef int EGLNativeFileDescriptorKHR;
typedef unsigned long long EGLTime;
typedef unsigned long long EGLTimeKHR;
typedef unsigned long long EGLTimeNV;
typedef unsigned long long EGLuint64KHR;
typedef unsigned long long EGLuint64NV;
typedef long long EGLnsecsANDROID;
typedef long long EGLsizeiANDROID;
typedef void *EGLSetBlobFuncANDROID;
typedef void *EGLGetBlobFuncANDROID;
typedef void *EGLDEBUGPROCKHR;
typedef void *EGLFrameTokenANGLE_ptr;
typedef unsigned long long EGLFrameTokenANGLE;
typedef void (*__eglMustCastToProperFunctionPointerType)(void);
struct AHardwareBuffer;
struct EGLClientPixmapHI;
)";

struct Proto {
    std::string name, ret, lib;
    std::vector<Arg> args;
};

std::vector<Arg> SplitArgs(const std::string &raw) {
    const std::string args = Collapse(raw);
    std::vector<Arg> out;
    if (args.empty() || args == "void")
        return out;
    static const std::regex kArg(R"((.*?)(\w+)\s*(\[[^\]]*\])?)");
    const std::vector<std::string> pieces = Split(args, ',');
    for (size_t i = 0; i < pieces.size(); i++) {
        const std::string a = Strip(pieces[i]);
        std::smatch m;
        const bool matched = std::regex_match(a, m, kArg);
        const std::string type = matched ? Strip(m[1].str()) : std::string();
        // An unnamed parameter, where the whole text is the type.
        if (type.empty() || type == "const" || type == "struct") {
            out.push_back({a, "a" + std::to_string(i)});
            continue;
        }
        out.push_back({m[3].matched ? type + " *" : type, m[2].str()});
    }
    return out;
}

}

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <ndk sysroot/usr/include> <output .cpp>\n", argv[0]);
        return 1;
    }
    const std::string root = argv[1];

    static const std::regex kProto(
        R"((?:GL_APICALL|EGLAPI)\s+([^;]*?)\s*(?:GL_APIENTRY|EGLAPIENTRY)\s+(\w+)\s*\(([^;]*?)\)\s*;)");
    std::vector<Proto> protos;
    std::set<std::string> seen;
    for (const auto &[header, lib] : kHeaders) {
        std::string text;
        if (!ReadFile(root + "/" + header, text)) {
            std::fprintf(stderr, "cannot read %s/%s\n", root.c_str(), header);
            return 1;
        }
        text = StripBlockComments(text);
        ForEachMatch(text, {"GL_APICALL", "EGLAPI"}, kProto, [&](const std::smatch &m) {
            const std::string name = m[2].str();
            if (seen.contains(name) || kHandWritten.contains(name))
                return;
            seen.insert(name);
            protos.push_back({name, Collapse(m[1].str()), lib, SplitArgs(m[3].str())});
        });
    }

    std::vector<std::string> lines = {
        "// Generated by AndroidRuntime/Tools/GenerateGlesThunks.cpp from the Android NDK's",
        "// GLES and EGL headers. Do not edit by hand.",
        "#include \"../Runtime.h\"",
        "#include \"Gles.h\"",
        "",
        kTypedefs,
        "namespace NoobWarrior::Android {",
        "",
    };
    for (const Proto &p : protos) {
        std::string params, names, types;
        for (const Arg &a : p.args) {
            const char *sep = params.empty() ? "" : ", ";
            params += sep + a.type + " " + a.name;
            names += sep + a.name;
            types += sep + a.type;
        }
        const std::string fn = "p_" + p.name;
        std::string body = "if (!" + fn + ") " + fn + " = (" + p.ret + " (*)(" + types + "))ResolveGles(\"" + p.lib +
                           "\", \"" + p.name + "\");\n";
        if (p.ret == "void")
            body += "    if (" + fn + ") " + fn + "(" + names + ");";
        else
            body += "    return " + fn + " ? " + fn + "(" + names + ") : (" + p.ret + ")0;";
        lines.push_back("static " + p.ret + " (*" + fn + ")(" + types + ");");
        lines.push_back("extern \"C\" SYSV " + p.ret + " nw_" + p.name + "(" + params + ") {\n    " + body + "\n}");
    }
    lines.push_back("");
    lines.push_back("const GlesThunk kGlesThunks[] = {");
    for (const Proto &p : protos)
        lines.push_back("    {\"" + p.name + "\", (void *)&nw_" + p.name + "},");
    lines.push_back("};");
    lines.push_back("const size_t kGlesThunkCount = sizeof(kGlesThunks) / sizeof(kGlesThunks[0]);");
    lines.push_back("");
    lines.push_back("}");

    if (!WriteLines(argv[2], lines)) {
        std::fprintf(stderr, "cannot write %s\n", argv[2]);
        return 1;
    }
    std::printf("%zu thunks written to %s\n", protos.size(), argv[2]);
    return 0;
}
