#pragma once
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <cstdint>
#include <atomic>
#include <thread>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#include "gru/cpu.h"
#include "gru/elf_loader.h"
#include "gru/guest_heap.h"
#include "gru/guest_memory.h"

namespace gru {
inline std::set<int>& sysinfo_fds() { static std::set<int> s; return s; }   // host fds open on the fake /proc and /sys files (traced in the log)


// Guest address map (mirrors the prototype).
constexpr uint64_t kStubBase = 0x08000000, kDataBase = 0x09000000, kSentinel = 0x0A000000, kTlsBase = 0x0B000000;
constexpr uint64_t kArenaBase = 0x100000000ull, kArenaSize = 0x1F00000000ull;   // sparse region for guest mmap
constexpr uint64_t kHeapBase = 0x40000000, kHeapSize = 0x30000000, kStackTop = 0x7F000000, kStackSize = 0x800000;

class Machine {
public:
    using Shim = std::function<uint64_t(Machine&, const uint64_t* args)>;   // args = x0..x7
    Machine();
    ~Machine();
    static inline Machine* current = nullptr;   // the one running game (for crash logs)

    bool load_library(const std::string& path, uint64_t base, std::string& error);
    uint64_t call(uint64_t fn, std::initializer_list<uint64_t> args = {});         // top level: runs the scheduler until fn returns
    uint64_t nested_call(uint64_t fn, std::initializer_list<uint64_t> args = {});  // from inside a shim (qsort comparators etc.); cannot block
    uint64_t find_export(const std::string& name) const;
    const ElfImage* image(const std::string& name) const;
    std::vector<const ElfImage*> all_images() const { std::vector<const ElfImage*> v; for (auto& i : images_) v.push_back(i.get()); return v; }

    // guest memory helpers
    uint64_t alloc(uint64_t size, uint64_t align = 16);
    GuestHeap& heap() { return heap_; }   // what the game's own malloc and free use; alloc() above is for memory that is never given back
    uint64_t map_pages(uint64_t hint, uint64_t size, bool fixed);   // guest mmap from the sparse arena
    void unmap_pages(uint64_t at, uint64_t size);
    void print_memory();   // how much the game uses, for the log
    uint64_t reserve_range(uint64_t size) { size = (size + 0xFFF) & ~0xFFFull; uint64_t a = arena_top_; if (a + size > kArenaBase + kArenaSize) return 0; arena_top_ += size; return a; }   // guest addresses with no memory behind them yet (mapped Vulkan memory is shown there)
    uint64_t alloc_cstr(const std::string& s);
    std::string cstr(uint64_t addr, size_t max = 1 << 26) const;   // the game passes texts of many kilobytes: a low limit cuts them short
    GuestMemory& mem() { return mem_; }
    Cpu& cpu() { return *cur_cpu_; }

    // ---- cooperative guest threads (one host thread; switches happen only at blocking calls)
    struct GThread {
        int id = 0; CpuState st; enum { Runnable, Blocked, Done } state = Runnable;
        uint64_t key = 0, retval = 0, tls = 0, stack_base = 0, stack_size = 0; int64_t wake_ns = -1; uint64_t mutex = 0; bool is_cond = false; bool errno_style = false, in_sigsuspend = false; uint64_t blocked = 0, saved_mask = 0; std::vector<int> pending;   // signal mask and signals waiting for it to open   // errno_style: a timeout returns -1 with errno=ETIMEDOUT instead of the code
        struct Frame { CpuState st; int state; uint64_t key, mutex; int64_t wake_ns; bool is_cond, errno_style, in_sigsuspend; uint64_t blocked; };
        std::vector<Frame> sigframes;   // saved contexts while signal handlers run on this thread
    };
    std::map<int, uint64_t> sig_handlers, sig_masks;   // signal number -> guest handler / sa_mask while it runs
    void drain_signals(int tid, bool saved = false);   // deliver pending signals the thread's mask no longer blocks
    void deliver_signal(int tid, int sig, bool saved = false);   // saved: the thread's context is in GThread::st even if it is the current one
    void signal_return();
    // Guest threads share one host thread and a thread that spins waiting for another would never let it run, so every 20 ms the running thread is
    // stopped and the next runnable one gets its turn (the real system does this with its scheduler). GRU_NO_PREEMPT=1 turns it off.
    std::atomic<bool> preempt_request{false}; std::atomic<bool> preempt_stop{false}; std::thread preempt_thread;
    void start_preemption();
    std::atomic<bool> dump_request{false};   // set from a watchdog thread: print where each guest thread is, then carry on
    void request_dump() { dump_request = true; cur_cpu_->halt(); }
    void dump_nested(Cpu& c); void print_stack(const char* why); void print_threads_unsafe(); const char* dump_nested_label_ = nullptr;
    void invalidate_code(uint64_t addr, uint64_t size);   // the game's code was rewritten in memory: every CPU drops what it translated
    bool report_idle = false;   // GRU_PROFILE: say what every guest thread is waiting for when nothing can run for a while
    std::atomic<bool> sample_request{false}, sample_print{false};   // GRU_PROFILE: a watchdog thread asks for a sample of the running thread, and now and then for the table
    void request_sample() { sample_request = true; cur_cpu_->halt(); }
    void request_sample_print() { sample_print = true; cur_cpu_->halt(); }
    std::atomic<const std::string*> in_shim{nullptr}; std::atomic<int64_t> in_shim_since{0}; std::atomic<int> in_shim_thread{0};   // the host call the game is inside right now (GRU_PROFILE reports long ones)
    // Runs when no guest thread can run. Returns -1 when there is nothing to do, 0 after doing work, else ns until the next work item.
    std::function<int64_t()> idle_hook;
    std::function<void()> quit_hook;   // the guest tried to end its own process (kill, exit): the host closes the window instead
    int create_parked_thread();                                                              // a thread that is never scheduled; used to run host-driven callbacks
    uint64_t call_on_thread(int tid, uint64_t fn, std::initializer_list<uint64_t> args, bool on_saved_stack = false);   // on_saved_stack: run below the thread's own (blocked) stack pointer   // run a guest function to completion on that thread's stack
    uint64_t errno_addr = 0;
    int create_thread(uint64_t start, uint64_t arg);
    int cur_tid() const { return cur_; }
    GThread* thread(int id) { return id >= 0 && id < int(threads_.size()) ? &threads_[id] : nullptr; }
    void block_current(uint64_t key, int64_t timeout_ns = -1, uint64_t mutex = 0, bool is_cond = false);
    int requeue(uint64_t from, uint64_t to, int max);            // moves up to `max` waiters from one wait address to another, returns how many
    int wake(uint64_t key, int max, uint64_t result = 0);        // wakes up to `max` waiters, returns how many
    void fatal();   // stop the current top-level call (abort, bad memory access)
    void yield_current();
    void exit_current(uint64_t retval);
    void join_wait(int id);
    // Guest time is virtual: it advances only when every guest thread is waiting (the clock jumps to the next timeout) and by a few microseconds per clock read.
    // That makes frame times a steady 16.7 ms however slowly the CPU emulation runs, and it makes sleeps instant.
    static int64_t now_ns();                 // current virtual monotonic time
    static int64_t tick_ns(int64_t d = 2000);  // advance by d and return the new time (used by guest clock reads)
    static void advance_to(int64_t t);        // jump the virtual clock forward
    static int64_t wall_ns();                // virtual wall-clock time since the Unix epoch
    std::function<void(GThread&)> cond_timeout_hook;   // set by the sync shims: timed-out cond waiters must retake their mutex

    uint64_t run_shim(const Shim& fn, uint64_t* a, const std::string& n);
    void add_shim(const std::string& name, Shim fn) { shims_[name] = std::move(fn); }
    std::vector<std::string> shim_names() const { std::vector<std::string> v; v.reserve(shims_.size()); for (auto& kv : shims_) v.push_back(kv.first); return v; }
    Shim shim(const std::string& name) const { auto it = shims_.find(name); return it == shims_.end() ? Shim{} : it->second; }   // the current implementation, for wrapping
    std::map<std::string, int> unimplemented;   // import name -> times called
    bool trace = false;
    bool fatal_ = false; void report_null_pc();
    // What ran last, for the report when a guest thread ends up at address 0 (the game then stops drawing without any other message).
    struct Ran { int thread, halt; uint64_t from_pc, pc, lr, sp; }; Ran ran_[24] = {}; unsigned ran_n_ = 0; uint32_t last_stub_ = 0; bool null_reported_ = false;
    bool trace_shims = false;   // GRU_TRACE=2: log every shim call
    std::string apk_path;   // host path of the player's APK; appears to the engine as /data/app/base.apk
    std::string host_path(std::string p) const {
        const std::string pre = "/data/Data";
        if (p == "/data/app/base.apk" && !apk_path.empty()) return apk_path;
        if (p.compare(0, pre.size(), pre) == 0) return data_dir + p.substr(pre.size());
        const std::string upre = "/data/user/0";
        if (!user_dir.empty() && p.compare(0, upre.size(), upre) == 0) {
            std::string rest = p.substr(upre.size());   // "/<package>/files/..." or "/cache/...": the package folder is dropped, saves live directly in the saves folder
            if (rest.compare(0, 5, "/com.") == 0) { size_t q = rest.find('/', 1); rest = q == std::string::npos ? std::string() : rest.substr(q); }
            if (!cache_dir.empty() && rest.compare(0, 6, "/cache") == 0 && (rest.size() == 6 || rest[6] == '/')) return cache_dir + rest.substr(6);
            if (!cache_dir.empty()) for (const char* regen : {"/files/il2cpp", "/files/MeshCache"}) {   // rebuilt by the engine on demand: a cache, not a save
                if (rest.compare(0, strlen(regen), regen) == 0) return cache_dir + rest.substr(6); }
            return user_dir + rest; }
        if (!sysinfo_dir.empty() && (p == "/proc/cpuinfo" || p == "/proc/meminfo" || p.compare(0, 24, "/sys/devices/system/cpu/") == 0)) {
            std::string r = sysinfo_dir + p; static std::set<std::string> seen;
            if (seen.insert(p).second && seen.size() < 40) std::fprintf(stderr, "[sysinfo] %s -> %s (%s)\n", p.c_str(), r.c_str(), std::filesystem::exists(r) ? "found" : "MISSING");
            return r; }
        if (p == "/etc/localtime" || p.compare(0, 20, "/usr/share/zoneinfo/") == 0) return data_dir + "/no-such-file";   // phones have none: the game then asks localtime, which knows the computer's time zone
        return p;
    }
    std::string sysinfo_dir;   // when set, /proc/cpuinfo, /proc/meminfo and the cpu entries in /sys are read from here (Windows has none)
    std::string data_dir;   // host directory that /data/Data maps to (the engine's own data, extracted from the APK)
    std::string cache_dir;   // host directory for caches the player makes itself and for the game's own cache folder
    std::string user_dir;   // host directory that /data/user/0 maps to (saves, caches, preferences: everything the player creates)
    void set_errno(int e);  // sets the guest's errno

    uint64_t stub_for(const std::string& name);   // guest address of an import stub for `name`
private:
    uint64_t data_symbol(const std::string& name, uint64_t size);
    void handle_svc(Cpu& c, uint32_t idx);
    Cpu& cpu_at(int depth);
    bool schedule_next();   // picks the next runnable thread into cpu_; false on deadlock

    GuestMemory mem_;
    std::vector<std::unique_ptr<Cpu>> cpus_; Cpu* cur_cpu_ = nullptr; int depth_ = 0;
    std::vector<GThread> threads_; int cur_ = 0;
    enum class Halt { None, Sentinel, ThreadExit, Switch, SigReturn } halt_ = Halt::None;
    std::vector<uint8_t> stub_mem_, data_mem_, sentinel_mem_, tls_mem_, heap_mem_, stack_mem_;
    std::vector<std::unique_ptr<ElfImage>> images_;
    std::map<std::string, uint64_t> exports_;
    std::unordered_map<std::string, uint32_t> stub_index_;
    std::vector<std::string> stub_names_;
public:
    const std::string& stub_name(size_t i) const { static const std::string none; return i < stub_names_.size() ? stub_names_[i] : none; }
private:
    std::unordered_map<std::string, uint64_t> data_syms_;
    std::unordered_map<std::string, Shim> shims_;
    uint64_t arena_top_ = kArenaBase; FreeRanges arena_free_; std::vector<uint64_t> spare_stacks_;
    GuestHeap heap_{mem_, [this](uint64_t size) { return more_heap(size); }}; uint64_t more_heap(uint64_t size);
    uint64_t heap_top_ = kHeapBase, data_top_ = kDataBase;
    uint64_t last_ret_ = 0;
    friend void install_libc_shims(Machine&);
};

void install_libc_shims(Machine&);
void install_file_shims(Machine&);
void install_thread_shims(Machine&);
void install_printf_shims(Machine&);
void install_misc_shims(Machine&);
void install_zlib_shims(Machine&);
void install_fs_shims(Machine&);
void install_signal_shims(Machine&);
void install_libm_shims(Machine&);
void install_sys_shims(Machine&);

}  // namespace gru
