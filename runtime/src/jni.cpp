#include "gru/jni.h"
#include "gru/varargs.h"
#include <cstdio>
#include <cstring>

namespace gru {
namespace {
const char* kTypes[] = {"Object", "Boolean", "Byte", "Char", "Short", "Int", "Long", "Float", "Double"};
const char* kArrTypes[] = {"Boolean", "Byte", "Char", "Short", "Int", "Long", "Float", "Double"};

std::vector<std::string> jni_names() {
    std::vector<std::string> n = {"reserved0", "reserved1", "reserved2", "reserved3", "GetVersion", "DefineClass", "FindClass", "FromReflectedMethod",
        "FromReflectedField", "ToReflectedMethod", "GetSuperclass", "IsAssignableFrom", "ToReflectedField", "Throw", "ThrowNew", "ExceptionOccurred",
        "ExceptionDescribe", "ExceptionClear", "FatalError", "PushLocalFrame", "PopLocalFrame", "NewGlobalRef", "DeleteGlobalRef", "DeleteLocalRef",
        "IsSameObject", "NewLocalRef", "EnsureLocalCapacity", "AllocObject", "NewObject", "NewObjectV", "NewObjectA", "GetObjectClass", "IsInstanceOf", "GetMethodID"};
    auto triple = [&](const std::string& pre, const std::string& t) { for (const char* v : {"", "V", "A"}) n.push_back(pre + t + "Method" + v); };
    for (auto t : kTypes) triple("Call", t); triple("Call", "Void");
    for (auto t : kTypes) triple("CallNonvirtual", t); triple("CallNonvirtual", "Void");
    n.push_back("GetFieldID");
    for (auto t : kTypes) n.push_back(std::string("Get") + t + "Field");
    for (auto t : kTypes) n.push_back(std::string("Set") + t + "Field");
    n.push_back("GetStaticMethodID");
    for (auto t : kTypes) triple("CallStatic", t); triple("CallStatic", "Void");
    n.push_back("GetStaticFieldID");
    for (auto t : kTypes) n.push_back(std::string("GetStatic") + t + "Field");
    for (auto t : kTypes) n.push_back(std::string("SetStatic") + t + "Field");
    for (const char* x : {"NewString", "GetStringLength", "GetStringChars", "ReleaseStringChars", "NewStringUTF", "GetStringUTFLength", "GetStringUTFChars",
        "ReleaseStringUTFChars", "GetArrayLength", "NewObjectArray", "GetObjectArrayElement", "SetObjectArrayElement"}) n.push_back(x);
    for (auto t : kArrTypes) n.push_back(std::string("New") + t + "Array");
    for (auto t : kArrTypes) n.push_back(std::string("Get") + t + "ArrayElements");
    for (auto t : kArrTypes) n.push_back(std::string("Release") + t + "ArrayElements");
    for (auto t : kArrTypes) n.push_back(std::string("Get") + t + "ArrayRegion");
    for (auto t : kArrTypes) n.push_back(std::string("Set") + t + "ArrayRegion");
    for (const char* x : {"RegisterNatives", "UnregisterNatives", "MonitorEnter", "MonitorExit", "GetJavaVM", "GetStringRegion", "GetStringUTFRegion",
        "GetPrimitiveArrayCritical", "ReleasePrimitiveArrayCritical", "GetStringCritical", "ReleaseStringCritical", "NewWeakGlobalRef", "DeleteWeakGlobalRef",
        "ExceptionCheck", "NewDirectByteBuffer", "GetDirectBufferAddress", "GetDirectBufferCapacity", "GetObjectRefType", "GetModule", "IsVirtualThread"}) n.push_back(x);
    return n;
}

std::vector<std::string> parse_args(const std::string& sig, std::string& ret) {
    std::vector<std::string> a; size_t i = 1;
    while (sig[i] != ')') { size_t j = i; while (sig[j] == '[') j++; if (sig[j] == 'L') j = sig.find(';', j); a.push_back(sig.substr(i, j - i + 1)); i = j + 1; }
    ret = sig.substr(i + 1); return a;
}

}  // namespace

Jvm::Jvm(Machine& m) : m_(m) { install(); }

uint64_t Jvm::ref(Object o) { uint64_t h = next_handle_; next_handle_ += 8; handles_[h] = std::move(o); return h; }
Jvm::Object* Jvm::get(uint64_t h) { auto it = handles_.find(h); return it == handles_.end() ? nullptr : &it->second; }
uint64_t Jvm::new_string(const std::string& s) { Object o; o.kind = Object::String; o.s = s; return ref(std::move(o)); }
uint64_t Jvm::new_class(const std::string& cls) { Object o; o.kind = Object::Class; o.s = cls; return ref(std::move(o)); }
uint64_t Jvm::new_instance(const std::string& cls) { Object o; o.kind = Object::Instance; o.s = cls; return ref(std::move(o)); }

uint64_t Jvm::mid_for(const std::string& cls, const std::string& name, const std::string& sig, bool is_static) {
    std::string key = std::string(is_static ? "S" : "I") + cls + "." + name + sig;
    auto it = mid_by_key_.find(key); if (it != mid_by_key_.end()) return it->second;
    uint64_t id = next_mid_; next_mid_ += 8; mids_[id] = {cls, name, sig, is_static}; mid_by_key_[key] = id; return id;
}

uint64_t Jvm::do_call(const std::string& rtype_unused, uint64_t thiz, uint64_t mid, const uint64_t* x, int variant, int first) {
    (void)rtype_unused;
    auto it = mids_.find(mid); if (it == mids_.end()) return 0;
    const MethodId& mi = it->second; std::string ret; auto ptypes = parse_args(mi.sig, ret);
    ArgReader r(m_, variant, x, first); std::vector<Value> args;
    for (auto& t : ptypes) { Value v; if (t == "F" || t == "D") v.d = r.next_double(t == "F"); else v.i = r.next_int(); args.push_back(v); }
    std::string key = mi.cls + "." + mi.name + mi.sig; java_calls[key]++;
    if (m_.trace) std::fprintf(stderr, "[java] %s\n", key.c_str());
    Value res; auto f = methods_.find(key);
    if (f != methods_.end()) res = f->second(*this, thiz, args);
    else {
        unimplemented_java[key]++;
        if (auto_objects && ret[0] == 'L') res.i = ret == "Ljava/lang/String;" ? new_string("") : new_instance(ret.substr(1, ret.size() - 2));
    }
    if (ret == "F") { float fl = float(res.d); uint32_t b; std::memcpy(&b, &fl, 4); m_.cpu().set_vec_lo(0, b); }
    else if (ret == "D") { uint64_t b; std::memcpy(&b, &res.d, 8); m_.cpu().set_vec_lo(0, b); }
    return res.i;
}

void Jvm::install() {
    auto names = jni_names();
    if (names.size() != 235) std::fprintf(stderr, "[gru] JNI table has %zu entries, expected 235\n", names.size());
    uint64_t tbl = m_.alloc(8 * names.size());
    for (size_t i = 0; i < names.size(); i++) m_.mem().write<uint64_t>(tbl + 8 * i, m_.stub_for("JNI:" + names[i]));
    env_ = m_.alloc(16); m_.mem().write<uint64_t>(env_, tbl);
    uint64_t vt = m_.alloc(64); const char* vn[] = {"r0", "r1", "r2", "DestroyJavaVM", "AttachCurrentThread", "DetachCurrentThread", "GetEnv", "AttachCurrentThreadAsDaemon"};
    for (int i = 0; i < 8; i++) m_.mem().write<uint64_t>(vt + 8 * i, m_.stub_for(std::string("JVM:") + vn[i]));
    vm_ = m_.alloc(16); m_.mem().write<uint64_t>(vm_, vt);
    auto attach = [this](Machine& m, const uint64_t* a) { m.mem().write<uint64_t>(a[1], env_); return uint64_t(0); };
    m_.add_shim("JVM:AttachCurrentThread", attach); m_.add_shim("JVM:AttachCurrentThreadAsDaemon", attach); m_.add_shim("JVM:GetEnv", attach);
    m_.add_shim("JVM:DetachCurrentThread", [](Machine&, const uint64_t*) { return uint64_t(0); });
    m_.add_shim("JVM:DestroyJavaVM", [](Machine&, const uint64_t*) { return uint64_t(0); });

    auto S = [this](const char* n, Machine::Shim f) { m_.add_shim(std::string("JNI:") + n, std::move(f)); };
    S("GetVersion", [](Machine&, const uint64_t*) { return uint64_t(0x10006); });
    S("FindClass", [this](Machine& m, const uint64_t* a) { Object o; o.kind = Object::Class; o.s = m.cstr(a[1]); classes_requested.push_back(o.s); return ref(std::move(o)); });
    S("GetObjectClass", [this](Machine&, const uint64_t* a) { Object o; o.kind = Object::Class; auto* x = get(a[1]); o.s = x ? x->s : "java/lang/Object"; return ref(std::move(o)); });
    for (const char* n : {"NewGlobalRef", "NewLocalRef", "NewWeakGlobalRef"}) S(n, [](Machine&, const uint64_t* a) { return a[1]; });
    for (const char* n : {"DeleteGlobalRef", "DeleteLocalRef", "DeleteWeakGlobalRef", "PushLocalFrame", "PopLocalFrame", "EnsureLocalCapacity", "MonitorEnter", "MonitorExit",
                          "ExceptionDescribe"}) S(n, [](Machine&, const uint64_t*) { return uint64_t(0); });
    S("ExceptionClear", [this](Machine&, const uint64_t*) { pending_exception_ = 0; return uint64_t(0); });
    S("ExceptionCheck", [this](Machine&, const uint64_t*) { return uint64_t(pending_exception_ != 0); });
    S("ExceptionOccurred", [this](Machine&, const uint64_t*) { return pending_exception_; });
    S("Throw", [this](Machine&, const uint64_t* a) { pending_exception_ = a[1]; return uint64_t(0); });
    S("ThrowNew", [this](Machine& m, const uint64_t* a) { auto* c = get(a[1]); pending_exception_ = new_instance(c ? c->s : "java/lang/Exception"); (void)m; return uint64_t(0); });
    S("IsSameObject", [](Machine&, const uint64_t* a) { return uint64_t(a[1] == a[2]); });
    S("IsInstanceOf", [](Machine&, const uint64_t*) { return uint64_t(1); });
    S("GetJavaVM", [this](Machine& m, const uint64_t* a) { m.mem().write<uint64_t>(a[1], vm_); return uint64_t(0); });
    S("AllocObject", [this](Machine&, const uint64_t* a) { auto* c = get(a[1]); return new_instance(c ? c->s : "?"); });
    S("RegisterNatives", [this](Machine& m, const uint64_t* a) {
        auto* c = get(a[1]); std::string cn = c ? c->s : "?";
        for (uint64_t i = 0; i < a[3]; i++) { uint64_t e = a[2] + 24 * i; natives[cn + "." + m.cstr(m.mem().read<uint64_t>(e)) + m.cstr(m.mem().read<uint64_t>(e + 8))] = m.mem().read<uint64_t>(e + 16); }
        return uint64_t(0); });
    auto mid = [this](bool st) { return [this, st](Machine& m, const uint64_t* a) {
        auto* c = get(a[1]); std::string cls = c ? c->s : "?", name = m.cstr(a[2]), sig = m.cstr(a[3]);
        if (m.trace) std::fprintf(stderr, "[java] lookup %s%s.%s%s\n", st ? "static " : "", cls.c_str(), name.c_str(), sig.c_str());
        return mid_for(cls, name, sig, st); }; };
    S("FromReflectedMethod", [this](Machine&, const uint64_t* a) {   // reflected Method stand-ins carry "class|name|signature"
        auto* o = get(a[1]); if (!o) return uint64_t(0);
        size_t p1 = o->s.find('|'), p2 = o->s.find('|', p1 + 1); if (p1 == std::string::npos || p2 == std::string::npos) return uint64_t(0);
        return mid_for(o->s.substr(0, p1), o->s.substr(p1 + 1, p2 - p1 - 1), o->s.substr(p2 + 1), false); });
    S("GetMethodID", mid(false)); S("GetStaticMethodID", mid(true));
    auto fid = [this](bool st) { return [this, st](Machine& m, const uint64_t* a) {
        auto* c = get(a[1]); uint64_t id = next_mid_; next_mid_ += 8; fids_[id] = {c ? c->s : "?", m.cstr(a[2]), m.cstr(a[3]), st}; if (m.trace) std::fprintf(stderr, "[java] field %s%s.%s %s\n", st ? "static " : "", fids_[id].cls.c_str(), fids_[id].name.c_str(), fids_[id].sig.c_str()); return id; }; };
    S("GetFieldID", fid(false)); S("GetStaticFieldID", fid(true));
    for (const char* t : kTypes) {
        std::string ty = t;
        S((std::string("Get") + ty + "Field").c_str(), [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); auto f = fids_.find(a[2]); return (o && f != fids_.end()) ? o->fields[f->second.name] : 0ull; });
        S((std::string("Set") + ty + "Field").c_str(), [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); auto f = fids_.find(a[2]); if (o && f != fids_.end()) o->fields[f->second.name] = a[3]; return uint64_t(0); });
        S((std::string("GetStatic") + ty + "Field").c_str(), [this](Machine&, const uint64_t* a) { auto f = fids_.find(a[2]); return f != fids_.end() ? static_fields_[f->second.cls + "." + f->second.name] : 0ull; });
        S((std::string("SetStatic") + ty + "Field").c_str(), [this](Machine&, const uint64_t* a) { auto f = fids_.find(a[2]); if (f != fids_.end()) static_fields_[f->second.cls + "." + f->second.name] = a[3]; return uint64_t(0); });
    }
    std::vector<std::string> all = std::vector<std::string>(std::begin(kTypes), std::end(kTypes)); all.push_back("Void");
    for (auto& t : all) {
        for (int v = 0; v < 3; v++) {
            const char* suf = v == 0 ? "" : v == 1 ? "V" : "A";
            S(("Call" + t + "Method" + suf).c_str(), [this, v](Machine&, const uint64_t* a) { return do_call("", a[1], a[2], a, v, 3); });
            S(("CallStatic" + t + "Method" + suf).c_str(), [this, v](Machine&, const uint64_t* a) { return do_call("", a[1], a[2], a, v, 3); });
            S(("CallNonvirtual" + t + "Method" + suf).c_str(), [this, v](Machine& m, const uint64_t* a) { (void)m; return do_call("", a[1], a[3], a, v, 4); });
        }
    }
    for (int v = 0; v < 3; v++) {
        const char* suf = v == 0 ? "" : v == 1 ? "V" : "A";
        S((std::string("NewObject") + suf).c_str(), [this, v](Machine&, const uint64_t* a) {
            auto* c = get(a[1]); uint64_t inst = new_instance(c ? c->s : "?"); do_call("", inst, a[2], a, v, 3); return inst; });
    }
    S("NewStringUTF", [this](Machine& m, const uint64_t* a) { auto str = m.cstr(a[1], 1 << 20); if (m.trace) std::fprintf(stderr, "[java] new String \"%s\"\n", str.c_str()); return new_string(str); });
    S("GetStringUTFChars", [this](Machine& m, const uint64_t* a) { auto* o = get(a[1]); if (a[2]) m.mem().write<uint8_t>(a[2], 1); return m.alloc_cstr(o ? o->s : ""); });
    S("ReleaseStringUTFChars", [](Machine&, const uint64_t*) { return uint64_t(0); });
    S("GetStringUTFLength", [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); return uint64_t(o ? o->s.size() : 0); });
    S("GetStringLength", [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); return uint64_t(o ? o->s.size() : 0); });
    S("GetArrayLength", [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); return uint64_t(o ? o->items.size() : 0); });
    S("NewObjectArray", [this](Machine&, const uint64_t* a) { Object o; o.kind = Object::Array; o.items.assign(a[1], a[3]); return ref(std::move(o)); });
    S("GetObjectArrayElement", [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); return (o && a[2] < o->items.size()) ? o->items[a[2]] : 0ull; });
    S("SetObjectArrayElement", [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); if (o && a[2] < o->items.size()) o->items[a[2]] = a[3]; return uint64_t(0); });
}

}  // namespace gru
