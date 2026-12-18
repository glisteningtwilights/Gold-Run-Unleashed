// Calls into the game's own managed code through the IL2CPP runtime that ships in its libil2cpp.so. Used for the few places where a PC
// needs the game to do something it has no keyboard or mouse path for (pausing from Escape, telling the cursor what is under it).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "gru/machine.h"

namespace gru {

class Il2cppBridge {
public:
    explicit Il2cppBridge(Machine& m);
    bool ok() const { return domain_ != 0; }
    struct Method { uint64_t klass = 0, method = 0; std::string ns, cls, name; int params = 0; bool is_static = false; };
    // Every method whose name contains `needle` (and optionally whose class contains `cls_needle`).
    std::vector<Method> find(const std::string& needle, const std::string& cls_needle = "");
    uint64_t klass(const std::string& ns, const std::string& name);           // looks through every assembly
    uint64_t method(uint64_t klass, const std::string& name, int params);
    // runtime_invoke: returns the boxed result (0 for void). `exception` receives the managed exception object if one was thrown.
    uint64_t invoke(uint64_t method, uint64_t instance, const std::vector<uint64_t>& args, uint64_t* exception = nullptr);
    uint64_t type_object(uint64_t klass);                                       // System.Type for a class
    std::string name_of(uint64_t klass);
    std::string class_name(uint64_t object);                                    // class of a managed object
    uint64_t call_method(uint64_t object, const std::string& name, const std::vector<uint64_t>& args = {}, bool* found = nullptr);   // instance method looked up on the object's class chain
    uint64_t call_static(const std::string& ns, const std::string& cls, const std::string& name, const std::vector<uint64_t>& args = {});
    uint64_t call_raw(const char* name, std::initializer_list<uint64_t> args) { return call(name, args); }   // any il2cpp_* export, for probes
    uint64_t field_object(uint64_t object, const char* name);                   // value of an object-typed instance field (0 if missing)
    uint64_t param_class(uint64_t method, int index);                           // class of a method's parameter (0 if unknown)
    uint64_t unbox(uint64_t boxed);                                             // pointer to the value inside a boxed primitive

private:
    uint64_t fn(const char* name) const;
    uint64_t call(const char* name, std::initializer_list<uint64_t> args) { return m_.call(fn(name), args); }
    std::vector<uint64_t> images();
    Machine& m_; uint64_t domain_ = 0; uint64_t scratch_ = 0;
};
}  // namespace gru
