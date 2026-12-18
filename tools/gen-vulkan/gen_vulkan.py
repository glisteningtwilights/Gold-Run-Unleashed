#!/usr/bin/env python3
"""Generates runtime/src/vk_generated.cpp from the Khronos vk.xml registry.

Every Vulkan command the game's engine can call becomes a guest-callable shim. The guest (ARM64) and the host (x86-64)
lay Vulkan structs out identically, so a struct is never copied: the pointers inside it are rewritten in place to host
addresses for the duration of the call and put back afterwards (see VkCtx in include/gru/vk.h).

Usage: gen_vulkan.py <path to vk.xml> <output .cpp>
"""
import re
import sys
import xml.etree.ElementTree as ET

# Commands written by hand in src/vk.cpp (the generator emits nothing for them).
MANUAL = {
    'vkGetInstanceProcAddr', 'vkGetDeviceProcAddr', 'vkCreateInstance', 'vkEnumerateInstanceExtensionProperties',
    'vkEnumerateDeviceExtensionProperties', 'vkMapMemory', 'vkMapMemory2', 'vkMapMemory2KHR', 'vkUnmapMemory',
    'vkUnmapMemory2', 'vkUnmapMemory2KHR', 'vkGetPhysicalDeviceSurfaceCapabilitiesKHR', 'vkGetPhysicalDeviceSurfaceCapabilities2KHR',
}
# Function-pointer members that the host fills with its own callback instead of nulling.
HOST_CALLBACKS = {('VkDebugUtilsMessengerCreateInfoEXT', 'pfnUserCallback'): 'gru_vk_debug_utils_cb',
                  ('VkDebugReportCallbackCreateInfoEXT', 'pfnCallback'): 'gru_vk_debug_report_cb'}

root = ET.parse(sys.argv[1]).getroot()
out_path = sys.argv[2]


def text_of(e):
    return ''.join(e.itertext())


# ---------- which names are in the build (core versions and cross-platform extensions)
included = set()
for f in root.iter('feature'):
    if 'vulkan' in f.get('api', '').split(','):
        for r in f.iter('require'):
            if r.get('api') and 'vulkan' not in r.get('api').split(','):
                continue
            for t in r:
                included.add(t.get('name'))
for e in root.find('extensions'):
    if e.get('supported', '') != 'vulkan' and 'vulkan' not in e.get('supported', '').split(','):
        continue
    if e.get('platform') or e.get('provisional') == 'true':
        continue
    for r in e.iter('require'):
        if r.get('api') and 'vulkan' not in r.get('api').split(','):
            continue
        for t in r:
            included.add(t.get('name'))

# ---------- types
structs = {}      # name -> dict
enums_or_scalar = set()
handles = {}      # name -> dispatchable?
func_ptrs = set()
for t in root.find('types'):
    cat = t.get('category')
    name = t.get('name') or (t.find('name').text if t.find('name') is not None else None)
    if cat == 'handle':
        n = t.find('name')
        if n is not None:
            handles[n.text] = 'VK_DEFINE_HANDLE' in text_of(t)
    elif cat in ('enum', 'bitmask', 'basetype'):
        enums_or_scalar.add(name)
    elif cat == 'funcpointer':
        func_ptrs.add(name)
    elif cat in ('struct', 'union'):
        if t.get('alias') or (t.get('api') and 'vulkan' not in t.get('api').split(',')):
            continue
        members = []
        for m in t.findall('member'):
            if m.get('api') and 'vulkan' not in m.get('api').split(','):
                continue
            raw = text_of(m).split('<comment>')[0]
            ty = m.find('type').text
            nm = m.find('name').text
            full = ''.join(x for x in [m.text or '', ] ) + ty + (m.find('type').tail or '')
            ptr = full.count('*')
            arr = '[' in raw[raw.index(nm):]
            members.append(dict(name=nm, type=ty, ptr=ptr, arr=arr, const='const' in (m.text or ''),
                                len=m.get('altlen') or m.get('len'), values=m.get('values'), raw=raw))
        structs[name] = dict(name=name, union=(cat == 'union'), members=members, extends=t.get('structextends'))
for t in root.find('types'):
    if t.get('category') == 'struct' and t.get('alias'):
        pass

pfn_members = lambda s: [m for m in s['members'] if m['type'].startswith('PFN_')]


# ---------- which structs we can marshal
def member_ok(sname, m, structs_ok):
    if m['type'].startswith('PFN_'):
        return True
    if m['ptr'] == 0:
        t = m['type']
        if t in structs:
            return structs[t]['name'] in structs_ok or not needs_fix.get(t, False)
        return True
    if m['type'] == 'char':
        return m['ptr'] == 1 or (m['ptr'] == 2 and m['len'] is not None)
    if m['ptr'] == 1:
        return True
    return False


needs_fix = {}
unsupported = set()


def compute():
    global needs_fix, unsupported
    needs_fix = {}
    unsupported = set()
    for n, s in structs.items():
        if n not in included or n in ('VkBaseOutStructure', 'VkBaseInStructure'):
            unsupported.add(n)
    changed = True
    while changed:
        changed = False
        for n, s in structs.items():
            if n in unsupported:
                continue
            bad = False
            nf = False
            for m in s['members']:
                t = m['type']
                if t.startswith('PFN_'):
                    nf = True
                    continue
                if m['ptr'] > 0:
                    nf = True
                    if m['ptr'] == 2 and m['type'] != 'char':
                        bad = True
                    if t in structs and t in unsupported:
                        bad = True
                    if t in structs and structs[t]['union'] and any(x['ptr'] for x in structs[t]['members']):
                        bad = True
                    if m['ptr'] == 2 and t == 'char' and not m['len']:
                        bad = True
                    if t in structs and needs_fix.get(t) and m['len'] is None and m['ptr'] == 1:
                        pass
                    if t in structs and needs_fix.get(t) and m['len'] and 'latexmath' in m['len'] and 'altlen' not in m['raw']:
                        pass
                elif t in structs:
                    if t in unsupported or (structs[t]['union'] and any(x['ptr'] for x in structs[t]['members'])):
                        bad = True
                    elif needs_fix.get(t):
                        nf = True
                        if m['arr']:
                            bad = True
                if m['name'] == 'pNext':
                    nf = True
            if s['union'] and nf:
                bad = True
            if bad and n not in unsupported:
                unsupported.add(n)
                changed = True
            if nf and not needs_fix.get(n):
                needs_fix[n] = True
                changed = True


compute()

# ---------- commands
commands = {}
for c in root.find('commands'):
    if c.get('alias') or (c.get('api') and 'vulkan' not in c.get('api').split(',')):
        continue
    proto = c.find('proto')
    name = proto.find('name').text
    ret = proto.find('type').text
    params = []
    for p in c.findall('param'):
        if p.get('api') and 'vulkan' not in p.get('api').split(','):
            continue
        full = (p.text or '') + p.find('type').text + (p.find('type').tail or '')
        ptr = full.count('*')
        nm = p.find('name').text
        raw = text_of(p)
        params.append(dict(name=nm, type=p.find('type').text, ptr=ptr, const='const' in (p.text or ''),
                           len=p.get('altlen') or p.get('len'), arr='[' in raw[raw.index(nm):], api=p.get('api')))
    commands[name] = dict(name=name, ret=ret, params=params, api=c.get('api'))
aliases = {}
for c in root.find('commands'):
    if c.get('alias'):
        aliases[c.get('name')] = c.get('alias')

ARGV_LIMIT_NOTE = ''


def expr(e, scope, ptr_names=()):
    """C++ for a len expression: identifiers become members of s (structs) or locals (commands)."""
    if e is None or 'latexmath' in e:
        return None
    toks = [t for t in re.split(r'(->|[A-Za-z_][A-Za-z_0-9]*)', e) if t != '']
    res = []
    for i, t in enumerate(toks):
        if re.fullmatch(r'[A-Za-z_][A-Za-z_0-9]*', t):
            prev = ''.join(toks[:i]).rstrip()
            nxt = ''.join(toks[i + 1:]).lstrip()
            if prev.endswith('->'):
                res.append(t)
            elif scope == 's':
                res.append('s->' + t)
            elif t in ptr_names and not nxt.startswith('->'):
                res.append('(*%s)' % t)
            else:
                res.append(t)
        else:
            res.append(t)
    return ''.join(res)


def len_for(e, scope, ptr_names):
    if not e:
        return None
    first = e.split(',')[0].strip()
    if first == 'null-terminated':
        return None
    return expr(first, scope, ptr_names)


# ---------- code emission
lines = []
w = lines.append
w('// GENERATED by tools/gen-vulkan/gen_vulkan.py from the Khronos vk.xml registry. Do not edit by hand.')
w('#include "gru/vk.h"')
w('#include <vulkan/vulkan_core.h>')
w('')
w('namespace gru {')
w('namespace {')
w('')

emit_structs = [n for n, s in structs.items() if n not in unsupported and needs_fix.get(n)]
for n in emit_structs:
    w('void fix_%s(VkCtx& c, %s* s);' % (n, n))
w('void fix_chain(VkCtx& c, const void* const* slot);')
w('')


def struct_fixer(n):
    s = structs[n]
    ptr_names = set(m['name'] for m in s['members'] if m['ptr'])
    w('void fix_%s(VkCtx& c, %s* s) {' % (n, n))
    w('    (void)c; (void)s;')
    for m in s['members']:
        nm, t = m['name'], m['type']
        if nm == 'pNext':
            w('    fix_chain(c, &s->pNext);')
            continue
        if t.startswith('PFN_'):
            cb = HOST_CALLBACKS.get((n, nm))
            if cb:
                w('    c.patch(&s->%s, reinterpret_cast<decltype(s->%s)>(&%s));' % (nm, nm, cb))
            else:
                w('    c.patch(&s->%s, decltype(s->%s)(nullptr));' % (nm, nm))
            continue
        if m['ptr'] == 0:
            if t in structs and needs_fix.get(t):
                w('    fix_%s(c, &s->%s);' % (t, nm))
            continue
        cnt = len_for(m['len'], 's', ptr_names)
        if t == 'char' and m['ptr'] == 2:
            w('    { auto a = c.tr(s->%s); if (a) for (uint32_t i = 0; i < (uint32_t)(%s); i++) c.tr(a[i]); }' % (nm, cnt))
        elif t in structs and needs_fix.get(t):
            if m['len'] and not cnt:
                raise SystemExit('cannot count %s.%s (%s)' % (n, nm, m['len']))
            if cnt:
                w('    { auto a = c.tr(s->%s); if (a) for (uint32_t i = 0; i < (uint32_t)(%s); i++) fix_%s(c, const_cast<%s*>(&a[i])); }' % (nm, cnt, t, t))
            else:
                w('    { auto a = c.tr(s->%s); if (a) fix_%s(c, const_cast<%s*>(a)); }' % (nm, t, t))
        else:
            w('    c.tr(s->%s);' % nm)
    w('}')
    w('')


for n in emit_structs:
    struct_fixer(n)

# chain dispatcher
w('void fix_chain(VkCtx& c, const void* const* slot) {')
w('    while (slot && *slot) {')
w('        auto* b = static_cast<VkBaseOutStructure*>(c.tr_slot(slot));')
w('        if (!b) return;')
w('        switch (b->sType) {')
seen_st = set()
for n, s in structs.items():
    if n in unsupported or s['union']:
        continue
    st = next((m['values'] for m in s['members'] if m['name'] == 'sType' and m['values']), None)
    if not st or ',' in st or st in seen_st:
        continue
    seen_st.add(st)
    if needs_fix.get(n):
        w('        case %s: fix_%s(c, reinterpret_cast<%s*>(b)); break;' % (st, n, n))
    else:
        w('        case %s: break;' % st)
w('        default: c.unknown_struct(b->sType); c.patch(const_cast<const void**>(slot), static_cast<const void*>(nullptr)); return;')
w('        }')
w('        slot = reinterpret_cast<const void* const*>(&b->pNext);')
w('    }')
w('}')
w('')
w('}  // namespace')
w('')
w('void vk_fix_chain(VkCtx& c, const void* const* slot) { fix_chain(c, slot); }')
w('')

# commands
skipped = []


def cmd_supported(cmd):
    if cmd['name'] not in included or cmd['name'] in MANUAL:
        return False
    if cmd['api'] and 'vulkan' not in cmd['api'].split(','):
        return False
    for p in cmd['params']:
        t = p['type']
        if p['arr']:
            if t in structs:
                return False
            continue
        if p['ptr'] == 0:
            if t in structs:
                return False
            continue
        if p['ptr'] == 2 and not (t == 'char'):
            return False
        if t in structs and t in unsupported:
            return False
        if t == 'char' and p['ptr'] == 2:
            return False
        if t in structs and needs_fix.get(t) and p['len'] and not len_for(p['len'], 'c', set()):
            return False
        if t.startswith('PFN_') or t in ('ANativeWindow', 'AHardwareBuffer', 'HWND', 'HINSTANCE'):
            return False
        if t in ('Display', 'xcb_connection_t', 'wl_display', 'wl_surface', 'IDirectFB', 'IDirectFBSurface', 'zx_handle_t', 'GgpStreamDescriptor') or t.startswith('_screen'):
            return False
    if cmd['ret'] not in ('void', 'VkResult', 'VkBool32', 'uint32_t', 'VkDeviceAddress', 'uint64_t', 'VkDeviceSize', 'PFN_vkVoidFunction'):
        return False
    return True


gen_names = []


def emit_command(name, cmd):
    params = cmd['params']
    ptr_params = set(p['name'] for p in params if p['ptr'])
    ctypes = []
    w('void shim_%s(Machine& m, const uint64_t* a, uint64_t& ret) {' % name)
    w('    (void)ret; ArgReader r(m, 0, a, 0); VkCtx c(m);')
    for p in params:
        t, nm = p['type'], p['name']
        full = ('const ' if p['const'] else '') + t + ('*' * p['ptr'])
        ctypes.append(full)
        if nm == 'pAllocator':
            w('    const VkAllocationCallbacks* pAllocator = nullptr; (void)r.next_int();')
        elif p['ptr'] or p['arr']:
            base = ('const ' if p['const'] else '') + t
            w('    auto %s = static_cast<%s*>(host_ptr(m, r.next_int()));' % (nm, base))
        elif t == 'float':
            w('    float %s = r.next_float();' % nm)
        elif t == 'double':
            w('    double %s = r.next_double(false);' % nm)
        else:
            w('    auto %s = (%s)(uintptr_t)r.next_int();' % (nm, t))
    w('    if (vk_trace_on()) vk_trace_pre("  arguments read");')
    # fix struct arguments
    for p in params:
        t, nm = p['type'], p['name']
        if nm == 'pAllocator':
            continue
        if p['ptr'] == 1 and t in structs and needs_fix.get(t):
            cnt = len_for(p['len'], 'c', ptr_params)
            if cnt and not re.fullmatch(r'\s*1\s*', cnt):
                w('    if (%s) for (uint32_t i = 0; i < (uint32_t)(%s); i++) fix_%s(c, const_cast<%s*>(&%s[i]));' % (nm, cnt, t, t, nm))
            else:
                w('    if (%s) fix_%s(c, const_cast<%s*>(%s));' % (nm, t, t, nm))
    argnames = ', '.join(p['name'] for p in params)
    w('    static VkProc<%s> fn; if (!fn.get("%s")) { c.missing("%s"); %s return; }' % (
        'PFN_%s' % name, name, name,
        '' if cmd['ret'] == 'void' else ('ret = %s;' % ('uint64_t(uint32_t(VK_ERROR_FEATURE_NOT_PRESENT))' if cmd['ret'] == 'VkResult' else '0'))))
    w('    if (vk_trace_on()) vk_trace_pre("  fixed up, calling the driver");')
    if name == 'vkCreateDevice':
        w('    if (vk_trace_on()) vk_dump_create_device(pCreateInfo);')
    call = 'fn.f(%s)' % argnames
    if cmd['ret'] == 'void':
        w('    %s;' % call)
    elif cmd['ret'] == 'PFN_vkVoidFunction':
        w('    ret = 0; (void)%s;' % call)
    elif cmd['ret'] in ('VkResult', 'VkBool32', 'uint32_t'):
        w('    ret = uint64_t(uint32_t(%s));' % call)
    else:
        w('    ret = uint64_t(%s);' % call)
    w('}')
    w('')


w('namespace vkshim {')
w('')
for name, cmd in commands.items():
    if cmd_supported(cmd):
        emit_command(name, cmd)
        gen_names.append(name)
    elif name in included and name not in MANUAL:
        skipped.append(name)
for al, orig in aliases.items():
    if orig in commands and cmd_supported(dict(commands[orig], name=al)) and al in included:
        cmd = dict(commands[orig], name=al)
        emit_command(al, cmd)
        gen_names.append(al)
w('}  // namespace vkshim')
w('')
w('void install_vk_generated(Machine& M) {')
for n in gen_names:
    w('    M.add_shim("%s", [](Machine& m, const uint64_t* a) { uint64_t ret = 0; if (vk_trace_on()) vk_trace_pre("%s"); vkshim::shim_%s(m, a, ret); if (vk_trace_on()) vk_trace("%s", ret, a); return ret; });' % (n, n, n, n))
w('}')
w('')
w('}  // namespace gru')

open(out_path, 'w').write('\n'.join(lines) + '\n')
sys.stderr.write('commands: %d generated, %d skipped; structs needing fixup: %d, unsupported: %d\n' % (len(gen_names), len(skipped), len(emit_structs), len(unsupported & included)))
sys.stderr.write('left out: ' + ' '.join(sorted(skipped)) + '\n')
