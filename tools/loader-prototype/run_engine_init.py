import sys, time, collections
sys.path.insert(0, "/tmp/claude-0/s/922787082474/scratchpad/proto")
from loader import *
import shims, jni
SP = sys.argv[1]
L = SP + "/arm64_small/lib/arm64-v8a/"
m = Machine(); m.shims = dict(shims.SH); m.host_root = SP + "/base_small/assets/bin/Data"
DATA = {"__sF", "stderr", "environ", "__stack_chk_guard"}
il2 = m.load(L + "libil2cpp.so", base=0x10000000, data_symbols=DATA)
mainlib = m.load(L + "libmain.so", base=0x1C000000, data_symbols=DATA)
uni = m.load(L + "libunity.so", base=0x20000000, data_symbols=DATA)
m.w64(m.data_for("stderr"), m.data_for("FILE_stderr", 256))
jvm = jni.JVM(m)
for lib in (il2, mainlib, uni):
    for fn in lib["init_array"]: m.call(fn, 0, 0, 0, timeout_us=60_000_000)
print("exports of libmain:", list(mainlib["exports"]), "| libunity:", list(uni["exports"]))
for libname, lib in (("libmain", mainlib), ("libunity", uni)):
    for en, addr in lib["exports"].items():
        if en.startswith("JNI_OnLoad"):
            try:
                r = m.call(addr, jvm.vm, 0, timeout_us=60_000_000); print(f"{libname}:{en} -> 0x{r:x}")
            except Exception as e:
                pc = m.uc.reg_read(UC_ARM64_REG_PC); print(f"{libname}:{en} FAILED {type(e).__name__} {e} pc=0x{pc:x} last {list(m.trace)[-6:]}")
ctx = jvm.ref(jni.JInst("android/app/Activity"))
thiz = jvm.ref(jni.JInst("com/unity3d/player/UnityPlayer"))
init = jvm.natives[("com/unity3d/player/UnityPlayer", "initJni", "(Landroid/content/Context;I)V")]
jvm.calls.clear()
try:
    r = m.call(init, jvm.env, thiz, ctx, 0, timeout_us=120_000_000); print("initJni ->", r)
except Exception as e:
    pc = m.uc.reg_read(UC_ARM64_REG_PC); print("initJni FAILED", type(e).__name__, e, hex(pc))
for k, v in sorted(jvm.calls.items(), key=lambda kv: str(kv[0])): print("  ", k, "x", v)
print("unimpl:", dict(m.unimpl))
