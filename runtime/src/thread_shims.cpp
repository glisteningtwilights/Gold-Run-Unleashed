// pthread / futex / semaphore / sleep stand-ins on top of the cooperative scheduler in Machine.
#include "gru/machine.h"
#include <algorithm>
#include <chrono>
#include <map>
#include <vector>
#include <cerrno>

namespace gru {
namespace {
struct MutexState { int owner = -1, count = 0; };
std::map<uint64_t, MutexState> g_mutex;
std::map<uint64_t, int64_t> g_sem;
std::map<uint64_t, uint64_t> g_tls_values;
uint32_t g_next_key = 1;

// Gives the mutex to the first waiter if there is one, otherwise frees it.
void mutex_release(Machine& m, uint64_t addr) {
    auto& ms = g_mutex[addr];
    if (--ms.count > 0) return;
    for (auto& t : [&]() -> std::vector<Machine::GThread*> { std::vector<Machine::GThread*> v; for (int i = 0; m.thread(i); i++) v.push_back(m.thread(i)); return v; }())
        if (t->state == Machine::GThread::Blocked && t->key == addr && !t->is_cond) {
            ms.owner = t->id; ms.count = 1; t->state = Machine::GThread::Runnable; t->wake_ns = -1; t->st.x[0] = 0; return; }
    ms.owner = -1; ms.count = 0;
}
// Tries to take the mutex for thread t; otherwise parks it on the mutex.
void mutex_acquire_for(Machine::GThread& t, uint64_t addr) {
    auto& ms = g_mutex[addr];
    if (ms.owner < 0 || ms.owner == t.id) { ms.owner = t.id; ms.count++; t.state = Machine::GThread::Runnable; }
    else { t.state = Machine::GThread::Blocked; t.key = addr; t.is_cond = false; t.wake_ns = -1; }
}
int64_t timespec_ns(Machine& m, uint64_t p) { return m.mem().read<int64_t>(p) * 1000000000ll + m.mem().read<int64_t>(p + 8); }
int64_t abs_to_rel(int64_t abs_ns) {
    if (abs_ns > 1'000'000'000'000'000'000ll) {
        int64_t sys = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        return std::max<int64_t>(abs_ns - sys, 0);
    }
    return std::max<int64_t>(abs_ns - Machine::now_ns(), 0);
}
}  // namespace

void install_thread_shims(Machine& M) {
    M.cond_timeout_hook = [&M](Machine::GThread& t) { mutex_acquire_for(t, t.mutex); };

    M.add_shim("pthread_mutex_init", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("pthread_mutex_destroy", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("pthread_mutex_lock", [](Machine& m, const uint64_t* a) {
        auto& ms = g_mutex[a[0]];
        if (ms.owner < 0 || ms.owner == m.cur_tid()) { ms.owner = m.cur_tid(); ms.count++; return uint64_t(0); }
        m.block_current(a[0]); return uint64_t(0); });
    M.add_shim("pthread_mutex_trylock", [](Machine& m, const uint64_t* a) {
        auto& ms = g_mutex[a[0]];
        if (ms.owner < 0 || ms.owner == m.cur_tid()) { ms.owner = m.cur_tid(); ms.count++; return uint64_t(0); }
        return uint64_t(EBUSY); });
    M.add_shim("pthread_mutex_unlock", [](Machine& m, const uint64_t* a) { mutex_release(m, a[0]); return uint64_t(0); });

    M.add_shim("pthread_cond_init", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("pthread_cond_destroy", [](Machine&, const uint64_t*) { return uint64_t(0); });
    auto cond_wait = [](Machine& m, uint64_t cond, uint64_t mutex, int64_t timeout_ns) {
        auto& ms = g_mutex[mutex]; ms.count = 1; mutex_release(m, mutex);   // fully release
        m.block_current(cond, timeout_ns, mutex, true); return uint64_t(0); };
    M.add_shim("pthread_cond_wait", [cond_wait](Machine& m, const uint64_t* a) { return cond_wait(m, a[0], a[1], -1); });
    M.add_shim("pthread_cond_timedwait", [cond_wait](Machine& m, const uint64_t* a) { return cond_wait(m, a[0], a[1], abs_to_rel(timespec_ns(m, a[2]))); });
    auto cond_signal = [](Machine& m, uint64_t cond, int max) {
        for (int i = 0; m.thread(i); i++) { auto* t = m.thread(i);
            if (max > 0 && t->state == Machine::GThread::Blocked && t->key == cond && t->is_cond) { t->st.x[0] = 0; t->wake_ns = -1; mutex_acquire_for(*t, t->mutex); max--; } }
        return uint64_t(0); };
    M.add_shim("pthread_cond_signal", [cond_signal](Machine& m, const uint64_t* a) { return cond_signal(m, a[0], 1); });
    M.add_shim("pthread_cond_broadcast", [cond_signal](Machine& m, const uint64_t* a) { return cond_signal(m, a[0], 1 << 20); });

    M.add_shim("sem_init", [](Machine& m, const uint64_t* a) { g_sem[a[0]] = int64_t(a[2]); (void)m; return uint64_t(0); });
    M.add_shim("sem_destroy", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("sem_post", [](Machine& m, const uint64_t* a) { if (m.wake(a[0], 1, 0) == 0) g_sem[a[0]]++; return uint64_t(0); });   // a waiter takes the count directly
    M.add_shim("sem_getvalue", [](Machine& m, const uint64_t* a) { m.mem().write<int32_t>(a[1], int32_t(g_sem[a[0]])); return uint64_t(0); });
    M.add_shim("sem_trywait", [](Machine&, const uint64_t* a) { if (g_sem[a[0]] > 0) { g_sem[a[0]]--; return uint64_t(0); } return uint64_t(-1); });
    M.add_shim("sem_wait", [](Machine& m, const uint64_t* a) {
        if (g_sem[a[0]] > 0) { g_sem[a[0]]--; return uint64_t(0); } m.block_current(a[0]); return uint64_t(0); });
    M.add_shim("sem_timedwait", [](Machine& m, const uint64_t* a) {
        if (g_sem[a[0]] > 0) { g_sem[a[0]]--; return uint64_t(0); } m.block_current(a[0], abs_to_rel(timespec_ns(m, a[1]))); m.thread(m.cur_tid())->errno_style = true; return uint64_t(0); });

    M.add_shim("pthread_create", [](Machine& m, const uint64_t* a) { int id = m.create_thread(a[2], a[3]); m.mem().write<uint64_t>(a[0], uint64_t(id) + 1); /* pthread_t is never zero */ return uint64_t(0); });
    M.add_shim("pthread_join", [](Machine& m, const uint64_t* a) {
        auto* t = m.thread(int(a[0]) - 1); if (!t) return uint64_t(ESRCH);
        if (a[1]) m.mem().write<uint64_t>(a[1], t->retval);
        if (t->state != Machine::GThread::Done) m.join_wait(int(a[0]) - 1);
        return uint64_t(0); });
    // bionic pthread_attr_t (aarch64): stack_base at +8, stack_size at +16
    M.add_shim("pthread_getattr_np", [](Machine& m, const uint64_t* a) {
        auto* t = m.thread(int(a[0]) - 1); if (!t) t = m.thread(m.cur_tid());
        for (int i = 0; i < 56; i += 8) m.mem().write<uint64_t>(a[1] + i, 0);
        m.mem().write<uint64_t>(a[1] + 8, t->stack_base); m.mem().write<uint64_t>(a[1] + 16, t->stack_size); return uint64_t(0); });
    M.add_shim("pthread_attr_getstack", [](Machine& m, const uint64_t* a) {
        m.mem().write<uint64_t>(a[1], m.mem().read<uint64_t>(a[0] + 8)); m.mem().write<uint64_t>(a[2], m.mem().read<uint64_t>(a[0] + 16)); return uint64_t(0); });
    M.add_shim("pthread_attr_getstacksize", [](Machine& m, const uint64_t* a) { m.mem().write<uint64_t>(a[1], m.mem().read<uint64_t>(a[0] + 16)); return uint64_t(0); });
    M.add_shim("pthread_detach", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("pthread_exit", [](Machine& m, const uint64_t* a) { m.exit_current(a[0]); return uint64_t(0); });
    M.add_shim("pthread_self", [](Machine& m, const uint64_t*) { return uint64_t(m.cur_tid()) + 1; });
    M.add_shim("pthread_equal", [](Machine&, const uint64_t* a) { return uint64_t(a[0] == a[1]); });
    M.add_shim("pthread_setname_np", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("pthread_key_create", [](Machine& m, const uint64_t* a) { m.mem().write<uint32_t>(a[0], g_next_key++); return uint64_t(0); });
    M.add_shim("pthread_key_delete", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("pthread_setspecific", [](Machine& m, const uint64_t* a) { g_tls_values[(uint64_t(m.cur_tid()) << 32) | a[0]] = a[1]; return uint64_t(0); });
    M.add_shim("pthread_getspecific", [](Machine& m, const uint64_t* a) { return g_tls_values[(uint64_t(m.cur_tid()) << 32) | a[0]]; });
    M.add_shim("pthread_once", [](Machine& m, const uint64_t* a) { if (m.mem().read<int32_t>(a[0]) == 0) { m.mem().write<int32_t>(a[0], 1); m.nested_call(a[1]); } return uint64_t(0); });
    M.add_shim("gettid", [](Machine& m, const uint64_t*) { return uint64_t(m.cur_tid() + 1000); });

    M.add_shim("sched_yield", [](Machine& m, const uint64_t*) { m.yield_current(); return uint64_t(0); });
    M.add_shim("usleep", [](Machine& m, const uint64_t* a) { m.block_current(0xdead0000 + m.cur_tid(), int64_t(a[0]) * 1000); return uint64_t(0); });
    M.add_shim("sleep", [](Machine& m, const uint64_t* a) { m.block_current(0xdead0000 + m.cur_tid(), int64_t(a[0]) * 1000000000ll); return uint64_t(0); });
    M.add_shim("nanosleep", [](Machine& m, const uint64_t* a) { static int n = 0; if (m.trace && (++n % 2000) == 1) std::fprintf(stderr, "[gru] nanosleep #%d tid=%d lr=0x%llx ns=%lld\n", n, m.cur_tid(), (unsigned long long)m.cpu().reg(30), (long long)timespec_ns(m, a[0])); m.block_current(0xdead0000 + m.cur_tid(), timespec_ns(m, a[0])); return uint64_t(0); });
    M.add_shim("syscall", [](Machine& m, const uint64_t* a) {
        switch (a[0]) {
            case 98: {   // futex
                uint64_t uaddr = a[1]; int op = int(a[2]) & 0x7f;
                if (m.trace_shims) std::fprintf(stderr, "[futex t%d] op=%d uaddr=0x%llx val=0x%llx cur=0x%x\n", m.cur_tid(), op, (unsigned long long)uaddr, (unsigned long long)a[3], m.mem().read<uint32_t>(uaddr));
                if (op == 0 || op == 9) {
                    if (m.mem().read<uint32_t>(uaddr) != uint32_t(a[3])) return uint64_t(-EAGAIN);
                    int64_t to = -1; if (a[4]) to = (op == 9) ? abs_to_rel(timespec_ns(m, a[4])) : timespec_ns(m, a[4]);
                    m.block_current(uaddr, to); m.thread(m.cur_tid())->errno_style = true; return uint64_t(0);
                }
                if (op == 1 || op == 10) return uint64_t(m.wake(uaddr, int(a[3]), 0));
                return uint64_t(0);
            }
            case 178: return uint64_t(m.cur_tid() + 1000);   // gettid
            default: return uint64_t(-ENOSYS);
        }
    });
}

}  // namespace gru
