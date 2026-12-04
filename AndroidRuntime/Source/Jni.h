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
// File: Jni.h
// Started by: Hattozo
// Started on: 12/1/2026
// Description: A stand-in for the Java VM: JavaVM and JNIEnv tables with the
//              System V calling convention, a small object model, and a
//              registry of C++ implementations for the Java methods the
//              engine calls back into.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace NoobWarrior::Android {

struct JObject;

struct JValue {
    int64_t i = 0;
    double d = 0;
    JObject *l = nullptr;

    static JValue Int(int64_t v) { JValue r; r.i = v; return r; }
    static JValue Double(double v) { JValue r; r.d = v; return r; }
    static JValue Object(JObject *o) { JValue r; r.l = o; return r; }
};

struct JObject {
    enum class Kind { Class, String, Object, Array } kind = Kind::Object;
    JObject *cls = nullptr;
    std::string text;
    std::map<std::string, JValue> fields;
    char elementType = 0;
    std::vector<JObject *> elements;
    std::vector<uint8_t> bytes;
    int32_t length = 0;
};

using JavaMethodImpl = std::function<JValue(JObject *self, const std::vector<JValue> &args)>;

void *CreateJavaVm();
void *CurrentJniEnv();
void *FindNativeMethod(const std::string &className, const std::string &name);

JObject *FindJavaClass(const std::string &name);
JObject *NewJavaObject(const std::string &className);
JObject *NewJavaString(const std::string &utf8);
JObject *NewJavaObjectArray(const std::string &elementClass, const std::vector<JObject *> &items);
JObject *NewJavaByteArray(const std::vector<uint8_t> &data);
void RegisterJavaMethod(const std::string &className, const std::string &name, const std::string &signature,
                        JavaMethodImpl impl);

}
