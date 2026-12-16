"""C library stand-ins (throwaway prototype). Each shim gets (machine, x0..x7)."""
import struct, math, time, os, sys
from unicorn.arm64_const import *
import unicorn.arm64_const as C
from loader import STUB_BASE, SENTINEL

SH = {}
def shim(*names):
    def deco(f):
        for n in names: SH[n] = f
        return f
    return deco

M64 = 0xFFFFFFFFFFFFFFFF
def s64(v): return v - (1 << 64) if v & (1 << 63) else v
def s32(v): v &= 0xFFFFFFFF; return v - (1 << 32) if v & (1 << 31) else v

class Halt(Exception): pass

# ---------- float register helpers
def getd(m, n=0): return struct.unpack("<d", struct.pack("<Q", m.uc.reg_read(getattr(C, f"UC_ARM64_REG_D{n}")) & M64))[0]
def gets(m, n=0): return struct.unpack("<f", struct.pack("<I", m.uc.reg_read(getattr(C, f"UC_ARM64_REG_S{n}")) & 0xFFFFFFFF))[0]
def setd(m, v, n=0): m.uc.reg_write(getattr(C, f"UC_ARM64_REG_D{n}"), struct.unpack("<Q", struct.pack("<d", v))[0])
def sets(m, v, n=0): m.uc.reg_write(getattr(C, f"UC_ARM64_REG_S{n}"), struct.unpack("<I", struct.pack("<f", v))[0])

def _math1(name, fn, single=False):
    def f(m, *a):
        try: r = fn(getd(m) if not single else gets(m))
        except (ValueError, OverflowError): r = float("nan")
        (sets if single else setd)(m, r)
    SH[name] = f
for n, fn in [("sin", math.sin), ("cos", math.cos), ("tan", math.tan), ("acos", math.acos), ("asin", math.asin), ("atan", math.atan),
              ("exp", math.exp), ("log", math.log), ("log10", math.log10), ("logb", lambda x: float(math.frexp(x)[1] - 1))]:
    _math1(n, fn)
for n, fn in [("sinf", math.sin), ("cosf", math.cos), ("tanf", math.tan), ("atanf", math.atan), ("log10f", math.log10),
              ("exp2f", lambda x: 2.0 ** x)]:
    _math1(n, fn, single=True)
def _pow(m, *a):
    try: setd(m, math.pow(getd(m, 0), getd(m, 1)))
    except (ValueError, OverflowError): setd(m, float("nan"))
SH["pow"] = _pow
def _powf(m, *a):
    try: sets(m, math.pow(gets(m, 0), gets(m, 1)))
    except (ValueError, OverflowError): sets(m, float("nan"))
SH["powf"] = _powf
SH["atan2"] = lambda m, *a: setd(m, math.atan2(getd(m, 0), getd(m, 1)))
SH["atan2f"] = lambda m, *a: sets(m, math.atan2(gets(m, 0), gets(m, 1)))
SH["fmod"] = lambda m, *a: setd(m, math.fmod(getd(m, 0), getd(m, 1)) if getd(m, 1) else float("nan"))
SH["fmodf"] = lambda m, *a: sets(m, math.fmod(gets(m, 0), gets(m, 1)) if gets(m, 1) else float("nan"))
SH["hypot"] = lambda m, *a: setd(m, math.hypot(getd(m, 0), getd(m, 1)))
SH["scalbn"] = lambda m, x0, *a: setd(m, math.ldexp(getd(m, 0), s32(x0)))
@shim("modf")
def _modf(m, p, *a):
    f, i = math.modf(getd(m)); m.wr(p, struct.pack("<d", i)); setd(m, f)
@shim("sincosf")
def _sincosf(m, ps, pc, *a):
    x = gets(m); m.wr(ps, struct.pack("<f", math.sin(x))); m.wr(pc, struct.pack("<f", math.cos(x)))

# ---------- memory / strings
@shim("malloc")
def _malloc(m, n, *a): return m.malloc(n)
@shim("calloc")
def _calloc(m, n, s, *a): return m.malloc(n * s)       # heap is zero-initialised and never reused
@shim("free")
def _free(m, p, *a): return 0
@shim("realloc")
def _realloc(m, p, n, *a):
    q = m.malloc(n)
    if p:
        old = m.sizes.get(p, 0); m.wr(q, m.rd(p, min(old, n)))
    return q
@shim("memalign")
def _memalign(m, al, n, *a):
    m.heap_next = (m.heap_next + al - 1) & ~(al - 1); return m.malloc(n)
@shim("posix_memalign")
def _pma(m, out, al, n, *a):
    m.heap_next = (m.heap_next + al - 1) & ~(al - 1); m.w64(out, m.malloc(n)); return 0
@shim("memcpy", "memmove")
def _memcpy(m, d, s, n, *a):
    if n: m.wr(d, m.rd(s, n))
    return d
@shim("memset")
def _memset(m, d, c, n, *a):
    if n: m.wr(d, bytes([c & 0xFF]) * n)
    return d
@shim("memcmp")
def _memcmp(m, a, b, n, *r):
    x, y = m.rd(a, n), m.rd(b, n); return (x > y) - (x < y)
@shim("memchr")
def _memchr(m, p, c, n, *a):
    i = m.rd(p, n).find(bytes([c & 0xFF])); return 0 if i < 0 else p + i
def cbytes(m, p):
    out = bytearray()
    while True:
        chunk = m.rd(p + len(out), 64)
        i = chunk.find(b"\0")
        if i >= 0: out += chunk[:i]; return bytes(out)
        out += chunk
@shim("strlen")
def _strlen(m, p, *a): return len(cbytes(m, p))
@shim("strcmp", "strcoll_l")
def _strcmp(m, a, b, *r):
    x, y = cbytes(m, a), cbytes(m, b); return (x > y) - (x < y)
@shim("strncmp")
def _strncmp(m, a, b, n, *r):
    x, y = cbytes(m, a)[:n], cbytes(m, b)[:n]; return (x > y) - (x < y)
@shim("strcpy")
def _strcpy(m, d, s, *a): m.wr(d, cbytes(m, s) + b"\0"); return d
@shim("strncpy")
def _strncpy(m, d, s, n, *a):
    b = cbytes(m, s)[:n]; m.wr(d, b + b"\0" * (n - len(b))); return d
@shim("strlcpy")
def _strlcpy(m, d, s, n, *a):
    b = cbytes(m, s)
    if n: m.wr(d, b[:n - 1] + b"\0")
    return len(b)
@shim("strchr")
def _strchr(m, p, c, *a):
    b = cbytes(m, p) + b"\0"; i = b.find(bytes([c & 0xFF])); return 0 if i < 0 else p + i
@shim("strrchr")
def _strrchr(m, p, c, *a):
    b = cbytes(m, p) + b"\0"; i = b.rfind(bytes([c & 0xFF])); return 0 if i < 0 else p + i
@shim("strstr")
def _strstr(m, h, n, *a):
    i = cbytes(m, h).find(cbytes(m, n)); return 0 if i < 0 else h + i
@shim("strdup")
def _strdup(m, s, *a):
    b = cbytes(m, s) + b"\0"; p = m.malloc(len(b)); m.wr(p, b); return p
@shim("strxfrm_l")
def _strxfrm(m, d, s, n, *a):
    b = cbytes(m, s)
    if n: m.wr(d, b[:n - 1] + b"\0")
    return len(b)
@shim("wcslen")
def _wcslen(m, p, *a):
    n = 0
    while struct.unpack("<I", m.rd(p + n * 4, 4))[0]: n += 1
    return n

def _parse_int(b, base, signed=True):
    s = b.decode("latin1").lstrip(); i = 0; neg = False
    if s[:1] in "+-": neg = s[0] == "-"; i = 1
    if base in (0, 16) and s[i:i + 2].lower() == "0x": base = 16; i += 2
    elif base == 0: base = 8 if s[i:i + 1] == "0" and len(s) > i + 1 else 10
    j = i
    while j < len(s) and s[j].lower() in "0123456789abcdefghijklmnopqrstuvwxyz"[:base]: j += 1
    val = int(s[i:j], base) if j > i else 0
    return (-val if neg else val), len(b) - (len(s) - j) if j > i else 0
def _strto(m, p, endp, base, *a):
    b = cbytes(m, p); v, used = _parse_int(b, s32(base))
    if endp: m.w64(endp, p + used)
    return v & M64
SH.update({n: _strto for n in ["strtol", "strtoul", "strtoll", "strtoull", "strtoll_l", "strtoull_l"]})
SH["atoi"] = lambda m, p, *a: _parse_int(cbytes(m, p), 10)[0] & M64
SH["atol"] = SH["atoi"]
def _strtod(m, p, endp, *a):
    import re
    b = cbytes(m, p).decode("latin1"); mt = re.match(r"\s*[+-]?(\d+\.?\d*([eE][+-]?\d+)?|\.\d+([eE][+-]?\d+)?|inf(inity)?|nan)", b, re.I)
    v = float(mt.group(0)) if mt else 0.0
    if endp: m.w64(endp, p + (mt.end() if mt else 0))
    setd(m, v); return None
SH["strtod"] = _strtod; SH["strtof"] = _strtod; SH["strtold"] = _strtod; SH["strtold_l"] = _strtod

# ---------- printf family
class VA:
    def __init__(self, m, kind, named=0, ap=0):
        self.m, self.kind = m, kind
        self.gp = named; self.fp = 0
        self.sp = m.uc.reg_read(UC_ARM64_REG_SP)
        if kind == "va_list":
            self.stack = m.u64(ap); self.gr_top = m.u64(ap + 8); self.vr_top = m.u64(ap + 16)
            self.gr_offs = s32(struct.unpack("<i", m.rd(ap + 24, 4))[0]); self.vr_offs = struct.unpack("<i", m.rd(ap + 28, 4))[0]
    def i(self):
        m = self.m
        if self.kind == "regs":
            if self.gp < 8: v = m.x(self.gp); self.gp += 1; return v
            v = m.u64(self.sp); self.sp += 8; return v
        if self.gr_offs < 0:
            v = m.u64(self.gr_top + self.gr_offs); self.gr_offs += 8; return v
        v = m.u64(self.stack); self.stack += 8; return v
    def d(self):
        m = self.m
        if self.kind == "regs":
            if self.fp < 8: v = getd(m, self.fp); self.fp += 1; return v
            v = struct.unpack("<d", m.rd(self.sp, 8))[0]; self.sp += 8; return v
        if self.vr_offs < 0:
            v = struct.unpack("<d", m.rd(self.vr_top + self.vr_offs, 8))[0]; self.vr_offs += 16; return v
        v = struct.unpack("<d", m.rd(self.stack, 8))[0]; self.stack += 8; return v

def cformat(m, fmt, va):
    out = bytearray(); i = 0; f = fmt
    while i < len(f):
        c = f[i]
        if c != "%": out += c.encode("latin1"); i += 1; continue
        i += 1
        if f[i] == "%": out += b"%"; i += 1; continue
        flags = ""
        while f[i] in "-+ #0": flags += f[i]; i += 1
        width = ""
        if f[i] == "*": width = str(s32(va.i())); i += 1
        else:
            while f[i].isdigit(): width += f[i]; i += 1
        prec = None
        if f[i] == ".":
            i += 1; prec = ""
            if f[i] == "*": prec = str(s32(va.i())); i += 1
            else:
                while f[i].isdigit(): prec += f[i]; i += 1
        ln = ""
        while f[i] in "hlLzjtq": ln += f[i]; i += 1
        cv = f[i]; i += 1
        spec = "%" + flags + width + ("." + (prec or "0") if prec is not None else "")
        if cv in "di":
            v = va.i(); v = s64(v) if ("l" in ln or "z" in ln or "j" in ln or "t" in ln or "q" in ln) else s32(v)
            out += ((spec + "d") % v).encode()
        elif cv in "uxXo":
            v = va.i(); v &= M64 if ("l" in ln or "z" in ln or "j" in ln or "t" in ln or "q" in ln) else 0xFFFFFFFF
            out += ((spec + ("d" if cv == "u" else cv)) % v).encode()
        elif cv == "c": out += ((spec + "s") % chr(va.i() & 0xFF)).encode("latin1")
        elif cv == "s":
            p = va.i(); b = cbytes(m, p).decode("latin1") if p else "(null)"
            out += ((spec + "s") % b).encode("latin1")
        elif cv == "p": out += ("0x%x" % va.i()).encode()
        elif cv in "fFeEgGaA": out += ((spec + cv) % va.d()).encode()
        elif cv == "n": va.i()
        else: out += ("%" + cv).encode()
    return bytes(out)
def _fmt_out(m, dst, size, data):
    if size:
        m.wr(dst, data[:size - 1] + b"\0")
    return len(data)
@shim("snprintf")
def _snprintf(m, dst, size, fmt, *a): return _fmt_out(m, dst, size, cformat(m, m.cstr(fmt), VA(m, "regs", 3)))
@shim("sprintf")
def _sprintf(m, dst, fmt, *a): d = cformat(m, m.cstr(fmt), VA(m, "regs", 2)); m.wr(dst, d + b"\0"); return len(d)
@shim("vsnprintf")
def _vsnprintf(m, dst, size, fmt, ap, *a): return _fmt_out(m, dst, size, cformat(m, m.cstr(fmt), VA(m, "va_list", ap=ap)))
@shim("vasprintf")
def _vasprintf(m, out, fmt, ap, *a):
    d = cformat(m, m.cstr(fmt), VA(m, "va_list", ap=ap)); p = m.malloc(len(d) + 1); m.wr(p, d + b"\0"); m.w64(out, p); return len(d)
@shim("swprintf")
def _swprintf(m, *a): return 0
@shim("__android_log_print")
def _alog(m, prio, tag, fmt, *a):
    msg = cformat(m, m.cstr(fmt), VA(m, "regs", 3)).decode("utf-8", "replace")
    m.log.append(f"[android {prio}] {m.cstr(tag)}: {msg}"); return len(msg)
@shim("fprintf")
def _fprintf(m, fp, fmt, *a):
    d = cformat(m, m.cstr(fmt), VA(m, "regs", 2)); m.log.append("[fprintf] " + d.decode("utf-8", "replace").rstrip()); return len(d)
@shim("vfprintf")
def _vfprintf(m, fp, fmt, ap, *a):
    d = cformat(m, m.cstr(fmt), VA(m, "va_list", ap=ap)); m.log.append("[vfprintf] " + d.decode("utf-8", "replace").rstrip()); return len(d)
@shim("syslog", "openlog", "closelog", "fputc", "fflush")
def _nop(m, *a): return 0

# ---------- abort paths
@shim("abort", "exit")
def _abort(m, *a): raise Halt("abort/exit called")
@shim("__assert2")
def _assert2(m, file, line, func, expr, *a): raise Halt(f"assert {m.cstr(expr)} at {m.cstr(file)}:{line}")
@shim("__stack_chk_fail")
def _scf(m, *a): raise Halt("stack check failed")
@shim("android_set_abort_message")
def _sam(m, msg, *a): m.log.append("[abort message] " + m.cstr(msg)); return 0

# ---------- process / system
@shim("__errno")
def _errno(m, *a): return m.data_for("errno_value", 8)
@shim("getauxval")
def _auxv(m, t, *a): return {6: 4096, 16: 0xFF, 26: 0}.get(t, 0)
@shim("__system_property_get")
def _prop(m, name, val, *a): m.wr(val, b"\0"); return 0
@shim("sysconf")
def _sysconf(m, n, *a): return {0x27: 4096, 0x60: 4, 0x61: 4}.get(n, -1 & M64)
@shim("getpagesize")
def _gps(m, *a): return 4096
@shim("getpid", "geteuid", "getegid", "pthread_self")
def _one(m, *a): return 1000
@shim("getenv")
def _getenv(m, *a): return 0
@shim("clock_gettime")
def _cgt(m, clk, ts, *a):
    t = time.monotonic_ns() if clk in (1, 7) else time.time_ns()
    m.wr(ts, struct.pack("<qq", t // 10**9, t % 10**9)); return 0
@shim("clock_getres")
def _cgr(m, clk, ts, *a):
    if ts: m.wr(ts, struct.pack("<qq", 0, 1))
    return 0
@shim("gettimeofday")
def _gtod(m, tv, tz, *a):
    t = time.time_ns(); m.wr(tv, struct.pack("<qq", t // 10**9, (t % 10**9) // 1000)); return 0
@shim("time")
def _time(m, p, *a):
    t = int(time.time())
    if p: m.w64(p, t)
    return t
@shim("clock")
def _clock(m, *a): return int(time.process_time() * 1e6)
@shim("nanosleep", "usleep", "sched_yield", "madvise", "chmod", "fchmod", "futimens", "utimes", "setenv", "unsetenv", "sigaction",
      "sigaddset", "sigdelset", "sigemptyset", "sigfillset", "sigsuspend", "signal", "setjmp", "__register_atfork",
      "__cxa_atexit", "__cxa_finalize", "ioctl", "isatty", "select", "uselocale", "setlocale", "freelocale", "__ctype_get_mb_cur_max",
      "pthread_attr_init", "pthread_attr_destroy", "pthread_kill", "pthread_sigmask", "pthread_setname_np", "pthread_detach", "pthread_join",
      "pthread_mutex_init", "pthread_mutex_destroy", "pthread_mutex_lock", "pthread_mutex_trylock", "pthread_mutex_unlock",
      "pthread_mutexattr_init", "pthread_mutexattr_destroy", "pthread_mutexattr_settype", "pthread_cond_broadcast",
      "pthread_cond_destroy", "pthread_cond_signal", "pthread_cond_wait", "pthread_rwlock_rdlock", "pthread_rwlock_wrlock",
      "pthread_rwlock_unlock", "sem_init", "sem_post", "sem_wait", "sem_getvalue", "difftime")
def _zero(m, *a): return 0
@shim("pthread_cond_timedwait", "sem_timedwait")
def _timedwait(m, *a): return 110       # ETIMEDOUT
@shim("newlocale")
def _newlocale(m, *a): return m.data_for("fake_locale", 64)
@shim("pthread_key_create")
def _pkc(m, keyp, dtor, *a):
    m.keys = getattr(m, "keys", {}); k = len(m.keys) + 1; m.keys[k] = 0; m.wr(keyp, struct.pack("<I", k)); return 0
@shim("pthread_key_delete")
def _pkd(m, k, *a): return 0
@shim("pthread_setspecific")
def _pss(m, k, v, *a): m.keys[k & 0xFFFFFFFF] = v; return 0
@shim("pthread_getspecific")
def _pgs(m, k, *a): return getattr(m, "keys", {}).get(k & 0xFFFFFFFF, 0)
@shim("pthread_once")
def _once(m, ctl, fn, *a):
    done = struct.unpack("<i", m.rd(ctl, 4))[0]
    if done: return 0
    m.wr(ctl, struct.pack("<i", 1))
    m.uc.reg_write(UC_ARM64_REG_PC, fn)      # tail-call the init routine; it returns straight to our caller
    m.setx(0, 0)
@shim("pthread_create")
def _pcreate(m, tid, attr, fn, arg, *a):
    m.threads = getattr(m, "threads", []); m.threads.append((fn, arg)); m.wr(tid, struct.pack("<Q", 1000 + len(m.threads))); return 0
@shim("pthread_getattr_np")
def _pgan(m, t, attr, *a): return 0
@shim("pthread_attr_getstack")
def _pags(m, attr, addrp, sizep, *a):
    from loader import STACK_TOP, STACK_SIZE
    m.w64(addrp, STACK_TOP - STACK_SIZE); m.w64(sizep, STACK_SIZE); return 0

# ---------- virtual file system: guest paths under GUEST_ROOT map onto a host directory
GUEST_ROOT = "/data/Data"
def host_path(m, p):
    if p.startswith(GUEST_ROOT): return os.path.join(m.host_root, p[len(GUEST_ROOT):].lstrip("/"))
    return None
def _seterrno(m, e): m.wr(m.data_for("errno_value", 8), struct.pack("<i", e))
def _stat_into(m, buf, hp):
    st = os.stat(hp); mode = (0o040755 if os.path.isdir(hp) else 0o100644)
    b = bytearray(128); struct.pack_into("<I", b, 16, mode); struct.pack_into("<I", b, 20, 1); struct.pack_into("<q", b, 48, st.st_size)
    struct.pack_into("<i", b, 56, 4096); struct.pack_into("<q", b, 64, (st.st_size + 511) // 512); m.wr(buf, bytes(b))

@shim("open")
def _open(m, path, flags, mode, *a):
    p = m.cstr(path); hp = host_path(m, p); m.log.append(f"[open] {p} -> {hp and os.path.exists(hp)}")
    if hp is None or not os.path.isfile(hp): _seterrno(m, 2); return -1 & M64
    m.fds = getattr(m, "fds", {}); m.next_fd = getattr(m, "next_fd", 3)
    fd = m.next_fd; m.next_fd += 1; m.fds[fd] = open(hp, "rb"); return fd
@shim("close")
def _close(m, fd, *a):
    f = getattr(m, "fds", {}).pop(s32(fd), None)
    if f: f.close()
    return 0
@shim("read")
def _read(m, fd, buf, n, *a):
    f = getattr(m, "fds", {}).get(s32(fd))
    if not f: return -1 & M64
    d = f.read(n); m.wr(buf, d); return len(d)
@shim("write")
def _write(m, fd, buf, n, *a):
    if s32(fd) in (1, 2): m.log.append("[write] " + m.rd(buf, n).decode("utf-8", "replace").rstrip())
    return n
@shim("lseek")
def _lseek(m, fd, off, wh, *a):
    f = getattr(m, "fds", {}).get(s32(fd))
    if not f: return -1 & M64
    return f.seek(s64(off), s32(wh))
@shim("fstat")
def _fstat(m, fd, buf, *a):
    f = getattr(m, "fds", {}).get(s32(fd))
    if not f: return -1 & M64
    _stat_into(m, buf, f.name); return 0
@shim("stat", "lstat")
def _stat(m, path, buf, *a):
    p = m.cstr(path); hp = host_path(m, p)
    if hp is None or not os.path.exists(hp): _seterrno(m, 2); return -1 & M64
    _stat_into(m, buf, hp); return 0
@shim("access")
def _access(m, path, mode, *a):
    hp = host_path(m, m.cstr(path)); return 0 if hp and os.path.exists(hp) else (-1 & M64)
@shim("mmap")
def _mmap(m, addr, ln, prot, flags, fd, off, *a):
    p = m.malloc(ln + 0x1000); p = (p + 0xFFF) & ~0xFFF
    f = getattr(m, "fds", {}).get(s32(fd)) if not (flags & 0x20) else None
    if f:
        f.seek(off); d = f.read(ln); m.wr(p, d)
    return p
@shim("munmap")
def _munmap(m, *a): return 0
@shim("fopen")
def _fopen(m, path, mode, *a):
    p = m.cstr(path); hp = host_path(m, p); m.log.append(f"[fopen] {p} -> {hp and os.path.exists(hp)}")
    if hp is None or not os.path.isfile(hp): _seterrno(m, 2); return 0
    fp = m.malloc(256); m.files = getattr(m, "files", {}); m.files[fp] = open(hp, "rb"); return fp
@shim("fclose")
def _fclose(m, fp, *a):
    f = getattr(m, "files", {}).pop(fp, None)
    if f: f.close()
    return 0
@shim("fread")
def _fread(m, buf, sz, n, fp, *a):
    f = getattr(m, "files", {}).get(fp)
    if not f or not sz: return 0
    d = f.read(sz * n); m.wr(buf, d); return len(d) // sz
@shim("fwrite")
def _fwrite(m, buf, sz, n, fp, *a): return n
@shim("fseek", "fseeko")
def _fseek(m, fp, off, wh, *a):
    f = getattr(m, "files", {}).get(fp)
    if not f: return -1 & M64
    f.seek(s64(off), s32(wh)); return 0
@shim("ftello")
def _ftello(m, fp, *a):
    f = getattr(m, "files", {}).get(fp); return f.tell() if f else (-1 & M64)
@shim("opendir")
def _opendir(m, *a): return 0
@shim("readdir", "closedir", "readlink", "mkdir", "rmdir", "unlink", "rename", "link", "symlink", "ftruncate", "sendfile", "getcwd")
def _fsfail(m, *a): return 0

# ---------- dynamic loading
@shim("dlopen")
def _dlopen(m, name, flags, *a):
    n = m.cstr(name) if name else "(main)"; m.log.append(f"[dlopen] {n}")
    return m.data_for("dlhandle:" + n, 16)
@shim("dlsym")
def _dlsym(m, h, name, *a):
    n = m.cstr(name)
    for lib in getattr(m, "libs", []):
        if n in lib["exports"]: return lib["exports"][n]
    m.log.append(f"[dlsym] {n} not found"); return 0
@shim("dlerror", "dlclose", "dladdr", "dl_iterate_phdr", "syscall")
def _dlmisc(m, *a): return 0

@shim("dup")
def _dup(m, fd, *a):
    f = getattr(m, "fds", {}).get(s32(fd))
    if not f: return -1 & M64
    n = m.next_fd; m.next_fd += 1; m.fds[n] = open(f.name, "rb"); return n


# ---------- threads, futexes, semaphores, condition variables
def _cur(m): return m.cur.tid if getattr(m, "cur", None) else 0
@shim("pthread_self")
def _pself(m, *a): return 1000 + _cur(m)
@shim("pthread_create")
def _pcreate2(m, tidp, attr, fn, arg, *a):
    t = m.new_thread(fn, (arg,)); m.wr(tidp, struct.pack("<Q", 1000 + t.tid)); return 0
@shim("pthread_join")
def _pjoin(m, th, retp, *a):
    tid = th - 1000
    t = next((x for x in m.gthreads if x.tid == tid), None)
    if t is None or t.done:
        if t and retp: m.w64(retp, t.retval)
        return 0
    m.block_on(("join", tid))
@shim("sched_yield", "usleep", "nanosleep")
def _yield(m, *a):
    m.setx(0, 0); m.yield_now()
@shim("sem_init")
def _sem_init(m, sem, pshared, val, *a): m.wr(sem, struct.pack("<I", val & 0xFFFFFFFF)); return 0
@shim("sem_post")
def _sem_post(m, sem, *a):
    v = struct.unpack("<I", m.rd(sem, 4))[0]; m.wr(sem, struct.pack("<I", v + 1)); m.wake(sem, 1); return 0
@shim("sem_wait", "sem_timedwait")
def _sem_wait(m, sem, *a):
    v = struct.unpack("<I", m.rd(sem, 4))[0]
    if v > 0: m.wr(sem, struct.pack("<I", v - 1)); return 0
    m.block_on(sem, timed=(m.stub_names[(m.cur_stub - STUB_BASE) // 8] == "sem_timedwait"))
@shim("sem_getvalue")
def _sem_gv(m, sem, outp, *a): m.wr(outp, m.rd(sem, 4)); return 0
@shim("pthread_cond_wait")
def _cwait(m, cond, mutex, *a): m.block_on(cond, mode="return")
@shim("pthread_cond_timedwait")
def _ctwait(m, cond, mutex, ts, *a): m.block_on(cond, timed=True, mode="return")
@shim("pthread_cond_signal")
def _csig(m, cond, *a): m.wake(cond, 1); return 0
@shim("pthread_cond_broadcast")
def _cbc(m, cond, *a): m.wake(cond); return 0
@shim("syscall")
def _syscall2(m, num, a1, a2, a3, a4, a5, a6, a7):
    if num == 178: return 1000 + _cur(m)
    if num == 98:                                  # futex
        op = a2 & 0x7F
        if op == 0 or op == 9:                     # WAIT / WAIT_BITSET
            if struct.unpack("<I", m.rd(a1, 4))[0] != (a3 & 0xFFFFFFFF): return (-11) & M64
            m.block_on(a1, timed=bool(a4)); return None
        if op == 1 or op == 10: return m.wake(a1, s32(a3))
    return 0
@shim("pthread_getattr_np")
def _pgan2(m, th, attr, *a):
    from loader import STACK_TOP, STACK_SIZE
    t = next((x for x in m.gthreads if x.tid == th - 1000), None) if th != 1000 else None
    base, size = (t.stack_base, t.stack_size) if t else (STACK_TOP - STACK_SIZE, STACK_SIZE)
    m.w64(attr, base); m.w64(attr + 8, size); return 0
@shim("pthread_attr_getstack")
def _pags2(m, attr, addrp, sizep, *a):
    m.w64(addrp, m.u64(attr)); m.w64(sizep, m.u64(attr + 8)); return 0


# ---------- qsort / bsearch via nested guest calls to the comparator
@shim("bsearch")
def _bsearch(m, key, base, n, size, cmp, *a):
    lo, hi = 0, n
    while lo < hi:
        mid = (lo + hi) // 2
        r = s32(m.nested_call(cmp, key, base + mid * size))
        if r == 0: return base + mid * size
        if r < 0: hi = mid
        else: lo = mid + 1
    return 0
@shim("qsort")
def _qsort(m, base, n, size, cmp, *a):
    import functools
    items = [m.rd(base + i * size, size) for i in range(n)]
    tmp1, tmp2 = m.malloc(size), m.malloc(size)
    def c(x, y):
        m.wr(tmp1, x); m.wr(tmp2, y); return s32(m.nested_call(cmp, tmp1, tmp2))
    items.sort(key=functools.cmp_to_key(c))
    for i, b in enumerate(items): m.wr(base + i * size, b)
    return 0


@shim("dlopen")
def _dlopen2(m, name, flags, *a):
    n = os.path.basename(m.cstr(name)) if name else ""
    m.log.append(f"[dlopen] {n}")
    lib = m.lib_by_name.get(n)
    return lib["base"] if lib else (m.data_for("dlhandle:" + n, 16) if n else 0)
@shim("dlsym")
def _dlsym2(m, h, name, *a):
    n = m.cstr(name)
    for lib in m.lib_by_name.values():
        if (h == 0 or h == lib["base"]) and n in lib["exports"]: return lib["exports"][n]
    if h in [l["base"] for l in m.lib_by_name.values()] or h == 0: m.log.append(f"[dlsym] {n} not found")
    return 0

for _n in ("pthread_condattr_init", "pthread_condattr_setclock", "pthread_cond_init", "pthread_condattr_destroy", "pthread_rwlock_init", "mprotect"):
    SH.setdefault(_n, (lambda m, *a: 0))
