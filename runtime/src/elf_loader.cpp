#include "gru/elf_loader.h"
#include <cstring>

namespace gru {
namespace {
constexpr uint16_t EM_AARCH64 = 183;
constexpr uint32_t PT_LOAD = 1, PT_DYNAMIC = 2;
constexpr int64_t DT_NULL = 0, DT_NEEDED = 1, DT_HASH = 4, DT_STRTAB = 5, DT_SYMTAB = 6, DT_RELA = 7, DT_RELASZ = 8,
                  DT_INIT_ARRAY = 25, DT_INIT_ARRAYSZ = 27, DT_JMPREL = 23, DT_PLTRELSZ = 2, DT_GNU_HASH = 0x6ffffef5;
constexpr uint32_t R_RELATIVE = 1027, R_ABS64 = 257, R_GLOB_DAT = 1025, R_JUMP_SLOT = 1026;

struct Ehdr { uint8_t ident[16]; uint16_t type, machine; uint32_t version; uint64_t entry, phoff, shoff; uint32_t flags;
              uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx; };
struct Phdr { uint32_t type, flags; uint64_t offset, vaddr, paddr, filesz, memsz, align; };
struct Dyn { int64_t tag; uint64_t val; };
struct Sym { uint32_t name; uint8_t info, other; uint16_t shndx; uint64_t value, size; };
struct Rela { uint64_t offset; uint64_t info; int64_t addend; };

template <class T> T rd(const std::vector<uint8_t>& v, uint64_t off) {
    T t{}; if (off + sizeof(T) <= v.size()) std::memcpy(&t, v.data() + off, sizeof(T)); return t;
}
}  // namespace

bool load_elf(const std::vector<uint8_t>& f, const std::string& name, uint64_t base, ElfImage& out, std::string& err) {
    if (f.size() < sizeof(Ehdr) || std::memcmp(f.data(), "\x7f" "ELF", 4) != 0) { err = "not an ELF file"; return false; }
    auto eh = rd<Ehdr>(f, 0);
    if (eh.machine != EM_AARCH64 || eh.ident[4] != 2) { err = "not a 64-bit AArch64 ELF"; return false; }

    uint64_t top = 0, dyn_vaddr = 0; bool have_dyn = false;
    for (int i = 0; i < eh.phnum; i++) {
        auto ph = rd<Phdr>(f, eh.phoff + uint64_t(i) * eh.phentsize);
        if (ph.type == PT_LOAD) top = std::max(top, ph.vaddr + ph.memsz);
        if (ph.type == PT_DYNAMIC) { dyn_vaddr = ph.vaddr; have_dyn = true; }
    }
    if (!top || !have_dyn) { err = "no loadable segments or dynamic section"; return false; }
    out = {}; out.phoff = eh.phoff; out.phnum = eh.phnum; out.name = name; out.base = base; out.memory.assign((top + 0xfff) & ~0xfffull, 0);
    for (int i = 0; i < eh.phnum; i++) {
        auto ph = rd<Phdr>(f, eh.phoff + uint64_t(i) * eh.phentsize);
        if (ph.type != PT_LOAD) continue;
        if (ph.offset + ph.filesz > f.size()) { err = "segment outside file"; return false; }
        std::memcpy(out.memory.data() + ph.vaddr, f.data() + ph.offset, ph.filesz);
    }
    auto& mem = out.memory;
    auto mrd = [&](uint64_t a) { return rd<uint64_t>(mem, a); };
    uint64_t strtab = 0, symtab = 0, rela = 0, relasz = 0, jmprel = 0, pltrelsz = 0, init = 0, initsz = 0, gnuhash = 0, hash = 0;
    std::vector<uint64_t> needed_off;
    for (uint64_t p = dyn_vaddr;; p += sizeof(Dyn)) {
        auto d = rd<Dyn>(mem, p);
        switch (d.tag) {
            case DT_NEEDED: needed_off.push_back(d.val); break;
            case DT_STRTAB: strtab = d.val; break; case DT_SYMTAB: symtab = d.val; break;
            case DT_RELA: rela = d.val; break; case DT_RELASZ: relasz = d.val; break;
            case DT_JMPREL: jmprel = d.val; break; case DT_PLTRELSZ: pltrelsz = d.val; break;
            case DT_INIT_ARRAY: init = d.val; break; case DT_INIT_ARRAYSZ: initsz = d.val; break;
            case DT_GNU_HASH: gnuhash = d.val; break; case DT_HASH: hash = d.val; break;
        }
        if (d.tag == DT_NULL || p + sizeof(Dyn) >= mem.size()) break;
    }
    auto str = [&](uint64_t off) { return std::string(reinterpret_cast<const char*>(mem.data() + strtab + off)); };
    for (auto o : needed_off) out.needed.push_back(str(o));

    // Symbol count: from DT_HASH nchain, else derived from the GNU hash table.
    uint64_t nsyms = 0;
    if (hash) nsyms = rd<uint32_t>(mem, hash + 4);
    else if (gnuhash) {
        uint32_t nb = rd<uint32_t>(mem, gnuhash), symoff = rd<uint32_t>(mem, gnuhash + 4), bloom = rd<uint32_t>(mem, gnuhash + 8);
        uint64_t buckets = gnuhash + 16 + uint64_t(bloom) * 8, chain = buckets + uint64_t(nb) * 4; uint32_t last = 0;
        for (uint32_t i = 0; i < nb; i++) last = std::max(last, rd<uint32_t>(mem, buckets + i * 4ull));
        if (last >= symoff) { while (!(rd<uint32_t>(mem, chain + (last - symoff) * 4ull) & 1)) last++; nsyms = last + 1; } else nsyms = symoff;
    }
    for (uint64_t i = 1; i < nsyms; i++) {
        auto s = rd<Sym>(mem, symtab + i * sizeof(Sym));
        std::string n = str(s.name);
        if (s.shndx == 0) out.undefined.push_back(n);
        else if ((s.info >> 4) != 0 && !n.empty()) out.exports[n] = base + s.value;
    }
    auto apply = [&](uint64_t tab, uint64_t size) {
        for (uint64_t o = 0; o + sizeof(Rela) <= size; o += sizeof(Rela)) {
            auto r = rd<Rela>(mem, tab + o); uint32_t type = uint32_t(r.info), si = uint32_t(r.info >> 32);
            if (type == R_RELATIVE) { uint64_t v = base + r.addend; std::memcpy(mem.data() + r.offset, &v, 8); out.relative_relocs++; continue; }
            if (type != R_ABS64 && type != R_GLOB_DAT && type != R_JUMP_SLOT) continue;
            auto s = rd<Sym>(mem, symtab + uint64_t(si) * sizeof(Sym));
            if (s.shndx != 0) { uint64_t v = base + s.value + (type == R_ABS64 ? r.addend : 0); std::memcpy(mem.data() + r.offset, &v, 8); }
            else out.import_relocs.push_back({r.offset, str(s.name), r.addend, type});
        }
    };
    apply(rela, relasz); apply(jmprel, pltrelsz);
    for (uint64_t i = 0; i < initsz / 8; i++) out.init_array.push_back(mrd(init + i * 8));
    return true;
}

}  // namespace gru
