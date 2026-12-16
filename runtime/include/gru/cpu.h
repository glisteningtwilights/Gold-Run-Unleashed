#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include "gru/guest_memory.h"

namespace gru {

// CPU translator interface. The loader only talks to this, so the backend (Dynarmic today)
// can be swapped without touching the rest of the runtime.
struct CpuState {
    std::array<uint64_t, 31> x{};
    uint64_t sp = 0, pc = 0, tls = 0;
    std::array<std::array<uint64_t, 2>, 32> v{};
    uint32_t fpcr = 0, fpsr = 0, pstate = 0;
};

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
    virtual uint64_t vec_lo(int index) const = 0;
    virtual uint64_t sp() const = 0;
    virtual void set_vec_lo(int index, uint64_t bits) = 0;    // low 64 bits of v0..v31 (float/double returns)
    virtual CpuState save() const = 0;
    virtual void restore(const CpuState& s) = 0;

    std::function<void(Cpu&, uint32_t imm)> on_svc;
    std::function<void(Cpu&)> on_yield;   // YIELD hint (spin-wait loops): lets other guest threads run
};

std::unique_ptr<Cpu> make_dynarmic_cpu(GuestMemory& mem);

}  // namespace gru
