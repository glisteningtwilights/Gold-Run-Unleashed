"""Fake Java VM for the prototype: JavaVM/JNIEnv tables, handle tables, and a registry of Java methods the game calls."""
import struct, re
from unicorn.arm64_const import *
import shims
from shims import VA, getd, gets, setd, sets, s32, s64, M64, cbytes

TYPES = ["Object", "Boolean", "Byte", "Char", "Short", "Int", "Long", "Float", "Double"]
ATYPES = ["Boolean", "Byte", "Char", "Short", "Int", "Long", "Float", "Double"]

def jni_names():
    n = ["reserved0", "reserved1", "reserved2", "reserved3", "GetVersion", "DefineClass", "FindClass", "FromReflectedMethod",
         "FromReflectedField", "ToReflectedMethod", "GetSuperclass", "IsAssignableFrom", "ToReflectedField", "Throw", "ThrowNew",
         "ExceptionOccurred", "ExceptionDescribe", "ExceptionClear", "FatalError", "PushLocalFrame", "PopLocalFrame", "NewGlobalRef",
         "DeleteGlobalRef", "DeleteLocalRef", "IsSameObject", "NewLocalRef", "EnsureLocalCapacity", "AllocObject", "NewObject",
         "NewObjectV", "NewObjectA", "GetObjectClass", "IsInstanceOf", "GetMethodID"]
    for t in TYPES + ["Void"]: n += [f"Call{t}Method", f"Call{t}MethodV", f"Call{t}MethodA"]
    for t in TYPES + ["Void"]: n += [f"CallNonvirtual{t}Method", f"CallNonvirtual{t}MethodV", f"CallNonvirtual{t}MethodA"]
    n += ["GetFieldID"] + [f"Get{t}Field" for t in TYPES] + [f"Set{t}Field" for t in TYPES] + ["GetStaticMethodID"]
    for t in TYPES + ["Void"]: n += [f"CallStatic{t}Method", f"CallStatic{t}MethodV", f"CallStatic{t}MethodA"]
    n += ["GetStaticFieldID"] + [f"GetStatic{t}Field" for t in TYPES] + [f"SetStatic{t}Field" for t in TYPES]
    n += ["NewString", "GetStringLength", "GetStringChars", "ReleaseStringChars", "NewStringUTF", "GetStringUTFLength",
          "GetStringUTFChars", "ReleaseStringUTFChars", "GetArrayLength", "NewObjectArray", "GetObjectArrayElement", "SetObjectArrayElement"]
    n += [f"New{t}Array" for t in ATYPES] + [f"Get{t}ArrayElements" for t in ATYPES] + [f"Release{t}ArrayElements" for t in ATYPES]
    n += [f"Get{t}ArrayRegion" for t in ATYPES] + [f"Set{t}ArrayRegion" for t in ATYPES]
    n += ["RegisterNatives", "UnregisterNatives", "MonitorEnter", "MonitorExit", "GetJavaVM", "GetStringRegion", "GetStringUTFRegion",
          "GetPrimitiveArrayCritical", "ReleasePrimitiveArrayCritical", "GetStringCritical", "ReleaseStringCritical", "NewWeakGlobalRef",
          "DeleteWeakGlobalRef", "ExceptionCheck", "NewDirectByteBuffer", "GetDirectBufferAddress", "GetDirectBufferCapacity",
          "GetObjectRefType", "GetModule", "IsVirtualThread"]
    return n
NAMES = jni_names()
assert len(NAMES) == 235, len(NAMES)

class JClass:
    def __init__(s, name): s.name = name
class JStr:
    def __init__(s, v): s.v = v
class JInst:
    def __init__(s, cls): s.cls = cls; s.fields = {}
class JArr:
    def __init__(s, kind, items): s.kind = kind; s.items = items

def parse_sig(sig):
    m = re.match(r"\((.*)\)(.*)", sig); args = []; s = m.group(1); i = 0
    while i < len(s):
        j = i
        while s[j] == "[": j += 1
        if s[j] == "L": j = s.index(";", j)
        args.append(s[i:j + 1]); i = j + 1
    return args, m.group(2)

class JVM:
    def __init__(self, m):
        self.m = m; self.h = {}; self.nh = 1; self.mid = {}; self.nm = 1; self.fid = {}
        self.natives = {}          # (class, name+sig) -> fn pointer
        self.calls = {}            # unique unimplemented/implemented java calls -> count
        self.methods = {}          # (cls, name, sig) -> python callable(jvm, this, args)
        self.static_fields = {}
        self.pending_exc = None
        # tables
        tbl = m.malloc(8 * 235)
        for i, n in enumerate(NAMES):
            m.w64(tbl + 8 * i, m.stub_for("JNI:" + n))
        self.env = m.malloc(16); m.w64(self.env, tbl)
        vt = m.malloc(8 * 8)
        for i, n in enumerate(["r0", "r1", "r2", "DestroyJavaVM", "AttachCurrentThread", "DetachCurrentThread", "GetEnv", "AttachCurrentThreadAsDaemon"]):
            m.w64(vt + 8 * i, m.stub_for("JVM:" + n))
        self.vm = m.malloc(16); m.w64(self.vm, vt)
        for n in NAMES: m.shims["JNI:" + n] = self._make(n)
        m.shims["JVM:AttachCurrentThread"] = m.shims["JVM:AttachCurrentThreadAsDaemon"] = lambda mm, vm, penv, *a: (mm.w64(penv, self.env), 0)[1]
        m.shims["JVM:GetEnv"] = lambda mm, vm, penv, ver, *a: (mm.w64(penv, self.env), 0)[1]
        m.shims["JVM:DetachCurrentThread"] = lambda mm, *a: 0
        m.shims["JVM:DestroyJavaVM"] = lambda mm, *a: 0

    # ---- handles
    def ref(self, obj):
        if obj is None: return 0
        hnd = 0x70000000 + 8 * self.nh; self.nh += 1; self.h[hnd] = obj; return hnd
    def obj(self, hnd): return self.h.get(hnd)
    def note(self, key): self.calls[key] = self.calls.get(key, 0) + 1

    def _make(self, name):
        f = getattr(self, "j_" + name, None)
        if f: return lambda m, *a: f(*a)
        mc = re.match(r"Call(Static|Nonvirtual)?(\w+?)Method(V|A)?$", name)
        if mc: return self._call(mc.group(1), mc.group(2), mc.group(3))
        mg = re.match(r"(Get|Set)(Static)?(\w+?)Field$", name)
        if mg: return self._field(mg.group(1), bool(mg.group(2)), mg.group(3))
        def unimpl(m, *a):
            self.note(("JNI-UNIMPL", name)); return 0
        return unimpl

    # ---- simple JNI functions
    def j_GetVersion(self, env, *a): return 0x10006
    def j_FindClass(self, env, name, *a):
        n = self.m.cstr(name); self.note(("FindClass", n)); return self.ref(JClass(n))
    def j_GetObjectClass(self, env, o, *a):
        x = self.obj(o); return self.ref(JClass(x.cls if isinstance(x, JInst) else "java/lang/Object"))
    def j_NewGlobalRef(self, env, o, *a): return o
    j_NewLocalRef = j_NewWeakGlobalRef = j_NewGlobalRef
    def j_DeleteLocalRef(self, *a): return 0
    j_DeleteGlobalRef = j_DeleteWeakGlobalRef = j_PushLocalFrame = j_PopLocalFrame = j_EnsureLocalCapacity = j_MonitorEnter = j_MonitorExit = j_DeleteLocalRef
    def j_ExceptionCheck(self, *a): return 1 if self.pending_exc else 0
    def j_ExceptionOccurred(self, *a): return self.ref(self.pending_exc) if self.pending_exc else 0
    def j_ExceptionClear(self, *a): self.pending_exc = None; return 0
    def j_ExceptionDescribe(self, *a): return 0
    def j_IsSameObject(self, env, a, b, *r): return 1 if a == b else 0
    def j_IsInstanceOf(self, env, o, c, *a): return 1
    def j_GetJavaVM(self, env, out, *a): self.m.w64(out, self.vm); return 0
    def j_RegisterNatives(self, env, cls, methods, n, *a):
        cn = self.obj(cls).name
        for i in range(n):
            nm, sg, fp = struct.unpack("<QQQ", self.m.rd(methods + 24 * i, 24))
            key = (cn, self.m.cstr(nm), self.m.cstr(sg)); self.natives[key] = fp
        self.note(("RegisterNatives", cn, n)); return 0
    def j_GetMethodID(self, env, cls, name, sig, *a): return self._mid(cls, name, sig, False)
    def j_GetStaticMethodID(self, env, cls, name, sig, *a): return self._mid(cls, name, sig, True)
    def _mid(self, cls, name, sig, static):
        key = (self.obj(cls).name, self.m.cstr(name), self.m.cstr(sig), static)
        mid = 0x60000000 + 8 * self.nm; self.nm += 1; self.mid[mid] = key; return mid
    def j_GetFieldID(self, env, cls, name, sig, *a): return self._fid(cls, name, sig, False)
    def j_GetStaticFieldID(self, env, cls, name, sig, *a): return self._fid(cls, name, sig, True)
    def _fid(self, cls, name, sig, static):
        key = (self.obj(cls).name, self.m.cstr(name), self.m.cstr(sig), static)
        fid = 0x61000000 + 8 * (len(self.fid) + 1); self.fid[fid] = key; return fid
    def j_NewStringUTF(self, env, s, *a): return self.ref(JStr(cbytes(self.m, s).decode("utf-8", "replace")))
    def j_GetStringUTFChars(self, env, s, iscopy, *a):
        if iscopy: self.m.wr(iscopy, b"\1")
        b = self.obj(s).v.encode() + b"\0"; p = self.m.malloc(len(b)); self.m.wr(p, b); return p
    def j_ReleaseStringUTFChars(self, *a): return 0
    def j_GetStringUTFLength(self, env, s, *a): return len(self.obj(s).v.encode())
    def j_GetStringLength(self, env, s, *a): return len(self.obj(s).v)
    def j_GetArrayLength(self, env, a, *r): x = self.obj(a); return len(x.items) if x else 0
    def j_NewObjectArray(self, env, n, cls, init, *a): return self.ref(JArr("L", [init] * n))
    def j_GetObjectArrayElement(self, env, a, i, *r): return self.obj(a).items[i]
    def j_SetObjectArrayElement(self, env, a, i, v, *r): self.obj(a).items[i] = v; return 0
    def j_AllocObject(self, env, cls, *a): return self.ref(JInst(self.obj(cls).name))

    # ---- field access
    def _field(self, op, static, ty):
        def f(m, env, o, fid, *rest):
            cn, nm, sg, _ = self.fid.get(fid, ("?", "?", "?", False)); self.note(("field " + op, cn, nm, sg))
            tgt = self.static_fields if static else (self.obj(o).fields if isinstance(self.obj(o), JInst) else {})
            if op == "Get":
                v = tgt.get((cn, nm), 0)
                if ty == "Double": setd(m, v if isinstance(v, float) else 0.0); return None
                if ty == "Float": sets(m, v if isinstance(v, float) else 0.0); return None
                return v if isinstance(v, int) else 0
            tgt[(cn, nm)] = m.x(3); return 0
        return f

    # ---- method calls
    def _call(self, kind, rtype, variant):
        def f(m, env, a1, a2, a3, *rest):
            if kind == "Nonvirtual": this, mid, named = a1, a3, 4
            else: this, mid, named = a1, a2, 3
            if kind == "Nonvirtual": mid = m.x(3)
            cn, nm, sg, static = self.mid.get(mid, ("?", "?", "()V", False))
            pargs, ret = parse_sig(sg)
            if variant == "A": base = m.x(named if kind != "Nonvirtual" else 4) if False else (m.x(3) if kind != "Nonvirtual" else m.x(4))
            va = None
            vals = []
            if variant == "A":
                for i, t in enumerate(pargs):
                    raw = m.rd(base + 8 * i, 8)
                    if t == "F": vals.append(struct.unpack("<f", raw[:4])[0])
                    elif t == "D": vals.append(struct.unpack("<d", raw)[0])
                    else: vals.append(struct.unpack("<q", raw)[0])
            else:
                va = VA(m, "va_list" if variant == "V" else "regs", named=named, ap=(m.x(named) if variant == "V" else 0))
                for t in pargs:
                    vals.append(va.d() if t in "FD" else va.i())
            decoded = [self._decode(t, v) for t, v in zip(pargs, vals)]
            self.note(("Java call", cn, nm, sg))
            impl = self.methods.get((cn, nm, sg))
            if impl is None:
                for (c2, n2, s2), fn in self.methods.items():
                    if n2 == nm and s2 == sg and c2 == "*": impl = fn
            r = impl(self, this, decoded) if impl else None
            if impl is None: self.note(("UNIMPLEMENTED java", cn, nm, sg))
            return self._ret(ret, r)
        return f
    def _decode(self, t, v):
        if t[0] in "L[": o = self.obj(v & M64); return o.v if isinstance(o, JStr) else o
        return v
    def _ret(self, ret, r):
        m = self.m
        if ret == "V": return 0
        if ret in "FD":
            (sets if ret == "F" else setd)(m, float(r or 0.0)); return None
        if ret[0] in "L[":
            if r is None: return 0
            if isinstance(r, str): r = JStr(r)
            return self.ref(r)
        if ret == "Z": return 1 if r else 0
        return (int(r or 0)) & M64
