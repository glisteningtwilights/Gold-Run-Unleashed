#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <exception>
#include <typeinfo>
#include <windows.h>
#endif
#include <atomic>
#include "lz4_block.h"
#include "gru/machine.h"
#include "gru/prof.h"
#include "gru/audio.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>
#include <tuple>
#include <map>
#include <thread>
#include <cstring>
#include <fstream>
#include <iterator>

namespace gru {

Machine::~Machine() { if (current == this) current = nullptr; preempt_stop = true; if (preempt_thread.joinable()) preempt_thread.join(); }
void Machine::start_preemption() {
    if (std::getenv("GRU_NO_PREEMPT") || preempt_thread.joinable()) return;
    // All the game's threads share one host thread, so a loading thread only moves when the busy one gives up its turn. Short turns keep a menu that is waiting
    // for its assets from sitting through long ones. (An ordinary Windows sleep lasts a whole timer tick, so it needs the high-resolution timer there.)
    preempt_thread = std::thread([this] {
        constexpr int kTurnMs = 2;
#ifdef _WIN32
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
#endif
        while (!preempt_stop) {
#ifdef _WIN32
            LARGE_INTEGER due; due.QuadPart = -10'000LL * kTurnMs;
            if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 100);
            else
#endif
                std::this_thread::sleep_for(std::chrono::milliseconds(kTurnMs));
            preempt_request = true; if (cur_cpu_) cur_cpu_->halt();
        }
#ifdef _WIN32
        if (timer) CloseHandle(timer);
#endif
    });
}

Machine::Machine() {
    current = this;
    stub_mem_.assign(0x100000, 0); data_mem_.assign(0x100000, 0); sentinel_mem_.assign(0x1000, 0);
    tls_mem_.assign(0x10000, 0); heap_mem_.assign(kHeapSize, 0); stack_mem_.assign(kStackSize, 0);
    mem_.map(kStubBase, stub_mem_.data(), stub_mem_.size());
    mem_.map(kDataBase, data_mem_.data(), data_mem_.size());
    mem_.map(kSentinel, sentinel_mem_.data(), sentinel_mem_.size());
    mem_.map(kTlsBase, tls_mem_.data(), tls_mem_.size());
    mem_.map(kHeapBase, heap_mem_.data(), heap_mem_.size());
    mem_.map(kStackTop - kStackSize, stack_mem_.data(), stack_mem_.size());
    mem_.reserve(kArenaBase, kArenaSize);
    uint32_t halt = 0xd4000001u | (0xFFFFu << 5);                    // svc #0xFFFF
    std::memcpy(sentinel_mem_.data(), &halt, 4);
    uint32_t exitc = 0xd4000001u | (0xFFFEu << 5);                   // svc #0xFFFE (thread exit)
    std::memcpy(sentinel_mem_.data() + 8, &exitc, 4);
    uint32_t sigret = 0xd4000001u | (0xFFFDu << 5);                  // svc #0xFFFD (return from a signal handler)
    std::memcpy(sentinel_mem_.data() + 16, &sigret, 4);
    cur_cpu_ = &cpu_at(0);
    threads_.emplace_back(); threads_[0].id = 0; threads_[0].tls = kTlsBase; threads_[0].stack_base = kStackTop - kStackSize; threads_[0].stack_size = kStackSize;
    install_libc_shims(*this);
    install_file_shims(*this);
    install_thread_shims(*this);
    install_printf_shims(*this);
    install_misc_shims(*this);
    install_zlib_shims(*this);
    install_fs_shims(*this);
    install_signal_shims(*this);
    install_libm_shims(*this);
    install_aaudio_shims(*this);
    install_sys_shims(*this);
}

uint64_t Machine::stub_for(const std::string& name) {
    auto it = stub_index_.find(name);
    if (it != stub_index_.end()) return kStubBase + 8ull * it->second;
    uint32_t idx = uint32_t(stub_names_.size()); stub_names_.push_back(name); stub_index_[name] = idx;
    uint32_t code[2] = {0xd4000001u | (idx << 5), 0xd65f03c0u};      // svc #idx ; ret
    std::memcpy(stub_mem_.data() + 8ull * idx, code, 8);
    return kStubBase + 8ull * idx;
}

uint64_t Machine::data_symbol(const std::string& name, uint64_t size) {
    auto it = data_syms_.find(name); if (it != data_syms_.end()) return it->second;
    uint64_t a = data_top_; data_top_ += (size + 15) & ~15ull; data_syms_[name] = a; return a;
}

Cpu& Machine::cpu_at(int depth) {
    while (int(cpus_.size()) <= depth) {
        cpus_.push_back(make_dynarmic_cpu(mem_));
        cpus_.back()->on_svc = [this](Cpu& c, uint32_t imm) { handle_svc(c, imm); };
        cpus_.back()->on_yield = [this](Cpu&) { if (depth_ == 0) yield_current(); };
    }
    return *cpus_[depth];
}

namespace {
// The game's monotonic clock counts from the start of the player (plus an hour), not from the PC's boot. The game keeps milliseconds in 32-bit values in places,
// which go wrong once a PC has been up for 24.8 days (the sign) or 49.7 days (the wrap); an Android phone's clock hardly ever gets there.
// GRU_CLOCK_START_S sets the starting value in seconds, to test with a long uptime.
int64_t real_steady() {
    static const int64_t base = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    static const int64_t start = [] { const char* e = std::getenv("GRU_CLOCK_START_S"); return int64_t((e ? std::atof(e) : 3600.0) * 1e9); }();
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() - base + start;
}
int64_t real_wall() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
std::atomic<int64_t> g_vt{real_steady()};
const int64_t g_vt0 = g_vt.load(), g_wall0 = real_wall();
// The game's clock is the real clock, so what the player sees and what the game believes always agree: an idle wait really waits. The older
// virtual clock (waits skipped by jumping forward) ran ahead of real time and froze or jumped the game's animations; GRU_VIRTUAL_CLOCK=1 brings it back for tests.
const bool g_virtual = std::getenv("GRU_VIRTUAL_CLOCK") != nullptr;
}  // namespace
int64_t Machine::now_ns() {
    if (g_virtual) return g_vt.load();
    const int64_t r = real_steady(); int64_t c = g_vt.load();
    while (r > c && !g_vt.compare_exchange_weak(c, r)) {}
    return std::max(r, c);
}
int64_t Machine::tick_ns(int64_t d) { if (g_virtual) return g_vt.fetch_add(d) + d; return now_ns(); }
void Machine::advance_to(int64_t t) {
    if (g_virtual) { int64_t c = g_vt.load(); while (t > c && !g_vt.compare_exchange_weak(c, t)) {} return; }
    const int64_t d = t - now_ns();
    if (d <= 0) return;
#ifdef _WIN32
    // An ordinary sleep on Windows lasts a whole timer tick (about 15 ms) however short it was asked to be, which stretched every frame that waited even briefly to ~30 ms.
    // A high-resolution timer covers the wait except for its last millisecond, which is spent yielding so the wake-up lands on time.
    thread_local HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    const int64_t slice = std::min<int64_t>(d, 2'000'000), end = now_ns() + slice;
    if (timer && slice > 1'200'000) { LARGE_INTEGER due; due.QuadPart = -((slice - 1'000'000) / 100); if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 20); }
    while (now_ns() < end) std::this_thread::yield();
#else
    std::this_thread::sleep_for(std::chrono::nanoseconds(std::min<int64_t>(d, 2'000'000)));   // sleep in short slices; the scheduler looks again after each
#endif
}
int64_t Machine::wall_ns() { return g_virtual ? g_wall0 + (g_vt.load() - g_vt0) : real_wall(); }

// A C++ exception cannot travel back through the translated code, so one thrown inside a host call would end the process
// with no explanation. Name the call and the error first.
template <class F> static uint64_t run_shim_guarded(F& fn, Machine& m, uint64_t* a, const std::string& n) {
    try { return fn(m, a); }
    catch (const std::exception& e) { std::fprintf(stderr, "[crash] the host call '%s' threw %s: %s\n", n.c_str(), typeid(e).name(), e.what()); }
    catch (...) { std::fprintf(stderr, "[crash] the host call '%s' threw something that is not a std::exception\n", n.c_str()); }
    std::fflush(stderr); std::abort();
}
uint64_t Machine::run_shim(const Shim& fn, uint64_t* a, const std::string& n) { return run_shim_guarded(fn, *this, a, n); }

void Machine::handle_svc(Cpu& c, uint32_t idx) {
    if (idx == 0xFFFF) { halt_ = Halt::Sentinel; c.halt(); return; }
    if (idx == 0xFFFD) { halt_ = Halt::SigReturn; c.halt(); return; }
    if (idx == 0xFFFE) { threads_[cur_].retval = c.reg(0); halt_ = Halt::ThreadExit; c.halt(); return; }
    if (idx >= stub_names_.size()) { halt_ = Halt::Sentinel; c.halt(); return; }
    const std::string& n = stub_names_[idx];
    last_stub_ = idx;
    uint64_t a[8]; for (int i = 0; i < 8; i++) a[i] = c.reg(i);
    auto it = shims_.find(n);
    uint64_t r = 0;
    in_shim_since.store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(), std::memory_order_relaxed); in_shim_thread.store(cur_, std::memory_order_relaxed); in_shim.store(&n, std::memory_order_release);
    struct Leave { std::atomic<const std::string*>& p; ~Leave() { p.store(nullptr, std::memory_order_release); } } leave{in_shim};
    if (g_prof.on) {
        const auto t0 = std::chrono::steady_clock::now();
        if (it != shims_.end()) r = run_shim(it->second, a, n); else unimplemented[n]++;
        const int64_t d = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
        (n.compare(0, 2, "gl") == 0 || n.compare(0, 3, "egl") == 0 ? g_prof.gl_ns : g_prof.other_ns) += d;
        if (g_prof.by_stub.size() <= idx) g_prof.by_stub.resize(stub_names_.size() + 64);
        g_prof.by_stub[idx] += d;
    } else if (it != shims_.end()) r = run_shim(it->second, a, n); else unimplemented[n]++;
    if (trace && ((trace_shims && it != shims_.end()) || (it == shims_.end() && unimplemented[n] == 1))) std::fprintf(stderr, "[shim t%d] %s(0x%llx, 0x%llx, 0x%llx)%s\n", cur_, n.c_str(), (unsigned long long)a[0], (unsigned long long)a[1], (unsigned long long)a[2], it == shims_.end() ? " (unimplemented)" : "");
    c.set_reg(0, r);
}

// The libraries' atomic helpers fall back to load-exclusive / store-exclusive loops when the CPU has no LSE atomics, and the translator makes those very
// slow (a locked monitor and a call out for each one). Guest threads all run on one host thread and are only switched between translated blocks, so a
// plain load, change and store in one straight block is just as atomic. Each helper is rewritten that way; they are found by their shape, not by address.
static int simplify_atomics(std::vector<uint8_t>& image) {
    int done = 0;
    for (size_t at = 0; at + 48 <= image.size(); at += 4) {
        uint32_t w[5]; std::memcpy(w, image.data() + at, sizeof w);
        // adrp x16 / ldrb w16, [x16, #n] / cbz w16, +12 / <the LSE instruction> / ret
        if ((w[0] & 0x9F00001Fu) != 0x90000010u || (w[1] & 0xFFC003FFu) != 0x39400210u || w[2] != 0x34000070u || w[4] != 0xD65F03C0u) continue;
        const uint32_t op = w[3], size = op >> 30, sf = size == 3 ? 0x80000000u : 0;
        const uint32_t kLoad[4] = {0x39400000u, 0x79400000u, 0xB9400000u, 0xF9400000u}, kStore[4] = {0x39000000u, 0x79000000u, 0xB9000000u, 0xF9000000u};
        std::vector<uint32_t> code = {0xAA0003F0u};   // mov x16, x0
        if ((op & 0x3F200C00u) == 0x38200000u && (op & 0x3FFu) == 0x20u && ((op >> 16) & 31) == 0) {   // ldadd/ldclr/ldeor/ldset/swp w0, w0, [x1]
            const uint32_t kind = (op >> 12) & 15;
            code.push_back(kLoad[size] | 0x20u);   // ldr x0, [x1]
            if (kind == 8) code.push_back(kStore[size] | 0x30u);   // swp: str x16, [x1]
            else if (kind <= 3) {
                const uint32_t kOp[4] = {0x0B100011u, 0x0A300011u, 0x4A100011u, 0x2A100011u};   // add, bic, eor, orr  w17, w0, w16
                code.push_back(kOp[kind] | sf); code.push_back(kStore[size] | 0x31u);   // str x17, [x1]
            } else continue;
        } else if ((op & 0x3FA07C00u) == 0x08A07C00u && (op & 0x3FFu) == 0x41u && ((op >> 16) & 31) == 0) {   // cas w0, w1, [x2]
            const uint32_t kCmp[4] = {0x6B30001Fu, 0x6B30201Fu, 0x6B10001Fu, 0xEB10001Fu};   // cmp the old value with the expected one (byte, half, word, all 64 bits)
            code.push_back(kLoad[size] | 0x40u);   // ldr x0, [x2]
            code.push_back(kCmp[size]);
            code.push_back(0x9A800031u);           // csel x17, x1, x0, eq: no branch, so the whole swap stays in one block
            code.push_back(kStore[size] | 0x51u);  // str x17, [x2]
        } else continue;
        code.push_back(0xD65F03C0u);   // ret
        std::memcpy(image.data() + at, code.data(), code.size() * 4);
        done++; at += code.size() * 4 - 4;
    }
    return done;
}

// Unity's LZ4 decompressor, which every asset load goes through, is replaced by a native one. It is found by how it starts (its argument checks):
// mov w8, #-1 / cbz x0 / tbnz w3, #31 / cbz w3 / cbz w2
static int use_native_lz4(std::vector<uint8_t>& image, uint64_t stub) {
    int done = 0;
    for (size_t at = 0; at + 20 <= image.size(); at += 4) {
        uint32_t w[5]; std::memcpy(w, image.data() + at, sizeof w);
        if (w[0] != 0x12800008u || (w[1] & 0xFF00001Fu) != 0xB4000000u || (w[2] & 0xFFF8001Fu) != 0x37F80003u || (w[3] & 0xFF00001Fu) != 0x34000003u || (w[4] & 0xFF00001Fu) != 0x34000002u) continue;
        const uint32_t jump[4] = {0x58000050u, 0xD61F0200u, uint32_t(stub), uint32_t(stub >> 32)};   // ldr x16, #8 ; br x16 ; .quad stub
        std::memcpy(image.data() + at, jump, sizeof jump); done++;
    }
    return done;
}

bool Machine::load_library(const std::string& path, uint64_t base, std::string& err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) { err = "cannot open " + path; return false; }
    std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), {});
    auto img = std::make_unique<ElfImage>();
    std::string name = path.substr(path.find_last_of("/\\") + 1);
    if (!load_elf(file, name, base, *img, err)) return false;
    static const std::set<std::string> kData = {"__sF", "stderr", "environ", "__stack_chk_guard"};
    for (auto& r : img->import_relocs) {
        uint64_t target;
        auto ex = exports_.find(r.symbol);
        if (ex != exports_.end()) target = ex->second;
        else if (kData.count(r.symbol)) target = data_symbol(r.symbol, r.symbol == "__sF" ? 0x400 : 16);
        else target = stub_for(r.symbol);
        if (r.type == 257) target += r.addend;
        std::memcpy(img->memory.data() + r.where, &target, 8);
    }
    const int atomics = simplify_atomics(img->memory);
    std::fprintf(stderr, "[gru] %s: %d atomic helpers simplified\n", name.c_str(), atomics);
    if (name == "libunity.so") {
        add_shim("gru_lz4_decompress", [](Machine& m, const uint64_t* a) -> uint64_t {   // (src, dst, src_size, dst_capacity), like LZ4_decompress_safe
            const int in_size = int(a[2]), capacity = int(a[3]);
            if (in_size <= 0 || capacity < 0) return uint64_t(uint32_t(-1));
            const uint8_t* src = m.mem().ptr(a[0], in_size); uint8_t* dst = m.mem().ptr(a[1], capacity);
            std::vector<uint8_t> in, out;   // only for a buffer that crosses two guest regions
            if (!src) { in.resize(in_size); for (int i = 0; i < in_size; i++) in[i] = m.mem().read<uint8_t>(a[0] + i); src = in.data(); }
            if (!dst) { out.resize(size_t(capacity) + 1); }
            const int n = lz4_block_decompress(src, in_size, dst ? dst : out.data(), capacity);
            if (!dst) for (int i = 0; i < n; i++) m.mem().write<uint8_t>(a[1] + i, out[i]);
            return uint64_t(uint32_t(n)); });
        const int lz4 = use_native_lz4(img->memory, stub_for("gru_lz4_decompress"));
        std::fprintf(stderr, "[gru] %s: %d LZ4 decompressor(s) replaced with the native one\n", name.c_str(), lz4);
    }
    mem_.map(base, img->memory.data(), img->memory.size());
    for (auto& [k, v] : img->exports) exports_[k] = v;
    images_.push_back(std::move(img));
    return true;
}

uint64_t Machine::find_export(const std::string& n) const { auto it = exports_.find(n); return it == exports_.end() ? 0 : it->second; }
const ElfImage* Machine::image(const std::string& n) const { for (auto& i : images_) if (i->name == n) return i.get(); return nullptr; }

uint64_t Machine::alloc(uint64_t size, uint64_t align) {
    heap_top_ = (heap_top_ + align - 1) & ~(align - 1);
    uint64_t a = heap_top_; heap_top_ += size ? size : 1; return a;
}
uint64_t Machine::map_pages(uint64_t hint, uint64_t size, bool fixed) {
    size = (size + 0xFFF) & ~0xFFFull; uint64_t a;
    if (fixed && hint >= kArenaBase && hint + size <= kArenaBase + kArenaSize) { a = hint; arena_free_.remove(a, size); }
    else if ((a = arena_free_.take(size))) { mem_.commit(a, size); std::memset(mem_.ptr(a, size), 0, size); return a; }
    else { a = arena_top_; arena_top_ += size; if (arena_top_ > kArenaBase + kArenaSize) return uint64_t(-1); }
    mem_.commit(a, size); return a;
}
void Machine::unmap_pages(uint64_t at, uint64_t size) {   // the memory stays ours and is given out again by map_pages
    size = (size + 0xFFF) & ~0xFFFull; if (!(at & 0xFFF) && at >= kArenaBase && at + size <= arena_top_) arena_free_.add(at, size);
}
uint64_t Machine::more_heap(uint64_t size) {
    if (heap_top_ + size + 16 <= kHeapBase + kHeapSize) return alloc(size, 16);
    const uint64_t a = map_pages(0, size, false); return a == uint64_t(-1) ? 0 : a;   // the first area is full: carry on in the big one
}
void Machine::print_memory() {
    std::fprintf(stderr, "[mem] the game's heap: %llu MB in use, %llu MB taken so far; mapped: %llu MB, of which %llu MB given back\n", (unsigned long long)(heap_.used() >> 20), (unsigned long long)(heap_.taken() >> 20),
        (unsigned long long)((arena_top_ - kArenaBase) >> 20), (unsigned long long)(arena_free_.total() >> 20));
}
uint64_t Machine::alloc_cstr(const std::string& s) { uint64_t a = alloc(s.size() + 1); std::memcpy(mem_.ptr(a, s.size() + 1), s.c_str(), s.size() + 1); return a; }
void Machine::set_errno(int e) { if (!errno_addr) errno_addr = alloc(8); mem_.write<uint32_t>(errno_addr, uint32_t(e)); }

std::string Machine::cstr(uint64_t addr, size_t max) const {
    std::string s; for (size_t i = 0; i < max; i++) { char c = mem_.read<char>(addr + i); if (!c) break; s += c; } return s;
}

void Machine::dump_nested(Cpu& c) {   // the watchdog's report while the game is inside a callback that the host started (the main loop never sees these)
    CpuState st = c.save();
    auto where = [&](uint64_t pc) { for (auto& im : images_) if (pc >= im->base && pc < im->base + im->memory.size()) { char b[96]; std::snprintf(b, sizeof b, "%s+0x%llx", im->name.c_str(), (unsigned long long)(pc - im->base)); return std::string(b); } return std::string("?"); };
    std::fprintf(stderr, "[gru] %s (depth %d): thread %d pc=0x%llx (%s) lr=0x%llx (%s) sp=0x%llx\n[gru]   stack (code addresses found above sp):", dump_nested_label_ ? dump_nested_label_ : "watchdog (inside a host-started callback", depth_, cur_, (unsigned long long)st.pc, where(st.pc).c_str(), (unsigned long long)st.x[30], where(st.x[30]).c_str(), (unsigned long long)st.sp);
    int n = 0; for (uint64_t q = st.sp; q < st.sp + 0x3000 && n < 40; q += 8) { if (!mem_.ptr(q, 8)) break; uint64_t v = mem_.read<uint64_t>(q); if ((v >= 0x10000000 && v < 0x1A000000) || (v >= 0x20000000 && v < 0x22000000)) { std::fprintf(stderr, " %s", where(v).c_str()); n++; } }
    std::fprintf(stderr, "\n");
}

void Machine::print_stack(const char* why) { dump_nested_label_ = why; dump_nested(*cur_cpu_); }

void Machine::print_threads_unsafe() {   // from the watchdog thread when a hang report finds nobody answering: what the scheduler believes (the state of the running thread is the one saved at its last switch, so it is old)
    auto where = [&](uint64_t pc) { for (auto& im : images_) if (pc >= im->base && pc < im->base + im->memory.size()) { char b[96]; std::snprintf(b, sizeof b, "%s+0x%llx", im->name.c_str(), (unsigned long long)(pc - im->base)); return std::string(b); } return std::string("?"); };
    std::fprintf(stderr, "[gru] hang report: running thread %d, depth %d, halt %d\n", cur_, depth_, int(halt_));
    int idle_shown = 0;
    for (auto& t : threads_) {
        if (t.id != 0 && t.state == GThread::Blocked && t.wake_ns < 0 && t.key == 0x478536cc && ++idle_shown > 2) continue;   // the pool of identical idle workers
        std::fprintf(stderr, "[gru]   thread %d state=%d key=0x%llx word=%08x wake_ns=%lld pc=%s lr=%s\n", t.id, int(t.state), (unsigned long long)t.key, mem_.read<uint32_t>(t.key), (long long)t.wake_ns, where(t.st.pc).c_str(), where(t.st.x[30]).c_str());
    }
    auto& t0 = threads_[0];   // a blocked thread's state is exact: where is the main thread waiting?
    std::string bt = "[gru]   thread 0 stack:"; char b[40]; int n = 0;
    for (uint64_t q = t0.st.sp; q < t0.st.sp + 0x6000 && n < 80; q += 8) { if (!mem_.ptr(q, 8)) break; uint64_t v = mem_.read<uint64_t>(q);
        if ((v >= 0x10000000 && v < 0x1A000000) || (v >= 0x20000000 && v < 0x22000000)) { std::snprintf(b, sizeof b, " %s", where(v).c_str()); bt += b; n++; } }
    std::fprintf(stderr, "%s\n", bt.c_str());
}

void Machine::invalidate_code(uint64_t addr, uint64_t size) { for (auto& c : cpus_) if (c) c->invalidate(addr, size); }

uint64_t Machine::nested_call(uint64_t fn, std::initializer_list<uint64_t> args) {
    Cpu* outer = cur_cpu_; uint64_t sp = outer->save().sp; Halt saved = halt_;
    Cpu& c = cpu_at(++depth_); cur_cpu_ = &c;
    CpuState st; st.tls = outer->save().tls; st.pc = fn; st.sp = (sp - 0x400) & ~15ull; st.x[30] = kSentinel;
    int i = 0; for (auto v : args) st.x[i++] = v;
    c.restore(st); halt_ = Halt::None;
    do { c.run(); if (halt_ == Halt::None && dump_request.exchange(false)) dump_nested(c); } while (halt_ == Halt::None);   // a stop requested from outside (watchdog, profiler) is not the end of this call; a dump request is answered here too
    uint64_t r = c.reg(0); --depth_; cur_cpu_ = outer; halt_ = saved; return r;
}

uint64_t Machine::call(uint64_t fn, std::initializer_list<uint64_t> args) {
    Cpu& c = *cur_cpu_; cur_ = 0; threads_[0].state = GThread::Runnable;
    CpuState st; st.tls = threads_[0].tls; st.pc = fn; st.sp = kStackTop - 0x100; st.x[30] = kSentinel;
    int i = 0; for (auto v : args) st.x[i++] = v;
    c.restore(st);
    for (;;) {
        const uint64_t from_pc = c.pc();
        halt_ = Halt::None; c.run();
        if (!null_reported_) {
            const uint64_t at = c.pc(); ran_[ran_n_++ % 24] = {cur_, int(halt_), from_pc, at, c.reg(30), c.sp()};
            if (at < 0x1000 && halt_ != Halt::Sentinel) report_null_pc();
        }
        if ((sample_request.exchange(false) || sample_print.load()) && halt_ == Halt::None) {   // development aid: where does the game spend its time
            static std::map<std::tuple<int, std::string, std::string>, int> counts; static int total = 0;
            auto where2 = [&](uint64_t pc) { for (auto& im : images_) if (pc >= im->base && pc < im->base + im->memory.size()) { char b[96]; std::snprintf(b, sizeof b, "%s+0x%llx", im->name.c_str(), (unsigned long long)(pc - im->base)); return std::string(b); } return std::string("?"); };
            CpuState st = c.save();
            if (sample_print.exchange(false)) {
                std::vector<std::pair<int, std::tuple<int, std::string, std::string>>> v; for (auto& [k, n] : counts) v.push_back({n, k}); std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; });
                std::fprintf(stderr, "[gru] profile: %d samples\n", total);
                for (size_t i = 0; i < v.size() && i < 14; i++) std::fprintf(stderr, "[gru]   %5d  thread %d  pc %s  lr %s\n", v[i].first, std::get<0>(v[i].second), std::get<1>(v[i].second).c_str(), std::get<2>(v[i].second).c_str());
                counts.clear(); total = 0;
            } else { counts[{cur_, where2(st.pc), where2(st.x[30])}]++; total++; }
            threads_[cur_].st = st; halt_ = Halt::Switch; }
        if (preempt_request.exchange(false) && halt_ == Halt::None && depth_ == 0) { threads_[cur_].st = c.save(); halt_ = Halt::Switch; }   // time slice over
        if (dump_request.exchange(false) && halt_ == Halt::None) {
            CpuState st = c.save(); auto where = [&](uint64_t pc) { for (auto& im : images_) if (pc >= im->base && pc < im->base + im->memory.size()) { char b[96]; std::snprintf(b, sizeof b, "%s+0x%llx", im->name.c_str(), (unsigned long long)(pc - im->base)); return std::string(b); } return std::string("?"); };
            std::fprintf(stderr, "[gru] watchdog: thread %d pc=0x%llx (%s) lr=0x%llx (%s) sp=0x%llx\n", cur_, (unsigned long long)st.pc, where(st.pc).c_str(), (unsigned long long)st.x[30], where(st.x[30]).c_str(), (unsigned long long)st.sp);
            {   // what is the running thread executing? (a thread that stays at one address is the usual sign of a jump into data)
                auto kind = [&](uint64_t a) -> std::string { if (a >= kStubBase && a < kStubBase + 0x1000000) return "stub"; if (a >= kArenaBase && a < kArenaBase + kArenaSize) return mem_.ptr(a, 4) ? "arena (mapped)" : "arena (nothing mapped)"; return mem_.ptr(a, 4) ? "mapped" : "unmapped"; };
                std::fprintf(stderr, "[gru]   running thread %d: pc is in %s; words at pc:", cur_, kind(st.pc).c_str());
                for (int w = -2; w < 6; w++) { uint64_t a = st.pc + 4 * int64_t(w); if (st.pc < 0x1000 || a > (1ull << 47)) std::fprintf(stderr, " --------"); else std::fprintf(stderr, " %08x", mem_.read<uint32_t>(a)); }
                std::fprintf(stderr, "\n[gru]   x0-x30:");
                for (int r = 0; r < 31; r++) std::fprintf(stderr, "%s%llx", r % 8 == 0 ? "\n[gru]    " : " ", (unsigned long long)st.x[r]);
                std::fprintf(stderr, "\n[gru]   stack (code addresses found above sp):");
                { char b[40]; int n = 0; for (uint64_t q = st.sp; q < st.sp + 0x3000 && n < 40; q += 8) { if (!mem_.ptr(q, 8)) break; uint64_t v = mem_.read<uint64_t>(q);
                    if ((v >= 0x10000000 && v < 0x1A000000) || (v >= 0x20000000 && v < 0x22000000)) { std::snprintf(b, sizeof b, " %s", where(v).c_str()); std::fputs(b, stderr); n++; } } }
                std::fprintf(stderr, "\n"); }
            for (auto& t : threads_) std::fprintf(stderr, "[gru]   thread %d state=%d key=0x%llx pc=0x%llx (%s) lr=0x%llx (%s)\n", t.id, int(t.state), (unsigned long long)t.key, (unsigned long long)t.st.pc, where(t.st.pc).c_str(), (unsigned long long)t.st.x[30], where(t.st.x[30]).c_str());
            threads_[cur_].st = st; halt_ = Halt::Switch; }
        if (halt_ == Halt::Sentinel && cur_ == 0) { if (fatal_) { fatal_ = false; std::fprintf(stderr, "[gru] guest call aborted\n"); } return c.reg(0); }
        if (halt_ == Halt::Sentinel) return 0;   // stray halt (abort etc.)
        // A halt with no reason set is a time-slice or watchdog request that arrived after the flag for it had already been handled. The thread's place
        // must still be saved before switching away, or it later resumes from where it was last switched out, on a stack that has been reused since.
        if (halt_ == Halt::Switch || halt_ == Halt::None) threads_[cur_].st = c.save();
        if (halt_ == Halt::SigReturn) signal_return();
        if (halt_ == Halt::ThreadExit) { if (trace) std::fprintf(stderr, "[gru] thread %d exited\n", cur_); threads_[cur_].state = GThread::Done; if (cur_ != 0) spare_stacks_.push_back(threads_[cur_].stack_base); wake(0x7000000000000000ull + cur_, 1 << 30); }
        if (!schedule_next()) {
            std::fprintf(stderr, "[gru] deadlock: all guest threads blocked\n");
            for (auto& t : threads_) std::fprintf(stderr, "[gru]   thread %d state=%d key=0x%llx pc=0x%llx lr=0x%llx\n", t.id, int(t.state), (unsigned long long)t.key, (unsigned long long)t.st.pc, (unsigned long long)t.st.x[30]);
            return 0; }
    }
}

void Machine::report_null_pc() {
    null_reported_ = true;
    auto where = [&](uint64_t pc) { for (auto& im : images_) if (pc >= im->base && pc < im->base + im->memory.size()) { char b[96]; std::snprintf(b, sizeof b, "%s+0x%llx", im->name.c_str(), (unsigned long long)(pc - im->base)); return std::string(b); } char b[24]; std::snprintf(b, sizeof b, "0x%llx", (unsigned long long)pc); return std::string(b); };
    std::fprintf(stderr, "[gru] guest thread %d is at address 0 (nothing can run there). Last host call: %s. What ran last, oldest first:\n", cur_, last_stub_ < stub_names_.size() ? stub_names_[last_stub_].c_str() : "?");
    for (unsigned k = 0; k < 24; k++) { const Ran& r = ran_[(ran_n_ + k) % 24]; if (r.sp) std::fprintf(stderr, "[gru]   thread %d from %s to %s lr %s sp 0x%llx halt %d\n", r.thread, where(r.from_pc).c_str(), where(r.pc).c_str(), where(r.lr).c_str(), (unsigned long long)r.sp, r.halt); }
    std::fflush(stderr);
}

bool Machine::schedule_next() {
    for (;;) {
        int64_t now = now_ns(), earliest = -1; int n = int(threads_.size());
        for (auto& t : threads_) if (t.state == GThread::Blocked && t.wake_ns >= 0) {
            if (now >= t.wake_ns) { t.state = GThread::Runnable; t.st.x[0] = 110; if (t.errno_style) { t.st.x[0] = uint64_t(-1); if (errno_addr) mem_.write<uint32_t>(errno_addr, 110); } t.errno_style = false; t.wake_ns = -1; if (t.is_cond && cond_timeout_hook) cond_timeout_hook(t); }
            else if (earliest < 0 || t.wake_ns < earliest) earliest = t.wake_ns;
        }
        for (int k = 1; k <= n; k++) {
            int id = (cur_ + k) % n;
            if (threads_[id].state == GThread::Runnable) { cur_ = id; cur_cpu_->restore(threads_[id].st); return true; }
        }
        static int64_t last_report = 0; if ((trace && now - last_report > 10'000'000'000ll) || (report_idle && (earliest < 0 || earliest - now > 800'000'000ll) && now - last_report > 3'000'000'000ll)) { last_report = now;
            if (const char* d = std::getenv("GRU_DUMP")) { std::string spec = d; size_t i = 0; while (i < spec.size()) { size_t j = spec.find(',', i); if (j == std::string::npos) j = spec.size(); uint64_t a = std::strtoull(spec.substr(i, j - i).c_str(), nullptr, 16);
                std::fprintf(stderr, "[gru] mem 0x%llx:", (unsigned long long)a); for (int w = 0; w < 48; w++) { if (w % 8 == 0) std::fprintf(stderr, "\n   +%03x:", w * 4); std::fprintf(stderr, " %08x", mem_.read<uint32_t>(a + w * 4)); } std::fprintf(stderr, "\n"); i = j + 1; } }
            std::fprintf(stderr, "[gru] all guest threads are waiting: (counter@0x214240d8=%llu, thread0 x19=%llu)\n", (unsigned long long)mem_.read<uint64_t>(0x214240d8), (unsigned long long)threads_[0].st.x[19]);
            for (auto& t : threads_) { std::fprintf(stderr, "[gru]   thread %d state=%d key=0x%llx wake_in=%lldms pc=0x%llx lr=0x%llx\n", t.id, int(t.state), (unsigned long long)t.key, t.wake_ns < 0 ? -1ll : (long long)((t.wake_ns - now) / 1000000), (unsigned long long)t.st.pc, (unsigned long long)t.st.x[30]);
            if (t.id <= 2 || t.id >= 20) { std::string bt = "[gru]      stack:"; char b[40]; int n = 0;   // conservative backtrace: code addresses found on the stack
                for (uint64_t p = t.st.sp; p < t.st.sp + 0x3000 && n < (t.id == 0 ? 150 : 16); p += 8) { if (!mem_.ptr(p, 8)) break; uint64_t v = mem_.read<uint64_t>(p);
                    if ((v >= 0x10000000 && v < 0x1A000000) || (v >= 0x20000000 && v < 0x22000000)) { std::snprintf(b, sizeof b, " 0x%llx", (unsigned long long)v); bt += b; n++; } }
                std::fprintf(stderr, "%s\n", bt.c_str()); } } }
        if (idle_hook) { int64_t w = idle_hook(); if (w == 0) continue; if (w > 0 && (earliest < 0 || now + w < earliest)) earliest = now + w; }
        if (earliest < 0) return false;
        advance_to(earliest);   // nothing can run until then, so skip the wait
    }
}

int Machine::create_thread(uint64_t start, uint64_t arg) {
    GThread t; t.id = int(threads_.size()); uint64_t stack = 0, tls;
    if (!spare_stacks_.empty()) { stack = spare_stacks_.back(); spare_stacks_.pop_back(); tls = stack + 0x100000; std::memset(mem_.ptr(tls, 0x1000), 0, 0x1000); } else { stack = alloc(0x101000, 16); tls = stack + 0x100000; }
    t.tls = tls; t.st.tls = tls; t.stack_base = stack; t.stack_size = 0x100000; t.st.pc = start; t.st.sp = (stack + 0x100000 - 0x100) & ~15ull; t.st.x[0] = arg; t.st.x[30] = kSentinel + 8;
    if (trace) std::fprintf(stderr, "[gru] create thread %d start=0x%llx arg=0x%llx\n", t.id, (unsigned long long)start, (unsigned long long)arg);
    threads_.push_back(t); return t.id;
}
void Machine::block_current(uint64_t key, int64_t timeout_ns, uint64_t mutex, bool is_cond) {
    auto& t = threads_[cur_]; t.state = GThread::Blocked; t.key = key; t.mutex = mutex; t.is_cond = is_cond;
    t.wake_ns = timeout_ns >= 0 ? now_ns() + timeout_ns : -1; halt_ = Halt::Switch; cur_cpu_->halt();
}
int Machine::wake(uint64_t key, int max, uint64_t result) {
    int n = 0;
    for (auto& t : threads_) if (n < max && t.state == GThread::Blocked && t.key == key) {
        t.state = GThread::Runnable; t.wake_ns = -1; t.errno_style = false; if (t.id != cur_) t.st.x[0] = result; n++; }
    return n;
}
int Machine::requeue(uint64_t from, uint64_t to, int max) {
    int n = 0;
    for (auto& t : threads_) if (n < max && t.state == GThread::Blocked && t.key == from) { t.key = to; n++; }
    return n;
}
int Machine::create_parked_thread() {
    int id = create_thread(0, 0); auto& t = threads_[id]; t.state = GThread::Blocked; t.key = ~0ull; t.wake_ns = -1; return id;
}
uint64_t Machine::call_on_thread(int tid, uint64_t fn, std::initializer_list<uint64_t> args, bool on_saved_stack) {
    int saved_cur = cur_; Halt saved_halt = halt_; Cpu* outer = cur_cpu_; auto& t = threads_[tid];
    cur_ = tid; Cpu& c = cpu_at(++depth_); cur_cpu_ = &c;
    CpuState st; st.tls = t.tls; st.pc = fn; st.sp = (t.stack_base + t.stack_size - 0x100) & ~15ull; if (on_saved_stack) st.sp = (t.st.sp - 0x800) & ~15ull; st.x[30] = kSentinel;
    int i = 0; for (auto v : args) st.x[i++] = v;
    CpuState keep = t.st; c.restore(st); halt_ = Halt::None; do { c.run(); if (halt_ == Halt::None && dump_request.exchange(false)) dump_nested(c); } while (halt_ == Halt::None);   /* a stop from outside is not the end of this call */ t.st = keep; uint64_t r = c.reg(0);
    if (halt_ == Halt::Switch || halt_ == Halt::ThreadExit) std::fprintf(stderr, "[gru] a host-driven callback tried to block or exit\n");
    --depth_; cur_cpu_ = outer; halt_ = saved_halt; cur_ = saved_cur; if (!on_saved_stack) { t.state = GThread::Blocked; t.key = ~0ull; } return r;
}
void Machine::deliver_signal(int tid, int sig, bool saved) {
    auto h = sig_handlers.find(sig); if (h == sig_handlers.end() || tid < 0 || tid >= int(threads_.size())) return;
    auto& t = threads_[tid]; if (t.state == GThread::Done) return;
    uint64_t bit = 1ull << (sig - 1);
    if (t.blocked & bit) { t.pending.push_back(sig); return; }
    uint64_t during = t.blocked | bit | (sig_masks.count(sig) ? sig_masks[sig] : 0);
    if (tid == cur_ && !saved) { uint64_t old = t.blocked; t.blocked = during; nested_call(h->second, {uint64_t(sig), 0, 0}); threads_[tid].blocked = old; drain_signals(tid); return; }
    t.sigframes.push_back({t.st, int(t.state), t.key, t.mutex, t.wake_ns, t.is_cond, t.errno_style, t.in_sigsuspend, t.blocked});
    t.st.sp = (t.st.sp - 0x400) & ~15ull; t.st.pc = h->second; t.st.x[0] = uint64_t(sig); t.st.x[1] = 0; t.st.x[2] = 0; t.st.x[30] = kSentinel + 16;
    t.state = GThread::Runnable; t.wake_ns = -1; t.in_sigsuspend = false; t.blocked = during;
}
void Machine::drain_signals(int tid, bool saved) {
    auto& t = threads_[tid];
    for (size_t i = 0; i < t.pending.size();) {
        int sig = t.pending[i]; if (t.blocked & (1ull << (sig - 1))) { i++; continue; }
        t.pending.erase(t.pending.begin() + i); deliver_signal(tid, sig, saved); i = 0;
    }
}
void Machine::signal_return() {
    auto& t = threads_[cur_]; if (t.sigframes.empty()) return;
    auto f = t.sigframes.back(); t.sigframes.pop_back();
    t.st = f.st; t.state = decltype(t.state)(f.state); t.key = f.key; t.mutex = f.mutex; t.wake_ns = f.wake_ns; t.is_cond = f.is_cond; t.errno_style = f.errno_style; t.blocked = f.blocked;
    if (f.in_sigsuspend) { t.state = GThread::Runnable; t.st.x[0] = uint64_t(-1); t.wake_ns = -1; t.blocked = t.saved_mask; }
    // signals that were held while the handler ran are delivered next
    if (!t.pending.empty()) drain_signals(cur_, true);
}
void Machine::fatal() { halt_ = Halt::Sentinel; cur_cpu_->halt(); fatal_ = true; }
void Machine::yield_current() { threads_[cur_].state = GThread::Runnable; halt_ = Halt::Switch; cur_cpu_->halt(); }
void Machine::exit_current(uint64_t rv) { threads_[cur_].retval = rv; halt_ = Halt::ThreadExit; cur_cpu_->halt(); }
void Machine::join_wait(int id) { block_current(0x7000000000000000ull + id); }

}  // namespace gru
