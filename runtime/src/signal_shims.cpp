// Signals between guest threads. The engine's garbage collector stops other threads by sending them a signal, so
// pthread_kill runs the target's handler on the target thread's own context, like a real signal delivery.
#include "gru/machine.h"

namespace gru {

void install_signal_shims(Machine& M) {
    M.add_shim("sigaction", [](Machine& m, const uint64_t* a) {   // bionic aarch64 struct sigaction: handler at +8
        int sig = int(a[0]); if (a[2]) { auto it = m.sig_handlers.find(sig); m.mem().write<uint64_t>(a[2] + 8, it == m.sig_handlers.end() ? 0 : it->second); }
        if (a[1]) { uint64_t h = m.mem().read<uint64_t>(a[1] + 8); if (h > 1) m.sig_handlers[sig] = h; else m.sig_handlers.erase(sig); }
        return uint64_t(0); });
    M.add_shim("signal", [](Machine& m, const uint64_t* a) { int sig = int(a[0]); uint64_t old = m.sig_handlers.count(sig) ? m.sig_handlers[sig] : 0; if (a[1] > 1) m.sig_handlers[sig] = a[1]; else m.sig_handlers.erase(sig); return old; });
    M.add_shim("pthread_kill", [](Machine& m, const uint64_t* a) {
        if (!m.thread(int(a[0]) - 1)) return uint64_t(3);   // ESRCH
        if (a[1]) m.deliver_signal(int(a[0]) - 1, int(a[1]));
        return uint64_t(0); });
    M.add_shim("sigsuspend", [](Machine& m, const uint64_t*) { m.thread(m.cur_tid())->in_sigsuspend = true; m.block_current(0xdead1000 + m.cur_tid()); return uint64_t(-1); });
}

}  // namespace gru
