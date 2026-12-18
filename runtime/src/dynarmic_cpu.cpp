#include <exception>
#include <typeinfo>
#include "gru/cpu.h"
#include "gru/prof.h"
#include <cstdio>
#include <dynarmic/interface/A64/a64.h>
#include <dynarmic/interface/A64/config.h>
#include <cstdlib>
#include <dynarmic/interface/exclusive_monitor.h>

namespace gru {
namespace {
using namespace Dynarmic::A64;

class DynarmicCpu final : public Cpu, private UserCallbacks {
public:
    explicit DynarmicCpu(GuestMemory& mem) : mem_(mem), monitor_(1) {
        UserConfig cfg;
        cfg.callbacks = this;
        cfg.global_monitor = &monitor_;
        cfg.tpidr_el0 = &tls_;
        cfg.tpidrro_el0 = &tls_;
        cfg.define_unpredictable_behaviour = true;
        cfg.enable_cycle_counting = false;   // nothing here uses the cycle count; skipping it makes every translated block cheaper
        if (mem.page_table()) {   // direct guest->host access for plain loads/stores; anything unmapped or page-straddling still goes through the callbacks
            cfg.page_table = mem.page_table(); cfg.page_table_address_space_bits = GuestMemory::kTableBits; cfg.silently_mirror_page_table = false;
            cfg.detect_misaligned_access_via_page_table = 16 | 32 | 64 | 128; cfg.only_detect_misalignment_via_page_table_on_page_boundary = true;
        }
        jit_ = std::make_unique<Jit>(cfg);
    }
    void set_reg(int i, uint64_t v) override { jit_->SetRegister(i, v); }
    uint64_t reg(int i) const override { return jit_->GetRegister(i); }
    void set_sp(uint64_t v) override { jit_->SetSP(v); }
    void set_pc(uint64_t v) override { jit_->SetPC(v); }
    uint64_t pc() const override { return jit_->GetPC(); }
    void set_tls(uint64_t v) override { tls_ = v; }
    void run() override { jit_->ClearHalt(); jit_->Run(); }
    void halt() override { jit_->HaltExecution(); }
    void invalidate(uint64_t a, uint64_t n) override { jit_->InvalidateCacheRange(a, n); }
    uint64_t vec_lo(int i) const override { return jit_->GetVector(i)[0]; }
    uint64_t sp() const override { return jit_->GetSP(); }
    void set_vec_lo(int i, uint64_t bits) override { jit_->SetVector(i, {bits, 0}); }
    CpuState save() const override {
        CpuState s; s.x = jit_->GetRegisters(); s.sp = jit_->GetSP(); s.pc = jit_->GetPC(); s.tls = tls_;
        auto v = jit_->GetVectors(); for (int i = 0; i < 32; i++) s.v[i] = {v[i][0], v[i][1]};
        s.fpcr = jit_->GetFpcr(); s.fpsr = jit_->GetFpsr(); s.pstate = jit_->GetPstate(); return s;
    }
    void restore(const CpuState& s) override {
        jit_->SetRegisters(s.x); jit_->SetSP(s.sp); jit_->SetPC(s.pc); tls_ = s.tls;
        std::array<Vector, 32> v; for (int i = 0; i < 32; i++) v[i] = {s.v[i][0], s.v[i][1]};
        jit_->SetVectors(v); jit_->SetFpcr(s.fpcr); jit_->SetPstate(s.pstate);
    }

private:
    std::optional<std::uint32_t> MemoryReadCode(VAddr a) override { g_prof.code_reads++; return mem_.read<uint32_t>(a); }
    std::uint8_t MemoryRead8(VAddr a) override { return mem_.read<uint8_t>(a); }
    std::uint16_t MemoryRead16(VAddr a) override { return mem_.read<uint16_t>(a); }
    std::uint32_t MemoryRead32(VAddr a) override { return mem_.read<uint32_t>(a); }
    std::uint64_t MemoryRead64(VAddr a) override { return mem_.read<uint64_t>(a); }
    Vector MemoryRead128(VAddr a) override { return {mem_.read<uint64_t>(a), mem_.read<uint64_t>(a + 8)}; }
    void MemoryWrite8(VAddr a, std::uint8_t v) override { mem_.write(a, v); }
    void MemoryWrite16(VAddr a, std::uint16_t v) override { mem_.write(a, v); }
    void MemoryWrite32(VAddr a, std::uint32_t v) override { mem_.write(a, v); }
    void MemoryWrite64(VAddr a, std::uint64_t v) override { mem_.write(a, v); }
    void MemoryWrite128(VAddr a, Vector v) override { mem_.write(a, v[0]); mem_.write(a + 8, v[1]); }
    bool MemoryWriteExclusive8(VAddr a, std::uint8_t v, std::uint8_t e) override { return cas(a, v, e); }
    bool MemoryWriteExclusive16(VAddr a, std::uint16_t v, std::uint16_t e) override { return cas(a, v, e); }
    bool MemoryWriteExclusive32(VAddr a, std::uint32_t v, std::uint32_t e) override { return cas(a, v, e); }
    bool MemoryWriteExclusive64(VAddr a, std::uint64_t v, std::uint64_t e) override { return cas(a, v, e); }
    bool MemoryWriteExclusive128(VAddr a, Vector v, Vector e) override {
        if (mem_.read<uint64_t>(a) != e[0] || mem_.read<uint64_t>(a + 8) != e[1]) return false;
        mem_.write(a, v[0]); mem_.write(a + 8, v[1]); return true;
    }
    template <class T> bool cas(VAddr a, T v, T e) { if (mem_.read<T>(a) != e) return false; mem_.write(a, v); return true; }

    void InterpreterFallback(VAddr, size_t) override { jit_->HaltExecution(); }
    // A C++ exception cannot travel back through translated code. Anything thrown in the host's side of a callback is named here, with where the guest was, before the process ends.
    template <class F> void guarded(const char* what, F&& f) {
        try { f(); }
        catch (const std::exception& e) { std::fprintf(stderr, "[crash] %s threw %s: %s (guest pc 0x%llx)\n", what, typeid(e).name(), e.what(), (unsigned long long)jit_->GetPC()); }
        catch (...) { std::fprintf(stderr, "[crash] %s threw something that is not a std::exception (guest pc 0x%llx)\n", what, (unsigned long long)jit_->GetPC()); }
        std::fflush(stderr); std::abort();
    }
    void CallSVC(std::uint32_t imm) override { try { if (on_svc) on_svc(*this, imm); else jit_->HaltExecution(); } catch (...) { guarded("a host call (svc)", [] { throw; }); } }
    void ExceptionRaised(VAddr pc, Exception e) override {
        // Hint instructions: SEV/SEVL set the "event" flag (nothing to do here, execution carries on at the next instruction); WFE/WFI wait for another
        // thread, which on this single host thread means letting the other guest threads run. Stopping here would abandon the guest function half way.
        if (e == Exception::SendEvent || e == Exception::SendEventLocal) { jit_->SetPC(pc + 4); return; }
        if (e == Exception::WaitForEvent || e == Exception::WaitForInterrupt) { jit_->SetPC(pc + 4); if (on_yield) try { on_yield(*this); } catch (...) { guarded("switching guest threads (wait)", [] { throw; }); } return; }
        if (e == Exception::Yield) { jit_->SetPC(pc + 4); if (on_yield) { try { on_yield(*this); } catch (...) { guarded("switching guest threads (yield)", [] { throw; }); } } else jit_->HaltExecution(); return; }
        std::fprintf(stderr, "[gru] CPU exception %d at pc=0x%llx insn=0x%08x\n", int(e), (unsigned long long)pc, mem_.read<uint32_t>(pc));
        jit_->HaltExecution(); }
    void AddTicks(std::uint64_t) override {}
    std::uint64_t GetTicksRemaining() override { return 1ull << 60; }
    std::uint64_t GetCNTPCT() override { return 0; }

    GuestMemory& mem_;
    std::uint64_t tls_ = 0;
    Dynarmic::ExclusiveMonitor monitor_;
    std::unique_ptr<Jit> jit_;
};
}  // namespace

std::unique_ptr<Cpu> make_dynarmic_cpu(GuestMemory& mem) { return std::make_unique<DynarmicCpu>(mem); }

}  // namespace gru
