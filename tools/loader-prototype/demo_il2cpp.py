"""Starts the game's IL2CPP runtime under emulation and runs one managed method.

usage: python demo_il2cpp.py <libil2cpp.so> <Data folder containing Managed/Metadata/global-metadata.dat>
Both paths come from the player's own APK. Nothing from the game is stored in this repository.
"""
import os, struct, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from loader import *
import shims

lib_path, data_dir = sys.argv[1], sys.argv[2]
m = Machine(); m.shims = shims.SH; m.host_root = data_dir
info = m.load(lib_path, data_symbols={"__sF", "stderr"}); m.libs = [info]
m.w64(m.data_for("stderr"), m.data_for("FILE_stderr", 256))
for fn in info["init_array"]: m.call(fn, 0, 0, 0)
E = info["exports"]
def cs(s):
    p = m.malloc(len(s) + 1); m.wr(p, s.encode() + b"\0"); return p
def run(name, *args): return m.call(E[name], *args, timeout_us=120_000_000)

run("il2cpp_set_data_dir", cs("/data/Data/Managed"))
print("il2cpp_init ->", run("il2cpp_init", cs("IL2CPP Root Domain")))
dom = run("il2cpp_domain_get"); run("il2cpp_thread_attach", dom)
cnt = m.malloc(8); asms = run("il2cpp_domain_get_assemblies", dom, cnt)
n = struct.unpack("<Q", m.rd(cnt, 8))[0]; print("assemblies loaded:", n)
img = 0
for i in range(n):
    im = run("il2cpp_assembly_get_image", m.u64(asms + i * 8))
    if m.cstr(run("il2cpp_image_get_name", im)) == "mscorlib.dll": img = im
klass = run("il2cpp_class_from_name", img, cs("System"), cs("Math"))
meth = run("il2cpp_class_get_method_from_name", klass, cs("Sqrt"), 1)
arg = m.malloc(8); m.wr(arg, struct.pack("<d", 2.0)); params = m.malloc(8); m.w64(params, arg)
exc = m.malloc(8); m.w64(exc, 0)
boxed = run("il2cpp_runtime_invoke", meth, 0, params, exc)
print("System.Math.Sqrt(2.0) ->", struct.unpack("<d", m.rd(boxed + 16, 8))[0] if boxed else None)
