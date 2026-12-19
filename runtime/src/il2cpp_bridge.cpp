#include "gru/il2cpp_bridge.h"
#include <cstdio>
#include <map>
#include <mutex>

namespace gru {

// The bridge is created for every little query, and the machine's allocator never gives memory back, so everything it needs more than once is kept:
// its scratch space, the assembly list, class / method / field look-ups and the text it passes in. Without this each query leaked memory and re-walked every assembly.
namespace {
std::mutex g_mu; uint64_t g_scratch = 0; std::vector<uint64_t> g_images;
std::map<std::string, uint64_t> g_classes, g_strings; std::map<std::string, uint64_t> g_methods, g_fields;
}
Il2cppBridge::Il2cppBridge(Machine& m) : m_(m) {
    { std::lock_guard<std::mutex> l(g_mu); if (!g_scratch) g_scratch = m.alloc(1024); scratch_ = g_scratch; }
    if (fn("il2cpp_domain_get")) domain_ = call("il2cpp_domain_get", {});
}
static uint64_t interned(Machine& m, const std::string& s) {
    std::lock_guard<std::mutex> l(g_mu); auto it = g_strings.find(s); if (it != g_strings.end()) return it->second;
    return g_strings[s] = m.alloc_cstr(s);
}

uint64_t Il2cppBridge::fn(const char* name) const {
    auto* img = m_.image("libil2cpp.so"); if (!img) return 0; auto e = img->exports.find(name); return e == img->exports.end() ? 0 : e->second;
}

std::vector<uint64_t> Il2cppBridge::images() {
    { std::lock_guard<std::mutex> l(g_mu); if (!g_images.empty()) return g_images; }
    std::vector<uint64_t> out; if (!domain_) return out;
    uint64_t arr = call("il2cpp_domain_get_assemblies", {domain_, scratch_}); size_t n = m_.mem().read<uint64_t>(scratch_);
    for (size_t i = 0; i < n && i < 512; i++) out.push_back(call("il2cpp_assembly_get_image", {m_.mem().read<uint64_t>(arr + i * 8)}));
    if (n >= 8) { std::lock_guard<std::mutex> l(g_mu); g_images = out; }   // the game's assemblies are all loaded by the time anything here runs
    return out;
}

std::string Il2cppBridge::name_of(uint64_t k) { return m_.cstr(call("il2cpp_class_get_name", {k})); }

std::vector<Il2cppBridge::Method> Il2cppBridge::find(const std::string& needle, const std::string& cls_needle) {
    std::vector<Method> out;
    for (uint64_t img : images()) {
        uint64_t count = call("il2cpp_image_get_class_count", {img});
        for (uint64_t i = 0; i < count; i++) {
            uint64_t k = call("il2cpp_image_get_class", {img, i}); if (!k) continue;
            std::string cls = m_.cstr(call("il2cpp_class_get_name", {k})); if (!cls_needle.empty() && cls.find(cls_needle) == std::string::npos) continue;
            m_.mem().write<uint64_t>(scratch_ + 64, 0);
            for (;;) {
                uint64_t me = call("il2cpp_class_get_methods", {k, scratch_ + 64}); if (!me) break;
                std::string name = m_.cstr(call("il2cpp_method_get_name", {me})); if (name.find(needle) == std::string::npos) continue;
                Method r; r.klass = k; r.method = me; r.cls = cls; r.ns = m_.cstr(call("il2cpp_class_get_namespace", {k})); r.name = name;
                r.params = int(int32_t(call("il2cpp_method_get_param_count", {me}))); r.is_static = (call("il2cpp_method_get_flags", {me, 0}) & 0x10) != 0; out.push_back(r);
            }
        }
    }
    return out;
}

uint64_t Il2cppBridge::klass(const std::string& ns, const std::string& name) {
    const std::string key = ns + "|" + name;
    { std::lock_guard<std::mutex> l(g_mu); auto it = g_classes.find(key); if (it != g_classes.end()) return it->second; }
    uint64_t n = interned(m_, ns), c = interned(m_, name);
    for (uint64_t img : images()) if (uint64_t k = call("il2cpp_class_from_name", {img, n, c})) { std::lock_guard<std::mutex> l(g_mu); return g_classes[key] = k; }
    return 0;
}

uint64_t Il2cppBridge::method(uint64_t k, const std::string& name, int params) {
    const std::string key = std::to_string(k) + "|" + name + "|" + std::to_string(params);
    { std::lock_guard<std::mutex> l(g_mu); auto it = g_methods.find(key); if (it != g_methods.end()) return it->second; }
    uint64_t me = call("il2cpp_class_get_method_from_name", {k, interned(m_, name), uint64_t(int64_t(params))});
    if (me) { std::lock_guard<std::mutex> l(g_mu); g_methods[key] = me; }
    return me;
}

uint64_t Il2cppBridge::invoke(uint64_t me, uint64_t instance, const std::vector<uint64_t>& args, uint64_t* exception) {
    uint64_t arr = args.size() <= 28 ? scratch_ + 256 : m_.alloc(8 * (args.size() + 1)); for (size_t i = 0; i < args.size(); i++) m_.mem().write<uint64_t>(arr + 8 * i, args[i]);
    m_.mem().write<uint64_t>(scratch_ + 128, 0);
    uint64_t r = call("il2cpp_runtime_invoke", {me, instance, args.empty() ? 0 : arr, scratch_ + 128});
    if (exception) *exception = m_.mem().read<uint64_t>(scratch_ + 128);
    return r;
}

std::string Il2cppBridge::class_name(uint64_t o) { return o ? name_of(call("il2cpp_object_get_class", {o})) : ""; }
uint64_t Il2cppBridge::unbox(uint64_t b) { return b ? call("il2cpp_object_unbox", {b}) : 0; }

uint64_t Il2cppBridge::call_method(uint64_t o, const std::string& name, const std::vector<uint64_t>& args, bool* found) {
    uint64_t k = o ? call("il2cpp_object_get_class", {o}) : 0; uint64_t me = k ? method(k, name, int(args.size())) : 0; if (found) *found = me != 0; if (!me) return 0;
    uint64_t exc = 0; uint64_t r = invoke(me, o, args, &exc); if (exc) std::fprintf(stderr, "[il2cpp] %s threw a managed exception\n", name.c_str()); return r;
}
uint64_t Il2cppBridge::call_static(const std::string& ns, const std::string& cls, const std::string& name, const std::vector<uint64_t>& args) {
    uint64_t k = klass(ns, cls); uint64_t me = k ? method(k, name, int(args.size())) : 0; if (!me) return 0; uint64_t exc = 0; uint64_t r = invoke(me, 0, args, &exc);
    if (exc) std::fprintf(stderr, "[il2cpp] %s threw a managed exception\n", name.c_str()); return r;
}

uint64_t Il2cppBridge::field_object(uint64_t o, const char* name) {
    uint64_t k = o ? call("il2cpp_object_get_class", {o}) : 0; if (!k) return 0;
    const std::string key = std::to_string(k) + "|" + name; uint64_t f = 0;
    { std::lock_guard<std::mutex> l(g_mu); auto it = g_fields.find(key); if (it != g_fields.end()) f = it->second; }
    if (!f) { f = call("il2cpp_class_get_field_from_name", {k, interned(m_, name)}); if (!f) return 0; std::lock_guard<std::mutex> l(g_mu); g_fields[key] = f; }
    uint64_t out = scratch_ + 144; m_.mem().write<uint64_t>(out, 0); call("il2cpp_field_get_value", {o, f, out}); return m_.mem().read<uint64_t>(out);
}

uint64_t Il2cppBridge::param_class(uint64_t me, int i) { uint64_t t = call("il2cpp_method_get_param", {me, uint64_t(i)}); return t ? call("il2cpp_class_from_type", {t}) : 0; }

uint64_t Il2cppBridge::type_object(uint64_t k) { return call("il2cpp_type_get_object", {call("il2cpp_class_get_type", {k})}); }

}  // namespace gru
