// Signals between guest threads. The engine's garbage collector stops other threads by sending them a signal, so
// pthread_kill runs the target's handler on the target thread's own context, like a real signal delivery.
// Signal masks follow the kernel's rules: a blocked signal waits until the mask opens (sigsuspend, sigprocmask).
#include "gru/machine.h"

namespace gru {

void install_signal_shims(Machine& M) {
    M.add_shim("sigaction", [](Machine& m, const uint64_t* a) {   // bionic aarch64 struct sigaction: flags +0, handler +8, mask +16
        int sig = int(a[0]); if (a[2]) { auto it = m.sig_handlers.find(sig); m.mem().write<uint64_t>(a[2] + 8, it == m.sig_handlers.end() ? 0 : it->second); }
        if (a[1]) { uint64_t h = m.mem().read<uint64_t>(a[1] + 8); if (h > 1) { m.sig_handlers[sig] = h; m.sig_masks[sig] = m.mem().read<uint64_t>(a[1] + 16); } else m.sig_handlers.erase(sig); }
        return uint64_t(0); });
    M.add_shim("signal", [](Machine& m, const uint64_t* a) { int sig = int(a[0]); uint64_t old = m.sig_handlers.count(sig) ? m.sig_handlers[sig] : 0; if (a[1] > 1) m.sig_handlers[sig] = a[1]; else m.sig_handlers.erase(sig); return old; });
    M.add_shim("pthread_kill", [](Machine& m, const uint64_t* a) {
        if (!m.thread(int(a[0]) - 1)) return uint64_t(3);   // ESRCH
        if (a[1]) m.deliver_signal(int(a[0]) - 1, int(a[1]));
        return uint64_t(0); });

    // sigset_t is one 64-bit word on this ABI
    M.add_shim("sigemptyset", [](Machine& m, const uint64_t* a) { m.mem().write<uint64_t>(a[0], 0); return uint64_t(0); });
    M.add_shim("sigfillset", [](Machine& m, const uint64_t* a) { m.mem().write<uint64_t>(a[0], ~0ull); return uint64_t(0); });
    M.add_shim("sigaddset", [](Machine& m, const uint64_t* a) { m.mem().write<uint64_t>(a[0], m.mem().read<uint64_t>(a[0]) | (1ull << (int(a[1]) - 1))); return uint64_t(0); });
    M.add_shim("sigdelset", [](Machine& m, const uint64_t* a) { m.mem().write<uint64_t>(a[0], m.mem().read<uint64_t>(a[0]) & ~(1ull << (int(a[1]) - 1))); return uint64_t(0); });
    M.add_shim("sigismember", [](Machine& m, const uint64_t* a) { return uint64_t((m.mem().read<uint64_t>(a[0]) >> (int(a[1]) - 1)) & 1); });
    auto sigmask = [](Machine& m, const uint64_t* a) {   // how, set, oldset
        auto* t = m.thread(m.cur_tid()); if (a[2]) m.mem().write<uint64_t>(a[2], t->blocked);
        if (a[1]) { uint64_t set = m.mem().read<uint64_t>(a[1]); int how = int(a[0]);
            if (how == 0) t->blocked |= set; else if (how == 1) t->blocked &= ~set; else t->blocked = set;
            m.drain_signals(m.cur_tid()); }
        return uint64_t(0); };
    M.add_shim("pthread_sigmask", sigmask); M.add_shim("sigprocmask", sigmask);
    M.add_shim("sigsuspend", [](Machine& m, const uint64_t* a) {
        auto* t = m.thread(m.cur_tid()); t->saved_mask = t->blocked; t->blocked = m.mem().read<uint64_t>(a[0]);
        for (size_t i = 0; i < t->pending.size(); i++) if (!(t->blocked & (1ull << (t->pending[i] - 1)))) {   // already waiting: deliver and return
            m.drain_signals(m.cur_tid()); t->blocked = t->saved_mask; return uint64_t(-1); }
        t->in_sigsuspend = true; m.block_current(0xdead1000 + m.cur_tid()); return uint64_t(-1); });
}

}  // namespace gru
