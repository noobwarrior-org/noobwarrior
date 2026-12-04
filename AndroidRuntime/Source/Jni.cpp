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
// File: Jni.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: A stand-in for the Java VM. Methods without a registered C++
//              implementation return a typed default (a placeholder object of
//              the declared class, an empty string or array, or zero) and are
//              logged once, which maps out what the engine needs from Java.
#include "Jni.h"
#include "Runtime.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>

namespace NoobWarrior::Android {

namespace {

constexpr int kSlotCount = 233;

struct Member {
    JObject *cls;
    std::string name, sig;
    bool isStatic, isField;
};

struct TableObject {
    void **functions;
};

std::recursive_mutex sMutex;
std::unordered_map<std::string, JObject *> sClasses;
std::unordered_map<std::string, JavaMethodImpl> sMethods;
std::set<std::string> sReportedDefaults;
std::unordered_map<std::string, void *> sNatives;
std::vector<std::string> sSlotNames;
void *sEnvTable[kSlotCount];
void *sVmTable[8];
thread_local TableObject tEnv{sEnvTable};
TableObject sVm{sVmTable};
uint8_t *sStubs = nullptr;

const char *kTypes[] = {"Object", "Boolean", "Byte", "Char", "Short", "Int", "Long", "Float", "Double", "Void"};
const char *kPrims[] = {"Boolean", "Byte", "Char", "Short", "Int", "Long", "Float", "Double"};
const char kPrimCodes[] = "ZBCSIJFD";
const size_t kPrimSizes[] = {1, 1, 2, 2, 4, 8, 4, 8};

size_t PrimSize(char code) {
    const char *p = strchr(kPrimCodes, code);
    return p ? kPrimSizes[p - kPrimCodes] : 8;
}

JObject *Alloc() { return new JObject(); }

JObject *InternClass(const std::string &name) {
    std::lock_guard lock(sMutex);
    JObject *&c = sClasses[name];
    if (!c) {
        c = Alloc();
        c->kind = JObject::Kind::Class;
        c->text = name;
    }
    return c;
}

const char *ClassName(JObject *o) {
    if (!o) return "null";
    if (o->kind == JObject::Kind::Class) return o->text.c_str();
    return o->cls ? o->cls->text.c_str() : "?";
}

std::vector<std::string> ParamTypes(const std::string &sig, std::string *ret) {
    std::vector<std::string> out;
    size_t i = sig.find('(') + 1;
    while (i < sig.size() && sig[i] != ')') {
        size_t start = i;
        while (sig[i] == '[') i++;
        if (sig[i] == 'L') i = sig.find(';', i);
        i++;
        out.push_back(sig.substr(start, i - start));
    }
    if (ret) *ret = sig.substr(sig.find(')') + 1);
    return out;
}

std::vector<JValue> DecodeVa(const std::string &sig, SysvVaList *ap) {
    std::vector<JValue> args;
    for (const std::string &t : ParamTypes(sig, nullptr)) {
        switch (t[0]) {
        case 'F':
        case 'D': args.push_back(JValue::Double(ap->NextFp())); break;
        case 'J': args.push_back(JValue::Int((int64_t)ap->NextGp())); break;
        case 'L':
        case '[': args.push_back(JValue::Object((JObject *)ap->NextGp())); break;
        default: args.push_back(JValue::Int((int32_t)ap->NextGp())); break;
        }
    }
    return args;
}

std::vector<JValue> DecodeA(const std::string &sig, const uint64_t *jv) {
    std::vector<JValue> args;
    size_t k = 0;
    for (const std::string &t : ParamTypes(sig, nullptr)) {
        uint64_t raw = jv[k++];
        switch (t[0]) {
        case 'Z': args.push_back(JValue::Int((uint8_t)raw)); break;
        case 'B': args.push_back(JValue::Int((int8_t)raw)); break;
        case 'C': args.push_back(JValue::Int((uint16_t)raw)); break;
        case 'S': args.push_back(JValue::Int((int16_t)raw)); break;
        case 'I': args.push_back(JValue::Int((int32_t)raw)); break;
        case 'J': args.push_back(JValue::Int((int64_t)raw)); break;
        case 'F': { float f; memcpy(&f, &raw, 4); args.push_back(JValue::Double(f)); break; }
        case 'D': { double d; memcpy(&d, &raw, 8); args.push_back(JValue::Double(d)); break; }
        default: args.push_back(JValue::Object((JObject *)raw)); break;
        }
    }
    return args;
}

JValue DefaultFor(const std::string &type) {
    if (type.empty() || type[0] == 'V') return {};
    if (type[0] == '[') {
        JObject *a = Alloc();
        a->kind = JObject::Kind::Array;
        a->cls = InternClass(type);
        a->elementType = type[1];
        return JValue::Object(a);
    }
    if (type[0] == 'L') {
        std::string cls = type.substr(1, type.size() - 2);
        if (cls == "java/lang/String") return JValue::Object(NewJavaString(""));
        return JValue::Object(NewJavaObject(cls));
    }
    return {};
}

std::string ArgSummary(const std::vector<JValue> &args, const std::string &sig) {
    std::string s;
    auto types = ParamTypes(sig, nullptr);
    for (size_t i = 0; i < args.size(); i++) {
        if (i) s += ", ";
        char t = types[i][0];
        if (t == 'F' || t == 'D') s += std::to_string(args[i].d);
        else if (t == 'L' || t == '[') {
            JObject *o = args[i].l;
            if (!o) s += "null";
            else if (o->kind == JObject::Kind::String) s += "\"" + o->text.substr(0, 80) + "\"";
            else s += std::string("<") + ClassName(o) + ">";
        } else s += std::to_string(args[i].i);
    }
    return s;
}

JValue Invoke(JObject *self, Member *m, const std::vector<JValue> &args) {
    if (!m) {
        Log("[jni] call through null method id");
        return {};
    }
    std::string ret;
    ParamTypes(m->sig, &ret);
    JavaMethodImpl impl;
    {
        std::lock_guard lock(sMutex);
        for (JObject *c : {self && self->kind != JObject::Kind::Class ? self->cls : nullptr, m->cls}) {
            if (!c) continue;
            auto it = sMethods.find(c->text + "." + m->name + m->sig);
            if (it != sMethods.end()) {
                impl = it->second;
                break;
            }
        }
    }
    if (impl)
        return impl(self, args);
    if (args.empty() && self && self->kind == JObject::Kind::Object) {
        std::string field = m->name;
        if (field.rfind("get", 0) == 0 && field.size() > 3)
            field = (char)tolower(field[3]) + field.substr(4);
        else if (field.rfind("is", 0) == 0 && field.size() > 2 && !self->fields.count(field))
            field = (char)tolower(field[2]) + field.substr(3);
        std::lock_guard lock(sMutex);
        for (const std::string &candidate : {m->name, field}) {
            auto it = self->fields.find(candidate);
            if (it != self->fields.end())
                return it->second;
        }
    }
    std::string key = m->cls->text + "." + m->name + m->sig;
    bool first;
    {
        std::lock_guard lock(sMutex);
        first = sReportedDefaults.insert(key).second;
    }
    if (first)
        Log("[jni] default %s%s(%s)", m->isStatic ? "static " : "", key.c_str(), ArgSummary(args, m->sig).c_str());
    return DefaultFor(ret);
}

uint64_t IntegralResult(Member *m, const JValue &v) {
    std::string ret;
    ParamTypes(m->sig, &ret);
    return (ret[0] == 'L' || ret[0] == '[') ? (uint64_t)v.l : (uint64_t)v.i;
}

void BuildSlotNames() {
    auto &n = sSlotNames;
    for (const char *s : {"reserved0", "reserved1", "reserved2", "reserved3", "GetVersion", "DefineClass",
                          "FindClass", "FromReflectedMethod", "FromReflectedField", "ToReflectedMethod",
                          "GetSuperclass", "IsAssignableFrom", "ToReflectedField", "Throw", "ThrowNew",
                          "ExceptionOccurred", "ExceptionDescribe", "ExceptionClear", "FatalError",
                          "PushLocalFrame", "PopLocalFrame", "NewGlobalRef", "DeleteGlobalRef", "DeleteLocalRef",
                          "IsSameObject", "NewLocalRef", "EnsureLocalCapacity", "AllocObject", "NewObject",
                          "NewObjectV", "NewObjectA", "GetObjectClass", "IsInstanceOf", "GetMethodID"})
        n.push_back(s);
    for (const char *prefix : {"Call", "CallNonvirtual"})
        for (const char *t : kTypes)
            for (const char *v : {"", "V", "A"})
                n.push_back(std::string(prefix) + t + "Method" + v);
    n.push_back("GetFieldID");
    for (const char *t : kTypes)
        if (strcmp(t, "Void")) n.push_back(std::string("Get") + t + "Field");
    for (const char *t : kTypes)
        if (strcmp(t, "Void")) n.push_back(std::string("Set") + t + "Field");
    n.push_back("GetStaticMethodID");
    for (const char *t : kTypes)
        for (const char *v : {"", "V", "A"})
            n.push_back(std::string("CallStatic") + t + "Method" + v);
    n.push_back("GetStaticFieldID");
    for (const char *t : kTypes)
        if (strcmp(t, "Void")) n.push_back(std::string("GetStatic") + t + "Field");
    for (const char *t : kTypes)
        if (strcmp(t, "Void")) n.push_back(std::string("SetStatic") + t + "Field");
    for (const char *s : {"NewString", "GetStringLength", "GetStringChars", "ReleaseStringChars", "NewStringUTF",
                          "GetStringUTFLength", "GetStringUTFChars", "ReleaseStringUTFChars", "GetArrayLength",
                          "NewObjectArray", "GetObjectArrayElement", "SetObjectArrayElement"})
        n.push_back(s);
    const char *prefixes[] = {"New", "Get", "Release", "Get", "Set"};
    const char *suffixes[] = {"Array", "ArrayElements", "ArrayElements", "ArrayRegion", "ArrayRegion"};
    for (int round = 0; round < 5; round++)
        for (const char *p : kPrims)
            n.push_back(std::string(prefixes[round]) + p + suffixes[round]);
    for (const char *s : {"RegisterNatives", "UnregisterNatives", "MonitorEnter", "MonitorExit", "GetJavaVM",
                          "GetStringRegion", "GetStringUTFRegion", "GetPrimitiveArrayCritical",
                          "ReleasePrimitiveArrayCritical", "GetStringCritical", "ReleaseStringCritical",
                          "NewWeakGlobalRef", "DeleteWeakGlobalRef", "ExceptionCheck", "NewDirectByteBuffer",
                          "GetDirectBufferAddress", "GetDirectBufferCapacity", "GetObjectRefType"})
        n.push_back(s);
    if (n.size() != kSlotCount)
        Fatal("JNI slot table has %zu entries, expected %d", n.size(), kSlotCount);
}

std::u16string ToUtf16(const std::string &s) {
    std::u16string out;
    for (size_t i = 0; i < s.size();) {
        uint8_t c = (uint8_t)s[i];
        uint32_t cp;
        int len = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : 4;
        cp = len == 1 ? c : c & (0x7f >> len);
        for (int k = 1; k < len && i + k < s.size(); k++)
            cp = (cp << 6) | ((uint8_t)s[i + k] & 0x3f);
        i += len;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out += (char16_t)(0xd800 + (cp >> 10));
            out += (char16_t)(0xdc00 + (cp & 0x3ff));
        } else
            out += (char16_t)cp;
    }
    return out;
}

std::string FromUtf16(const char16_t *s, size_t n) {
    std::string out;
    for (size_t i = 0; i < n; i++) {
        uint32_t cp = s[i];
        if (cp >= 0xd800 && cp < 0xdc00 && i + 1 < n) cp = 0x10000 + ((cp - 0xd800) << 10) + (s[++i] - 0xdc00);
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) { out += (char)(0xc0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3f)); }
        else if (cp < 0x10000) {
            out += (char)(0xe0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3f)); out += (char)(0x80 | (cp & 0x3f));
        } else {
            out += (char)(0xf0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3f));
            out += (char)(0x80 | ((cp >> 6) & 0x3f)); out += (char)(0x80 | (cp & 0x3f));
        }
    }
    return out;
}

extern "C" SYSV uint64_t NwJniUnimplemented(uint64_t slot) {
    static long counts[kSlotCount];
    if (slot < kSlotCount && InterlockedIncrement(&counts[slot]) <= 3)
        Log("[jni] unimplemented %s from %s", sSlotNames[slot].c_str(),
            DescribeAddress((uintptr_t)__builtin_return_address(0)).c_str());
    return 0;
}

void *MakeSlotStub(uint64_t slot) {
    uint8_t *p = sStubs + slot * 32;
    uint64_t handler = (uint64_t)&NwJniUnimplemented;
    p[0] = 0x48; p[1] = 0xbf; memcpy(p + 2, &slot, 8);
    p[10] = 0x48; p[11] = 0xb8; memcpy(p + 12, &handler, 8);
    p[20] = 0xff; p[21] = 0xe0;
    return p;
}

Member *NewMember(JObject *cls, const char *name, const char *sig, bool isStatic, bool isField) {
    return new Member{cls ? cls : InternClass("?"), name ? name : "", sig ? sig : "", isStatic, isField};
}

JValue &FieldSlot(JObject *holder, Member *f) {
    std::lock_guard lock(sMutex);
    auto it = holder->fields.find(f->name);
    if (it == holder->fields.end()) {
        Log("[jni] default field %s.%s %s", ClassName(holder), f->name.c_str(), f->sig.c_str());
        it = holder->fields.emplace(f->name, DefaultFor(f->sig)).first;
    }
    return it->second;
}

}

extern "C" {
SYSV uint64_t NwJniCallIntV(void *, JObject *o, Member *m, SysvVaList *ap) { return IntegralResult(m, Invoke(o, m, DecodeVa(m->sig, ap))); }
SYSV float NwJniCallFloatV(void *, JObject *o, Member *m, SysvVaList *ap) { return (float)Invoke(o, m, DecodeVa(m->sig, ap)).d; }
SYSV double NwJniCallDoubleV(void *, JObject *o, Member *m, SysvVaList *ap) { return Invoke(o, m, DecodeVa(m->sig, ap)).d; }
SYSV uint64_t NwJniCallIntA(void *, JObject *o, Member *m, const uint64_t *a) { return IntegralResult(m, Invoke(o, m, DecodeA(m->sig, a))); }
SYSV float NwJniCallFloatA(void *, JObject *o, Member *m, const uint64_t *a) { return (float)Invoke(o, m, DecodeA(m->sig, a)).d; }
SYSV double NwJniCallDoubleA(void *, JObject *o, Member *m, const uint64_t *a) { return Invoke(o, m, DecodeA(m->sig, a)).d; }
SYSV uint64_t NwJniCallNonvirtualIntV(void *, JObject *o, JObject *, Member *m, SysvVaList *ap) { return IntegralResult(m, Invoke(o, m, DecodeVa(m->sig, ap))); }
SYSV float NwJniCallNonvirtualFloatV(void *, JObject *o, JObject *, Member *m, SysvVaList *ap) { return (float)Invoke(o, m, DecodeVa(m->sig, ap)).d; }
SYSV double NwJniCallNonvirtualDoubleV(void *, JObject *o, JObject *, Member *m, SysvVaList *ap) { return Invoke(o, m, DecodeVa(m->sig, ap)).d; }
SYSV uint64_t NwJniCallNonvirtualIntA(void *, JObject *o, JObject *, Member *m, const uint64_t *a) { return IntegralResult(m, Invoke(o, m, DecodeA(m->sig, a))); }
SYSV float NwJniCallNonvirtualFloatA(void *, JObject *o, JObject *, Member *m, const uint64_t *a) { return (float)Invoke(o, m, DecodeA(m->sig, a)).d; }
SYSV double NwJniCallNonvirtualDoubleA(void *, JObject *o, JObject *, Member *m, const uint64_t *a) { return Invoke(o, m, DecodeA(m->sig, a)).d; }
SYSV uint64_t NwJniCallStaticIntV(void *, JObject *c, Member *m, SysvVaList *ap) { return IntegralResult(m, Invoke(c, m, DecodeVa(m->sig, ap))); }
SYSV float NwJniCallStaticFloatV(void *, JObject *c, Member *m, SysvVaList *ap) { return (float)Invoke(c, m, DecodeVa(m->sig, ap)).d; }
SYSV double NwJniCallStaticDoubleV(void *, JObject *c, Member *m, SysvVaList *ap) { return Invoke(c, m, DecodeVa(m->sig, ap)).d; }
SYSV uint64_t NwJniCallStaticIntA(void *, JObject *c, Member *m, const uint64_t *a) { return IntegralResult(m, Invoke(c, m, DecodeA(m->sig, a))); }
SYSV float NwJniCallStaticFloatA(void *, JObject *c, Member *m, const uint64_t *a) { return (float)Invoke(c, m, DecodeA(m->sig, a)).d; }
SYSV double NwJniCallStaticDoubleA(void *, JObject *c, Member *m, const uint64_t *a) { return Invoke(c, m, DecodeA(m->sig, a)).d; }

SYSV JObject *NwJniNewObjectV(void *, JObject *cls, Member *ctor, SysvVaList *ap) {
    JObject *o = NewJavaObject(cls ? cls->text : "?");
    if (ctor) Invoke(o, ctor, DecodeVa(ctor->sig, ap));
    return o;
}
SYSV JObject *NwJniNewObjectA(void *, JObject *cls, Member *ctor, const uint64_t *a) {
    JObject *o = NewJavaObject(cls ? cls->text : "?");
    if (ctor) Invoke(o, ctor, DecodeA(ctor->sig, a));
    return o;
}

void nw_jni_call_int_entry();
void nw_jni_call_float_entry();
void nw_jni_call_double_entry();
void nw_jni_callnv_int_entry();
void nw_jni_callnv_float_entry();
void nw_jni_callnv_double_entry();
void nw_jni_callstatic_int_entry();
void nw_jni_callstatic_float_entry();
void nw_jni_callstatic_double_entry();
void nw_jni_newobject_entry();
}

namespace {

SYSV int32_t GetVersion(void *) { return 0x00010006; }
SYSV JObject *FindClassFn(void *, const char *name) { return InternClass(name ? name : "?"); }
SYSV JObject *GetSuperclass(void *, JObject *) { return nullptr; }
SYSV uint8_t IsAssignableFrom(void *, JObject *, JObject *) { return 1; }
SYSV int32_t Throw(void *, JObject *o) { Log("[jni] Throw %s", ClassName(o)); return 0; }
SYSV int32_t ThrowNew(void *, JObject *cls, const char *msg) {
    Log("[jni] ThrowNew %s: %s", ClassName(cls), msg ? msg : "");
    return 0;
}
SYSV JObject *ExceptionOccurred(void *) { return nullptr; }
SYSV void Nop1(void *) {}
SYSV void FatalErrorFn(void *, const char *msg) { Fatal("[jni] FatalError: %s", msg ? msg : ""); }
SYSV int32_t PushLocalFrame(void *, int32_t) { return 0; }
SYSV JObject *PopLocalFrame(void *, JObject *r) { return r; }
SYSV JObject *NewRef(void *, JObject *o) { return o; }
SYSV void DeleteRef(void *, JObject *) {}
SYSV uint8_t IsSameObject(void *, JObject *a, JObject *b) { return a == b; }
SYSV int32_t EnsureLocalCapacity(void *, int32_t) { return 0; }
SYSV JObject *AllocObject(void *, JObject *cls) { return NewJavaObject(cls ? cls->text : "?"); }
SYSV JObject *GetObjectClass(void *, JObject *o) {
    if (!o) return nullptr;
    return o->kind == JObject::Kind::Class ? InternClass("java/lang/Class") : o->cls;
}
SYSV uint8_t IsInstanceOf(void *, JObject *o, JObject *cls) { return o && (o->cls == cls || !cls || cls->text == "java/lang/Object"); }
SYSV Member *GetMethodID(void *, JObject *c, const char *n, const char *s) { return NewMember(c, n, s, false, false); }
SYSV Member *GetStaticMethodID(void *, JObject *c, const char *n, const char *s) { return NewMember(c, n, s, true, false); }
SYSV Member *GetFieldID(void *, JObject *c, const char *n, const char *s) { return NewMember(c, n, s, false, true); }
SYSV Member *GetStaticFieldID(void *, JObject *c, const char *n, const char *s) { return NewMember(c, n, s, true, true); }

SYSV uint64_t GetFieldInt(void *, JObject *o, Member *f) {
    if (!o) return 0;
    JValue &v = FieldSlot(o, f);
    return (f->sig[0] == 'L' || f->sig[0] == '[') ? (uint64_t)v.l : (uint64_t)v.i;
}
SYSV float GetFieldFloat(void *, JObject *o, Member *f) { return o ? (float)FieldSlot(o, f).d : 0; }
SYSV double GetFieldDouble(void *, JObject *o, Member *f) { return o ? FieldSlot(o, f).d : 0; }
SYSV void SetFieldInt(void *, JObject *o, Member *f, uint64_t v) {
    if (!o) return;
    std::lock_guard lock(sMutex);
    JValue &slot = o->fields[f->name];
    if (f->sig[0] == 'L' || f->sig[0] == '[') slot.l = (JObject *)v;
    else slot.i = (int64_t)v;
}
SYSV void SetFieldFloat(void *, JObject *o, Member *f, float v) {
    if (!o) return;
    std::lock_guard lock(sMutex);
    o->fields[f->name].d = v;
}
SYSV void SetFieldDouble(void *, JObject *o, Member *f, double v) {
    if (!o) return;
    std::lock_guard lock(sMutex);
    o->fields[f->name].d = v;
}

SYSV JObject *NewStringFn(void *, const char16_t *s, int32_t n) { return NewJavaString(FromUtf16(s, (size_t)n)); }
SYSV int32_t GetStringLength(void *, JObject *s) { return s ? (int32_t)ToUtf16(s->text).size() : 0; }
SYSV const char16_t *GetStringChars(void *, JObject *s, uint8_t *isCopy) {
    if (isCopy) *isCopy = 1;
    std::u16string u = s ? ToUtf16(s->text) : std::u16string();
    auto *buf = new char16_t[u.size() + 1];
    memcpy(buf, u.c_str(), (u.size() + 1) * 2);
    return buf;
}
SYSV void ReleaseStringChars(void *, JObject *, const char16_t *p) { delete[] p; }
SYSV JObject *NewStringUTF(void *, const char *s) { return NewJavaString(s ? s : ""); }
SYSV int32_t GetStringUTFLength(void *, JObject *s) { return s ? (int32_t)s->text.size() : 0; }
SYSV const char *GetStringUTFChars(void *, JObject *s, uint8_t *isCopy) {
    if (isCopy) *isCopy = 0;
    return s ? s->text.c_str() : "";
}
SYSV void ReleaseStringUTFChars(void *, JObject *, const char *) {}
SYSV void GetStringRegion(void *, JObject *s, int32_t start, int32_t len, char16_t *buf) {
    std::u16string u = s ? ToUtf16(s->text) : std::u16string();
    for (int32_t i = 0; i < len; i++)
        buf[i] = (size_t)(start + i) < u.size() ? u[(size_t)(start + i)] : 0;
}
SYSV void GetStringUTFRegion(void *, JObject *s, int32_t start, int32_t len, char *buf) {
    std::u16string u = s ? ToUtf16(s->text) : std::u16string();
    std::string part = FromUtf16(u.data() + std::min<size_t>((size_t)start, u.size()),
                                 std::min<size_t>((size_t)len, u.size() - std::min<size_t>((size_t)start, u.size())));
    memcpy(buf, part.c_str(), part.size() + 1);
}

SYSV int32_t GetArrayLength(void *, JObject *a) { return a ? a->length : 0; }
SYSV JObject *NewObjectArrayFn(void *, int32_t n, JObject *cls, JObject *init) {
    JObject *a = Alloc();
    a->kind = JObject::Kind::Array;
    a->cls = InternClass("[L" + std::string(ClassName(cls)) + ";");
    a->elementType = 'L';
    a->length = n;
    a->elements.assign((size_t)n, init);
    return a;
}
SYSV JObject *GetObjectArrayElement(void *, JObject *a, int32_t i) {
    return a && i >= 0 && (size_t)i < a->elements.size() ? a->elements[(size_t)i] : nullptr;
}
SYSV void SetObjectArrayElement(void *, JObject *a, int32_t i, JObject *v) {
    if (a && i >= 0 && (size_t)i < a->elements.size()) a->elements[(size_t)i] = v;
}

JObject *NewPrimArray(char code, int32_t n) {
    JObject *a = Alloc();
    a->kind = JObject::Kind::Array;
    a->cls = InternClass(std::string("[") + code);
    a->elementType = code;
    a->length = n;
    a->bytes.assign((size_t)n * PrimSize(code), 0);
    return a;
}

template <char Code> SYSV JObject *NewPrimArrayFn(void *, int32_t n) { return NewPrimArray(Code, n); }
SYSV void *GetPrimArrayElements(void *, JObject *a, uint8_t *isCopy) {
    if (isCopy) *isCopy = 0;
    if (!a) return nullptr;
    if (a->bytes.empty()) a->bytes.reserve(8);
    return a->bytes.data();
}
SYSV void ReleasePrimArrayElements(void *, JObject *, void *, int32_t) {}
SYSV void GetPrimArrayRegion(void *, JObject *a, int32_t start, int32_t len, void *buf) {
    if (!a) return;
    size_t es = PrimSize(a->elementType);
    memcpy(buf, a->bytes.data() + (size_t)start * es, (size_t)len * es);
}
SYSV void SetPrimArrayRegion(void *, JObject *a, int32_t start, int32_t len, const void *buf) {
    if (!a) return;
    size_t es = PrimSize(a->elementType);
    memcpy(a->bytes.data() + (size_t)start * es, buf, (size_t)len * es);
}
SYSV void *GetPrimitiveArrayCritical(void *e, JObject *a, uint8_t *isCopy) { return GetPrimArrayElements(e, a, isCopy); }
SYSV void ReleasePrimitiveArrayCritical(void *, JObject *, void *, int32_t) {}
SYSV const char16_t *GetStringCritical(void *e, JObject *s, uint8_t *isCopy) { return GetStringChars(e, s, isCopy); }
SYSV void ReleaseStringCritical(void *e, JObject *s, const char16_t *p) { ReleaseStringChars(e, s, p); }

SYSV int32_t RegisterNatives(void *, JObject *cls, const void *methods, int32_t n) {
    struct Method { const char *name, *sig; void *fn; };
    auto *m = (const Method *)methods;
    std::lock_guard lock(sMutex);
    for (int32_t i = 0; i < n; i++)
        sNatives[std::string(ClassName(cls)) + "." + m[i].name] = m[i].fn;
    Log("[jni] RegisterNatives %s: %d methods", ClassName(cls), n);
    return 0;
}
SYSV int32_t ZeroRet2(void *, void *) { return 0; }
SYSV int32_t GetJavaVM(void *, void **vm) { *vm = &sVm; return 0; }
SYSV uint8_t ExceptionCheck(void *) { return 0; }
SYSV JObject *NewDirectByteBuffer(void *, void *addr, int64_t cap) {
    JObject *o = NewJavaObject("java/nio/DirectByteBuffer");
    o->fields["address"].i = (int64_t)(uintptr_t)addr;
    o->fields["capacity"].i = cap;
    return o;
}
SYSV void *GetDirectBufferAddress(void *, JObject *o) { return o ? (void *)(uintptr_t)o->fields["address"].i : nullptr; }
SYSV int64_t GetDirectBufferCapacity(void *, JObject *o) { return o ? o->fields["capacity"].i : -1; }
SYSV int32_t GetObjectRefType(void *, JObject *) { return 1; }

SYSV int32_t VmDestroy(void *) { return 0; }
SYSV int32_t VmAttach(void *, void **env, void *) { *env = &tEnv; return 0; }
SYSV int32_t VmDetach(void *) { return 0; }
SYSV int32_t VmGetEnv(void *, void **env, int32_t) { *env = &tEnv; return 0; }

int Slot(const std::string &name) {
    for (size_t i = 0; i < sSlotNames.size(); i++)
        if (sSlotNames[i] == name)
            return (int)i;
    Fatal("no JNI slot named %s", name.c_str());
}

void Set(const std::string &name, void *fn) { sEnvTable[Slot(name)] = fn; }

}

JObject *FindJavaClass(const std::string &name) { return InternClass(name); }

JObject *NewJavaObject(const std::string &className) {
    JObject *o = Alloc();
    o->kind = JObject::Kind::Object;
    o->cls = InternClass(className);
    return o;
}

JObject *NewJavaString(const std::string &utf8) {
    JObject *o = Alloc();
    o->kind = JObject::Kind::String;
    o->cls = InternClass("java/lang/String");
    o->text = utf8;
    return o;
}

JObject *NewJavaObjectArray(const std::string &elementClass, const std::vector<JObject *> &items) {
    JObject *a = NewObjectArrayFn(nullptr, (int32_t)items.size(), InternClass(elementClass), nullptr);
    a->elements = items;
    return a;
}

JObject *NewJavaByteArray(const std::vector<uint8_t> &data) {
    JObject *a = NewPrimArray('B', (int32_t)data.size());
    a->bytes = data;
    return a;
}

void RegisterJavaMethod(const std::string &className, const std::string &name, const std::string &signature,
                        JavaMethodImpl impl) {
    std::lock_guard lock(sMutex);
    sMethods[className + "." + name + signature] = std::move(impl);
}

void *CreateJavaVm() {
    BuildSlotNames();
    sStubs = (uint8_t *)VirtualAlloc(nullptr, kSlotCount * 32, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    for (int i = 0; i < kSlotCount; i++)
        sEnvTable[i] = MakeSlotStub((uint64_t)i);

    Set("GetVersion", (void *)&GetVersion);
    Set("FindClass", (void *)&FindClassFn);
    Set("GetSuperclass", (void *)&GetSuperclass);
    Set("IsAssignableFrom", (void *)&IsAssignableFrom);
    Set("Throw", (void *)&Throw);
    Set("ThrowNew", (void *)&ThrowNew);
    Set("ExceptionOccurred", (void *)&ExceptionOccurred);
    Set("ExceptionDescribe", (void *)&Nop1);
    Set("ExceptionClear", (void *)&Nop1);
    Set("FatalError", (void *)&FatalErrorFn);
    Set("PushLocalFrame", (void *)&PushLocalFrame);
    Set("PopLocalFrame", (void *)&PopLocalFrame);
    for (const char *s : {"NewGlobalRef", "NewLocalRef", "NewWeakGlobalRef"}) Set(s, (void *)&NewRef);
    for (const char *s : {"DeleteGlobalRef", "DeleteLocalRef", "DeleteWeakGlobalRef"}) Set(s, (void *)&DeleteRef);
    Set("IsSameObject", (void *)&IsSameObject);
    Set("EnsureLocalCapacity", (void *)&EnsureLocalCapacity);
    Set("AllocObject", (void *)&AllocObject);
    Set("NewObject", (void *)&nw_jni_newobject_entry);
    Set("NewObjectV", (void *)&NwJniNewObjectV);
    Set("NewObjectA", (void *)&NwJniNewObjectA);
    Set("GetObjectClass", (void *)&GetObjectClass);
    Set("IsInstanceOf", (void *)&IsInstanceOf);
    Set("GetMethodID", (void *)&GetMethodID);
    Set("GetStaticMethodID", (void *)&GetStaticMethodID);
    Set("GetFieldID", (void *)&GetFieldID);
    Set("GetStaticFieldID", (void *)&GetStaticFieldID);

    for (const char *t : kTypes) {
        std::string ty = t;
        bool isF = ty == "Float", isD = ty == "Double";
        void *call = isF ? (void *)&nw_jni_call_float_entry : isD ? (void *)&nw_jni_call_double_entry : (void *)&nw_jni_call_int_entry;
        void *callV = isF ? (void *)&NwJniCallFloatV : isD ? (void *)&NwJniCallDoubleV : (void *)&NwJniCallIntV;
        void *callA = isF ? (void *)&NwJniCallFloatA : isD ? (void *)&NwJniCallDoubleA : (void *)&NwJniCallIntA;
        void *nv = isF ? (void *)&nw_jni_callnv_float_entry : isD ? (void *)&nw_jni_callnv_double_entry : (void *)&nw_jni_callnv_int_entry;
        void *nvV = isF ? (void *)&NwJniCallNonvirtualFloatV : isD ? (void *)&NwJniCallNonvirtualDoubleV : (void *)&NwJniCallNonvirtualIntV;
        void *nvA = isF ? (void *)&NwJniCallNonvirtualFloatA : isD ? (void *)&NwJniCallNonvirtualDoubleA : (void *)&NwJniCallNonvirtualIntA;
        void *st = isF ? (void *)&nw_jni_callstatic_float_entry : isD ? (void *)&nw_jni_callstatic_double_entry : (void *)&nw_jni_callstatic_int_entry;
        void *stV = isF ? (void *)&NwJniCallStaticFloatV : isD ? (void *)&NwJniCallStaticDoubleV : (void *)&NwJniCallStaticIntV;
        void *stA = isF ? (void *)&NwJniCallStaticFloatA : isD ? (void *)&NwJniCallStaticDoubleA : (void *)&NwJniCallStaticIntA;
        Set("Call" + ty + "Method", call);
        Set("Call" + ty + "MethodV", callV);
        Set("Call" + ty + "MethodA", callA);
        Set("CallNonvirtual" + ty + "Method", nv);
        Set("CallNonvirtual" + ty + "MethodV", nvV);
        Set("CallNonvirtual" + ty + "MethodA", nvA);
        Set("CallStatic" + ty + "Method", st);
        Set("CallStatic" + ty + "MethodV", stV);
        Set("CallStatic" + ty + "MethodA", stA);
        if (ty != "Void") {
            void *get = isF ? (void *)&GetFieldFloat : isD ? (void *)&GetFieldDouble : (void *)&GetFieldInt;
            void *set = isF ? (void *)&SetFieldFloat : isD ? (void *)&SetFieldDouble : (void *)&SetFieldInt;
            Set("Get" + ty + "Field", get);
            Set("GetStatic" + ty + "Field", get);
            Set("Set" + ty + "Field", set);
            Set("SetStatic" + ty + "Field", set);
        }
    }

    Set("NewString", (void *)&NewStringFn);
    Set("GetStringLength", (void *)&GetStringLength);
    Set("GetStringChars", (void *)&GetStringChars);
    Set("ReleaseStringChars", (void *)&ReleaseStringChars);
    Set("NewStringUTF", (void *)&NewStringUTF);
    Set("GetStringUTFLength", (void *)&GetStringUTFLength);
    Set("GetStringUTFChars", (void *)&GetStringUTFChars);
    Set("ReleaseStringUTFChars", (void *)&ReleaseStringUTFChars);
    Set("GetStringRegion", (void *)&GetStringRegion);
    Set("GetStringUTFRegion", (void *)&GetStringUTFRegion);
    Set("GetStringCritical", (void *)&GetStringCritical);
    Set("ReleaseStringCritical", (void *)&ReleaseStringCritical);
    Set("GetArrayLength", (void *)&GetArrayLength);
    Set("NewObjectArray", (void *)&NewObjectArrayFn);
    Set("GetObjectArrayElement", (void *)&GetObjectArrayElement);
    Set("SetObjectArrayElement", (void *)&SetObjectArrayElement);
    void *newPrim[] = {(void *)&NewPrimArrayFn<'Z'>, (void *)&NewPrimArrayFn<'B'>, (void *)&NewPrimArrayFn<'C'>,
                       (void *)&NewPrimArrayFn<'S'>, (void *)&NewPrimArrayFn<'I'>, (void *)&NewPrimArrayFn<'J'>,
                       (void *)&NewPrimArrayFn<'F'>, (void *)&NewPrimArrayFn<'D'>};
    for (int i = 0; i < 8; i++) {
        std::string p = kPrims[i];
        Set("New" + p + "Array", newPrim[i]);
        Set("Get" + p + "ArrayElements", (void *)&GetPrimArrayElements);
        Set("Release" + p + "ArrayElements", (void *)&ReleasePrimArrayElements);
        Set("Get" + p + "ArrayRegion", (void *)&GetPrimArrayRegion);
        Set("Set" + p + "ArrayRegion", (void *)&SetPrimArrayRegion);
    }
    Set("GetPrimitiveArrayCritical", (void *)&GetPrimitiveArrayCritical);
    Set("ReleasePrimitiveArrayCritical", (void *)&ReleasePrimitiveArrayCritical);
    Set("RegisterNatives", (void *)&RegisterNatives);
    Set("UnregisterNatives", (void *)&ZeroRet2);
    Set("MonitorEnter", (void *)&ZeroRet2);
    Set("MonitorExit", (void *)&ZeroRet2);
    Set("GetJavaVM", (void *)&GetJavaVM);
    Set("ExceptionCheck", (void *)&ExceptionCheck);
    Set("NewDirectByteBuffer", (void *)&NewDirectByteBuffer);
    Set("GetDirectBufferAddress", (void *)&GetDirectBufferAddress);
    Set("GetDirectBufferCapacity", (void *)&GetDirectBufferCapacity);
    Set("GetObjectRefType", (void *)&GetObjectRefType);

    sVmTable[3] = (void *)&VmDestroy;
    sVmTable[4] = (void *)&VmAttach;
    sVmTable[5] = (void *)&VmDetach;
    sVmTable[6] = (void *)&VmGetEnv;
    sVmTable[7] = (void *)&VmAttach;

    auto getBytes = [](JObject *self, const std::vector<JValue> &) {
        const std::string text = self ? self->text : std::string();
        return JValue::Object(NewJavaByteArray(std::vector<uint8_t>(text.begin(), text.end())));
    };
    RegisterJavaMethod("java/lang/String", "getBytes", "(Ljava/lang/String;)[B", getBytes);
    RegisterJavaMethod("java/lang/String", "getBytes", "()[B", getBytes);
    RegisterJavaMethod("java/lang/String", "getBytes", "(Ljava/nio/charset/Charset;)[B", getBytes);
    return &sVm;
}

void *CurrentJniEnv() { return &tEnv; }

void *FindNativeMethod(const std::string &className, const std::string &name) {
    std::lock_guard lock(sMutex);
    auto it = sNatives.find(className + "." + name);
    return it == sNatives.end() ? nullptr : it->second;
}

}
