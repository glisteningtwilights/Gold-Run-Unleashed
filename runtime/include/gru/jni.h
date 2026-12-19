#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "gru/machine.h"

namespace gru {

// Stand-in for the Java VM. Objects are opaque handles; the game's Java-side calls are answered from a registry
// of C++ implementations. Calls without an implementation are logged and return zero/null.
class Jvm {
public:
    struct Value { uint64_t i = 0; double d = 0; };
    struct Object { enum Kind { Class, String, Instance, Array } kind = Instance; std::string s; std::map<std::string, uint64_t> fields; std::vector<uint64_t> items; };
    using Method = std::function<Value(Jvm&, uint64_t thiz, std::vector<Value>& args)>;

    explicit Jvm(Machine& m);
    Machine& machine() { return m_; }
    uint64_t java_vm() const { return vm_; }
    uint64_t env() const { return env_; }

    uint64_t new_string(const std::string& s);
    uint64_t new_byte_array(const std::string& bytes);              // a Java byte[] holding `bytes`
    uint64_t new_int_array(const std::vector<uint64_t>& values);   // a Java int[] holding `values`
    uint64_t new_instance(const std::string& cls);
    Object* get(uint64_t handle);
    uint64_t new_class(const std::string& name);
    void throw_new(const std::string& cls) { pending_exception_ = new_instance(cls); }
    void set_static(const std::string& cls, const std::string& name, uint64_t v) { static_fields_[cls + "." + name] = v; }
    uint64_t pending_exception() const { return pending_exception_; }
    void clear_exception() { pending_exception_ = 0; }
    void register_method(const std::string& cls, const std::string& name, const std::string& sig, Method fn) { methods_[cls + "." + name + sig] = std::move(fn); }

    std::map<std::string, uint64_t> natives;          // "class.name(sig)" -> guest function pointer, from RegisterNatives
    std::map<std::string, int> java_calls;            // "class.name(sig)" -> times called
    std::function<void()> on_quit;                    // the game asked to leave (Activity.finish, Process.killProcess, System.exit...)
    std::map<std::string, int> unimplemented_java;    // subset without an implementation
    std::vector<std::string> classes_requested;
    bool auto_objects = true;   // unimplemented methods that return an object return an empty instance so the caller can continue

private:
    struct MethodId { std::string cls, name, sig; bool is_static; };
    uint64_t ref(Object o);
    Machine& m_;
    uint64_t pending_exception_ = 0;
    uint64_t vm_ = 0, env_ = 0, next_handle_ = 0x70000000, next_mid_ = 0x60000000;
    std::map<uint64_t, Object> handles_;
    std::map<uint64_t, MethodId> mids_;
    std::map<uint64_t, MethodId> fids_;
    std::map<std::string, Method> methods_;
    std::map<std::string, uint64_t> static_fields_, mid_by_key_;
    uint64_t mid_for(const std::string& cls, const std::string& name, const std::string& sig, bool is_static);
    void install();
    uint64_t do_call(const std::string& rtype, uint64_t thiz, uint64_t mid, const uint64_t* x, int variant, int first_arg_reg);
};

}  // namespace gru
