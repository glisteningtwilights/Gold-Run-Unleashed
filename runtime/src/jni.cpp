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

// UTF-8 <-> UTF-16 conversion for the JNI string functions (managed code passes strings as UTF-16)
static std::u16string to_u16(const std::string& s) {
    std::u16string o; for (size_t i = 0; i < s.size();) { unsigned char c = s[i]; uint32_t cp; int n;
        if (c < 0x80) { cp = c; n = 1; } else if ((c >> 5) == 6 && i + 1 < s.size()) { cp = ((c & 31) << 6) | (s[i + 1] & 63); n = 2; }
        else if ((c >> 4) == 14 && i + 2 < s.size()) { cp = ((c & 15) << 12) | ((s[i + 1] & 63) << 6) | (s[i + 2] & 63); n = 3; }
        else if ((c >> 3) == 30 && i + 3 < s.size()) { cp = ((c & 7) << 18) | ((s[i + 1] & 63) << 12) | ((s[i + 2] & 63) << 6) | (s[i + 3] & 63); n = 4; } else { cp = c; n = 1; }
        i += n; if (cp >= 0x10000) { cp -= 0x10000; o += char16_t(0xD800 + (cp >> 10)); o += char16_t(0xDC00 + (cp & 0x3FF)); } else o += char16_t(cp); }
    return o;
}
static std::string to_u8(const std::u16string& u) {
    std::string o; for (size_t i = 0; i < u.size(); i++) { uint32_t cp = u[i];
        if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < u.size() && u[i + 1] >= 0xDC00 && u[i + 1] < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (u[i + 1] - 0xDC00); i++; }
        if (cp < 0x80) o += char(cp); else if (cp < 0x800) { o += char(0xC0 | (cp >> 6)); o += char(0x80 | (cp & 63)); }
        else if (cp < 0x10000) { o += char(0xE0 | (cp >> 12)); o += char(0x80 | ((cp >> 6) & 63)); o += char(0x80 | (cp & 63)); }
        else { o += char(0xF0 | (cp >> 18)); o += char(0x80 | ((cp >> 12) & 63)); o += char(0x80 | ((cp >> 6) & 63)); o += char(0x80 | (cp & 63)); } }
    return o;
}

uint64_t Jvm::new_string(const std::string& s) { Object o; o.kind = Object::String; o.s = s; return ref(std::move(o)); }
uint64_t Jvm::new_byte_array(const std::string& b) { Object o; o.kind = Object::Array; o.s = "B"; for (unsigned char ch : b) o.items.push_back(ch); return ref(std::move(o)); }
uint64_t Jvm::new_int_array(const std::vector<uint64_t>& v) { Object o; o.kind = Object::Array; o.s = "I"; o.items = v; return ref(std::move(o)); }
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
    if (m_.trace) { std::string as; for (size_t i = 0; i < args.size(); i++) { if (ptypes[i].size() > 1 && ptypes[i][0] == 'L') { auto* o = get(args[i].i); as += o ? (o->s.empty() ? std::string("<obj ") + ptypes[i] + ">" : "\"" + o->s.substr(0, 80) + "\"") : "null"; } else as += std::to_string(args[i].i); as += ", "; }
        std::fprintf(stderr, "[java] %s  args(%s)\n", key.c_str(), as.c_str()); }
    {   // the game asking to leave: Application.Quit ends in one of these
        const std::string& n = mi.name, & c = mi.cls;
        const bool quit = ((n == "finish" || n == "finishAffinity" || n == "finishAndRemoveTask") && c.find("Activity") != std::string::npos) || n == "killProcess" || (c == "java/lang/System" && n == "exit") || (n == "quit" && c.find("UnityPlayer") != std::string::npos) || (c == "java/lang/Runtime" && (n == "exit" || n == "halt"));
        const bool maybe = quit || n.find("quit") != std::string::npos || n.find("Quit") != std::string::npos || n.find("finish") != std::string::npos || n.find("exit") != std::string::npos || n.find("kill") != std::string::npos;
        static int said = 0; if (maybe && said < 20) { said++; std::fprintf(stderr, "[java] %s the game called %s\n", quit ? "quit request:" : "possible quit call:", key.c_str()); }
        if (quit && on_quit) on_quit(); }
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
    S("FindClass", [this](Machine& m, const uint64_t* a) { Object o; o.kind = Object::Class; o.s = m.cstr(a[1]); classes_requested.push_back(o.s); if (m.trace) std::fprintf(stderr, "[java] FindClass %s\n", o.s.c_str()); return ref(std::move(o)); });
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
    S("IsInstanceOf", [this](Machine&, const uint64_t* a) {   // exact for input events (the engine branches on key vs. touch); permissive for everything else
        auto* o = get(a[1]); auto* c = get(a[2]); if (!o) return uint64_t(1); if (!c || o->s == c->s) return uint64_t(1);
        auto is_input = [](const std::string& n) { return n == "android/view/MotionEvent" || n == "android/view/KeyEvent" || n == "android/view/InputEvent"; };
        if (is_input(o->s) && is_input(c->s)) return uint64_t(c->s == "android/view/InputEvent" ? 1 : 0);
        return uint64_t(1); });
    S("GetJavaVM", [this](Machine& m, const uint64_t* a) { m.mem().write<uint64_t>(a[1], vm_); return uint64_t(0); });
    S("AllocObject", [this](Machine&, const uint64_t* a) { auto* c = get(a[1]); return new_instance(c ? c->s : "?"); });
    S("RegisterNatives", [this](Machine& m, const uint64_t* a) {
        auto* c = get(a[1]); std::string cn = c ? c->s : "?";
        for (uint64_t i = 0; i < a[3]; i++) { uint64_t e = a[2] + 24 * i; { std::string nn = cn + "." + m.cstr(m.mem().read<uint64_t>(e)) + m.cstr(m.mem().read<uint64_t>(e + 8)); if (std::getenv("GRU_NATIVES")) std::fprintf(stderr, "[native] %s\n", nn.c_str()); natives[nn] = m.mem().read<uint64_t>(e + 16); } }
        return uint64_t(0); });
    auto mid = [this](bool st) { return [this, st](Machine& m, const uint64_t* a) {
        auto* c = get(a[1]); std::string cls = c ? c->s : "?", name = m.cstr(a[2]), sig = m.cstr(a[3]);
        if (m.trace) std::fprintf(stderr, "[java] lookup %s%s.%s%s\n", st ? "static " : "", cls.c_str(), name.c_str(), sig.c_str());
        return mid_for(cls, name, sig, st); }; };
    S("FromReflectedMethod", [this](Machine&, const uint64_t* a) {   // reflected Method stand-ins carry "class|name|signature"
        auto* o = get(a[1]); if (!o) return uint64_t(0);
        size_t p1 = o->s.find('|'), p2 = o->s.find('|', p1 + 1); if (p1 == std::string::npos || p2 == std::string::npos) return uint64_t(0);
        auto st = o->fields.find("static"); bool is_static = st != o->fields.end() && st->second;
        return mid_for(o->s.substr(0, p1), o->s.substr(p1 + 1, p2 - p1 - 1), o->s.substr(p2 + 1), is_static); });
    S("FromReflectedField", [this](Machine&, const uint64_t* a) {   // Field stand-ins carry "class|name|signature" too
        auto* o = get(a[1]); if (!o) return uint64_t(0);
        size_t p1 = o->s.find('|'), p2 = o->s.find('|', p1 + 1); if (p1 == std::string::npos || p2 == std::string::npos) return uint64_t(0);
        auto st = o->fields.find("static"); bool is_static = st != o->fields.end() && st->second;
        uint64_t id = next_mid_; next_mid_ += 8; fids_[id] = {o->s.substr(0, p1), o->s.substr(p1 + 1, p2 - p1 - 1), o->s.substr(p2 + 1), is_static}; return id; });
    S("GetMethodID", mid(false)); S("GetStaticMethodID", mid(true));
    auto fid = [this](bool st) { return [this, st](Machine& m, const uint64_t* a) {
        auto* c = get(a[1]); uint64_t id = next_mid_; next_mid_ += 8; fids_[id] = {c ? c->s : "?", m.cstr(a[2]), m.cstr(a[3]), st}; if (m.trace) std::fprintf(stderr, "[java] field %s%s.%s %s\n", st ? "static " : "", fids_[id].cls.c_str(), fids_[id].name.c_str(), fids_[id].sig.c_str()); return id; }; };
    S("GetFieldID", fid(false)); S("GetStaticFieldID", fid(true));
    for (const char* t : kTypes) {
        std::string ty = t;
        { const bool fp = std::string(ty) == "Float" || std::string(ty) == "Double";   // floating-point results come back in a vector register, not x0
            S((std::string("Get") + ty + "Field").c_str(), [this, fp](Machine& m, const uint64_t* a) { auto* o = get(a[1]); auto f = fids_.find(a[2]); uint64_t r = (o && f != fids_.end()) ? o->fields[f->second.name] : 0ull; if (fp) m.cpu().set_vec_lo(0, r); return r; }); }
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
    S("GetStringLength", [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); return uint64_t(o ? to_u16(o->s).size() : 0); });
    S("NewString", [this](Machine& m, const uint64_t* a) { std::u16string u; for (uint64_t i = 0; i < a[2]; i++) u += char16_t(m.mem().read<uint16_t>(a[1] + i * 2)); auto str = to_u8(u); if (m.trace) std::fprintf(stderr, "[java] new String(utf16) \"%s\"\n", str.c_str()); return new_string(str); });
    auto chars = [this](Machine& m, const uint64_t* a) { auto* o = get(a[1]); auto u = to_u16(o ? o->s : ""); uint64_t p = m.alloc((u.size() + 1) * 2, 2); for (size_t i = 0; i < u.size(); i++) m.mem().write<uint16_t>(p + i * 2, u[i]); m.mem().write<uint16_t>(p + u.size() * 2, 0); if (a[2]) m.mem().write<uint8_t>(a[2], 1); return p; };
    S("GetStringChars", chars); S("GetStringCritical", chars);
    S("ReleaseStringChars", [](Machine&, const uint64_t*) { return uint64_t(0); }); S("ReleaseStringCritical", [](Machine&, const uint64_t*) { return uint64_t(0); });
    S("GetStringRegion", [this](Machine& m, const uint64_t* a) { auto* o = get(a[1]); auto u = to_u16(o ? o->s : ""); for (uint64_t i = 0; i < a[3] && a[2] + i < u.size(); i++) m.mem().write<uint16_t>(a[4] + i * 2, u[a[2] + i]); return uint64_t(0); });
    S("GetStringUTFRegion", [this](Machine& m, const uint64_t* a) { auto* o = get(a[1]); auto u = to_u16(o ? o->s : ""); std::u16string sub = a[2] < u.size() ? u.substr(a[2], a[3]) : u""; auto b = to_u8(sub); for (size_t i = 0; i < b.size(); i++) m.mem().write<uint8_t>(a[4] + i, uint8_t(b[i])); m.mem().write<uint8_t>(a[4] + b.size(), 0); return uint64_t(0); });
    // primitive arrays: elements live in Object::items (one 64-bit slot each, floats as bits); Object::s holds the JNI type letter
    {   struct PT { const char* name; char letter; int size; };
        static const PT pts[] = {{"Boolean", 'Z', 1}, {"Byte", 'B', 1}, {"Char", 'C', 2}, {"Short", 'S', 2}, {"Int", 'I', 4}, {"Long", 'J', 8}, {"Float", 'F', 4}, {"Double", 'D', 8}};
        auto esize = [](char l) { switch (l) { case 'S': case 'C': return 2; case 'I': case 'F': return 4; case 'J': case 'D': return 8; default: return 1; } };
        auto read_elems = [](Machine& m, uint64_t buf, int size, uint64_t count) { std::vector<uint64_t> v(count); for (uint64_t i = 0; i < count; i++) { uint64_t x = 0; std::memcpy(&x, m.mem().ptr(buf + i * size, size), size); v[i] = x; } return v; };
        auto write_elems = [](Machine& m, uint64_t buf, int size, const std::vector<uint64_t>& v, uint64_t from, uint64_t count) { for (uint64_t i = 0; i < count && from + i < v.size(); i++) { uint64_t x = v[from + i]; std::memcpy(m.mem().ptr(buf + i * size, size), &x, size); } };
        for (auto& t : pts) {
            std::string n = t.name; char L = t.letter; int sz = t.size;
            S(("New" + n + "Array").c_str(), [this, L](Machine&, const uint64_t* a) { Object o; o.kind = Object::Array; o.s = std::string(1, L); o.items.assign(a[1], 0); return ref(std::move(o)); });
            S(("Get" + n + "ArrayRegion").c_str(), [this, sz, write_elems](Machine& m, const uint64_t* a) { auto* o = get(a[1]); if (o) write_elems(m, a[4], sz, o->items, a[2], a[3]); return uint64_t(0); });
            S(("Set" + n + "ArrayRegion").c_str(), [this, sz, read_elems](Machine& m, const uint64_t* a) { auto* o = get(a[1]); if (o) { auto v = read_elems(m, a[4], sz, a[3]); for (uint64_t i = 0; i < a[3] && a[2] + i < o->items.size(); i++) o->items[a[2] + i] = v[i]; } return uint64_t(0); });
            S(("Get" + n + "ArrayElements").c_str(), [this, sz, write_elems](Machine& m, const uint64_t* a) { auto* o = get(a[1]); if (!o) return uint64_t(0); uint64_t p = m.alloc(o->items.size() * sz + 16, 16); write_elems(m, p, sz, o->items, 0, o->items.size()); if (a[2]) m.mem().write<uint8_t>(a[2], 1); return p; });
            S(("Release" + n + "ArrayElements").c_str(), [this, sz, read_elems](Machine& m, const uint64_t* a) { auto* o = get(a[1]); if (o && a[3] != 2 /* JNI_ABORT */) o->items = read_elems(m, a[2], sz, o->items.size()); return uint64_t(0); });
        }
        S("GetPrimitiveArrayCritical", [this, esize, write_elems](Machine& m, const uint64_t* a) { auto* o = get(a[1]); if (!o) return uint64_t(0); int sz = esize(o->s.empty() ? 'B' : o->s[0]); uint64_t p = m.alloc(o->items.size() * sz + 16, 16); write_elems(m, p, sz, o->items, 0, o->items.size()); if (a[2]) m.mem().write<uint8_t>(a[2], 1); return p; });
        S("ReleasePrimitiveArrayCritical", [this, esize, read_elems](Machine& m, const uint64_t* a) { auto* o = get(a[1]); if (o && a[3] != 2) o->items = read_elems(m, a[2], esize(o->s.empty() ? 'B' : o->s[0]), o->items.size()); return uint64_t(0); });
    }
    S("GetArrayLength", [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); return uint64_t(o ? o->items.size() : 0); });
    S("NewObjectArray", [this](Machine&, const uint64_t* a) { Object o; o.kind = Object::Array; o.items.assign(a[1], a[3]); return ref(std::move(o)); });
    S("GetObjectArrayElement", [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); return (o && a[2] < o->items.size()) ? o->items[a[2]] : 0ull; });
    S("SetObjectArrayElement", [this](Machine&, const uint64_t* a) { auto* o = get(a[1]); if (o && a[2] < o->items.size()) o->items[a[2]] = a[3]; return uint64_t(0); });
}

}  // namespace gru
