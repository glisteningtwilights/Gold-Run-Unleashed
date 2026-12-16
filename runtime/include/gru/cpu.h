#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include "gru/guest_memory.h"

namespace gru {

// CPU translator interface. The loader only talks to this, so the backend (Dynarmic today)
// can be swapped without touching the rest of the runtime.
class Cpu {
public:
    virtual ~Cpu() = default;
    virtual void set_reg(int index, uint64_t value) = 0;   // x0..x30
    virtual uint64_t reg(int index) const = 0;
    virtual void set_sp(uint64_t value) = 0;
    virtual void set_pc(uint64_t value) = 0;
    virtual uint64_t pc() const = 0;
    virtual void set_tls(uint64_t value) = 0;               // TPIDR_EL0
    virtual void run() = 0;                                  // returns when halt() is called (e.g. from an svc handler)
    virtual void halt() = 0;
    virtual void invalidate(uint64_t addr, uint64_t size) = 0;

    std::function<void(Cpu&, uint32_t imm)> on_svc;
};

std::unique_ptr<Cpu> make_dynarmic_cpu(GuestMemory& mem);

}  // namespace gru
