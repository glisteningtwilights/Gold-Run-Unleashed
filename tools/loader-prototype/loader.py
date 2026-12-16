"""Throwaway prototype: load an Android arm64 ELF into Unicorn, relocate it, stub its imports."""
import struct, sys, collections, os
from unicorn import *
from unicorn.arm64_const import *
from elftools.elf.elffile import ELFFile

PAGE = 0x1000
LIB_BASE = 0x10000000
STUB_BASE = 0x08000000
DATA_BASE = 0x09000000
SENTINEL = 0x0A000000
TLS_BASE = 0x0B000000
HEAP_BASE = 0x40000000
HEAP_SIZE = 0x30000000
STACK_TOP = 0x7F000000
STACK_SIZE = 0x800000
RET = b"\xc0\x03\x5f\xd6"

def align(x, a=PAGE): return (x + a - 1) & ~(a - 1)

class Machine:
    def __init__(self):
        self.uc = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
        uc = self.uc
        uc.reg_write(UC_ARM64_REG_CPACR_EL1, uc.reg_read(UC_ARM64_REG_CPACR_EL1) | 0x300000)
        for base, size in [(STUB_BASE, 0x100000), (DATA_BASE, 0x100000), (SENTINEL, PAGE), (TLS_BASE, 0x10000),
                           (HEAP_BASE, HEAP_SIZE), (STACK_TOP - STACK_SIZE, STACK_SIZE)]:
            uc.mem_map(base, size)
        uc.mem_write(SENTINEL, RET)
        uc.reg_write(UC_ARM64_REG_TPIDR_EL0, TLS_BASE + 0x1000)
        self.stub_names = []        # index -> symbol name
        self.stub_index = {}
        self.data_syms = {}
        self.data_next = DATA_BASE
        self.heap_next = HEAP_BASE + 0x10000
        self.sizes = {}
        self.shims = {}
        self.unimpl = collections.Counter()
        self.trace = collections.deque(maxlen=40)
        self.log = []
        self.global_exports = {}
        self.lib_by_name = {}
        self.hist = collections.Counter()
        uc.hook_add(UC_HOOK_CODE, self._stub_hook, begin=STUB_BASE, end=STUB_BASE + 0x100000)

    # ---- memory helpers
    def rd(self, addr, n): return bytes(self.uc.mem_read(addr, n))
    def wr(self, addr, b): self.uc.mem_write(addr, bytes(b))
    def cstr(self, addr, limit=4096):
        out = bytearray()
        while len(out) < limit:
            c = self.rd(addr + len(out), 1)
            if c == b"\0": break
            out += c
        return out.decode("utf-8", "replace")
    def u64(self, addr): return struct.unpack("<Q", self.rd(addr, 8))[0]
    def w64(self, addr, v): self.wr(addr, struct.pack("<Q", v & 0xFFFFFFFFFFFFFFFF))
    def x(self, n): return self.uc.reg_read(UC_ARM64_REG_X0 + n)
    def setx(self, n, v): self.uc.reg_write(UC_ARM64_REG_X0 + n, v & 0xFFFFFFFFFFFFFFFF)

    def malloc(self, n):
        n = max(16, align(n, 16))
        p = self.heap_next; self.heap_next += n + 16
        self.sizes[p] = n
        return p

    # ---- stubs
    def stub_for(self, name):
        if name in self.stub_index: return STUB_BASE + self.stub_index[name] * 8
        i = len(self.stub_names); self.stub_names.append(name); self.stub_index[name] = i
        self.uc.mem_write(STUB_BASE + i * 8, RET)
        return STUB_BASE + i * 8
    def data_for(self, name, size=8):
        if name not in self.data_syms:
            self.data_syms[name] = self.data_next; self.data_next += align(size, 16)
        return self.data_syms[name]
    def _stub_hook(self, uc, addr, size, ud):
        name = self.stub_names[(addr - STUB_BASE) // 8]
        self.cur_stub = addr
        self.trace.append(name); self.hist[name] += 1
        fn = self.shims.get(name)
        if fn is None:
            self.unimpl[name] += 1
            self.setx(0, 0)
            return
        r = fn(self, *[self.x(i) for i in range(8)])
        if r is not None: self.setx(0, r)

    # ---- ELF loading
    def load(self, path, base=LIB_BASE, data_symbols=()):
        raw = open(path, "rb").read()
        elf = ELFFile(open(path, "rb"))
        loads = [s for s in elf.iter_segments() if s["p_type"] == "PT_LOAD"]
        total = align(max(s["p_vaddr"] + s["p_memsz"] for s in loads))
        image = bytearray(total)
        for s in loads:
            image[s["p_vaddr"]:s["p_vaddr"] + s["p_filesz"]] = raw[s["p_offset"]:s["p_offset"] + s["p_filesz"]]
        def v2o(v):
            for s in loads:
                if s["p_vaddr"] <= v < s["p_vaddr"] + s["p_filesz"]:
                    return v - s["p_vaddr"] + s["p_offset"]
            raise ValueError(hex(v))
        dyn = elf.get_section_by_name(".dynamic")
        tags = {}
        for t in dyn.iter_tags():
            tags.setdefault(t.entry.d_tag, t.entry.d_val)
        syms = list(elf.get_section_by_name(".dynsym").iter_symbols())
        def symaddr(i):
            s = syms[i]
            if s["st_shndx"] != "SHN_UNDEF":
                return base + s["st_value"], False
            if s.name in data_symbols:
                return self.data_for(s.name), True
            if s.name in self.global_exports:
                return self.global_exports[s.name], True
            return self.stub_for(s.name), True
        counts = collections.Counter()
        def apply(off, size):
            blob = raw[v2o(off):v2o(off) + size]
            for r_off, r_info, r_add in struct.iter_unpack("<QQq", blob):
                t, si = r_info & 0xFFFFFFFF, r_info >> 32
                counts[t] += 1
                if t == 1027:   # RELATIVE
                    struct.pack_into("<Q", image, r_off, (base + r_add) & 0xFFFFFFFFFFFFFFFF)
                elif t == 257:  # ABS64
                    a, _ = symaddr(si); struct.pack_into("<Q", image, r_off, (a + r_add) & 0xFFFFFFFFFFFFFFFF)
                elif t in (1025, 1026):  # GLOB_DAT / JUMP_SLOT
                    a, _ = symaddr(si); struct.pack_into("<Q", image, r_off, a)
                else:
                    raise RuntimeError(f"unsupported relocation type {t}")
        apply(tags["DT_RELA"], tags["DT_RELASZ"])
        if "DT_JMPREL" in tags: apply(tags["DT_JMPREL"], tags["DT_PLTRELSZ"])
        self.uc.mem_map(base, total)
        self.uc.mem_write(base, bytes(image))
        exports = {s.name: base + s["st_value"] for s in syms if s["st_shndx"] != "SHN_UNDEF" and s.name}
        ia = []
        if "DT_INIT_ARRAY" in tags:
            for i in range(tags["DT_INIT_ARRAYSZ"] // 8):
                ia.append(self.u64(base + tags["DT_INIT_ARRAY"] + i * 8))
        self.global_exports.update(exports)
        name = os.path.basename(path); info = dict(base=base, size=total, exports=exports, init_array=ia, reloc_counts=dict(counts), name=name)
        self.lib_by_name[name] = info
        return info

    # ---- nested guest call from inside a stub (used for qsort/bsearch comparators and similar)
    def nested_call(self, fn, *args):
        uc = self.uc
        saved = uc.context_save()
        stub = self.cur_stub; was_switch = self.switch
        try:
            for i, a in enumerate(args): self.setx(i, a)
            sp = uc.reg_read(UC_ARM64_REG_SP)
            uc.reg_write(UC_ARM64_REG_SP, (sp - 0x400) & ~0xF)
            uc.reg_write(UC_ARM64_REG_X30, SENTINEL)
            uc.emu_start(fn, SENTINEL)
            r = self.x(0)
        finally:
            uc.context_restore(saved)
            self.cur_stub = stub; self.switch = was_switch
        return r

    # ---- cooperative guest threads
    def _init_threads(self):
        self.gthreads = []; self.cur = None; self.switch = None; self.next_tid = 1; self.cur_stub = 0

    def new_thread(self, fn, args):
        if not hasattr(self, "gthreads"): self._init_threads()
        t = type("GThread", (), {})()
        t.tid = self.next_tid; self.next_tid += 1
        t.entry, t.args, t.ctx, t.started = fn, args, None, False
        t.state, t.wait_addr, t.timed, t.mode, t.pending_x0, t.done, t.retval = "runnable", None, False, "retry", None, False, 0
        stack = self.malloc(0x100000); t.stack_base = (stack + 0xF) & ~0xF; t.stack_size = 0x100000 - 0x20
        t.sp = (t.stack_base + t.stack_size) & ~0xF
        self.gthreads.append(t)
        return t

    def block_on(self, addr, timed=False, mode="retry"):
        t = self.cur
        t.state, t.wait_addr, t.timed, t.mode = "blocked", addr, timed, mode
        self.switch = "block"; self.uc.emu_stop()

    def yield_now(self):
        self.switch = "yield"; self.uc.emu_stop()

    def wake(self, addr, n=1 << 30):
        c = 0
        for t in self.gthreads:
            if t.state == "blocked" and t.wait_addr == addr and c < n:
                t.state = "runnable"; t.pending_x0 = 0 if t.mode == "return" else None; c += 1
        return c

    def _pick_next(self, cur):
        order = self.gthreads[self.gthreads.index(cur) + 1:] + self.gthreads[:self.gthreads.index(cur) + 1]
        for t in order:
            if t.state == "runnable" and not t.done: return t
        for t in order:                      # nobody runnable: let a timed waiter time out
            if t.state == "blocked" and t.timed:
                t.state = "runnable"; t.pending_x0 = (-110) & 0xFFFFFFFFFFFFFFFF; t.mode = "return"; return t
        return None

    def _resume(self, t):
        uc = self.uc
        if not t.started:
            for i in range(31): self.setx(i, 0)
            for i, a in enumerate(t.args): self.setx(i, a)
            uc.reg_write(UC_ARM64_REG_SP, t.sp); uc.reg_write(UC_ARM64_REG_X30, SENTINEL)
            t.pc = t.entry; t.started = True
        else:
            uc.context_restore(t.ctx); t.pc = uc.reg_read(UC_ARM64_REG_PC)
            if t.pending_x0 is not None:
                self.setx(0, t.pending_x0)
                if t.mode == "return" or t.pending_x0 != 0:
                    t.pc = uc.reg_read(UC_ARM64_REG_X30)
                t.pending_x0 = None
        self.cur = t

    def call(self, addr, *args, max_insns=0, timeout_us=0):
        import time as _t
        if not hasattr(self, "gthreads"): self._init_threads()
        uc = self.uc
        caller = self.new_thread(addr, args)
        # the calling thread uses the main stack
        caller.sp = STACK_TOP - 0x100
        cur = caller; deadline = _t.time() + (timeout_us / 1e6 if timeout_us else 1e9)
        try:
            while True:
                self.switch = None
                self._resume(cur)
                left = int(max(0.001, deadline - _t.time()) * 1e6)
                uc.emu_start(cur.pc, SENTINEL, timeout=left, count=max_insns)
                pc = uc.reg_read(UC_ARM64_REG_PC)
                if self.switch is None:
                    if pc == SENTINEL:
                        cur.done = True; cur.retval = self.x(0)
                        self.wake(("join", cur.tid))
                        if cur is caller: return cur.retval
                        nxt = self._pick_next(cur)
                    else:
                        raise TimeoutError("emulation time limit reached")
                else:
                    reason = self.switch
                    if reason == "yield": uc.reg_write(UC_ARM64_REG_PC, uc.reg_read(UC_ARM64_REG_X30))
                    else: uc.reg_write(UC_ARM64_REG_PC, self.cur_stub)
                    cur.ctx = uc.context_save()
                    nxt = self._pick_next(cur) if reason == "block" else (self._pick_next(cur) or cur)
                    if nxt is None: raise RuntimeError("deadlock: every thread is blocked (" + ", ".join(f"t{t.tid}:{t.state}@{t.wait_addr}" for t in self.gthreads if not t.done) + ")")
                cur = nxt
                if cur is None: raise RuntimeError("no runnable thread")
        finally:
            self.gthreads = [t for t in self.gthreads if t is not caller]
