#include "gru/detour.h"

namespace gru {
bool detour(Machine& m, uint64_t at, const std::array<uint32_t, 4>& was, const std::string& name, Machine::Shim shim) {
    auto& mem = m.mem();
    for (int i = 0; i < 4; i++) if (mem.read<uint32_t>(at + i * 4) != was[size_t(i)]) return false;
    m.add_shim(name, std::move(shim));
    const uint64_t code = m.alloc(160, 16), data = code + 112; uint64_t c = code, d = data;
    auto put = [&](uint32_t w) { mem.write<uint32_t>(c, w); c += 4; };
    auto load = [&](uint32_t reg, uint64_t value) { mem.write<uint64_t>(d, value); put(0x58000000u | uint32_t((d - c) / 4) << 5 | reg); d += 8; };   // ldr reg, =value
    put(0xA9BB07E0u); put(0xA9010FE2u); put(0xA90217E4u); put(0xA9037BE8u); put(0xA9041FE6u);   // keep x0-x8 and the return address
    load(16, m.stub_for(name)); put(0xD63F0200u); put(0xAA0003F0u);                              // x16 = shim(...)
    put(0xA9441FE6u); put(0xA9437BE8u); put(0xA94217E4u); put(0xA9410FE2u); put(0xA8C507E0u);
    put(0xB4000070u); put(0xAA1003E0u); put(0xD65F03C0u);                                        // not 0: return it
    for (int i = 0; i < 4; i++) {   // what the jump below replaces; an address relative to the old place becomes a plain load
        const uint32_t w = was[size_t(i)];
        if ((w & 0x9F000000u) == 0x90000000u) { int64_t pages = int64_t((w >> 5 & 0x7FFFFu) << 2 | (w >> 29 & 3u)); if (pages & 0x100000) pages -= 0x200000; load(w & 31u, ((at + uint64_t(i) * 4) & ~uint64_t(0xFFF)) + uint64_t(pages * 4096)); }
        else put(w);
    }
    load(16, at + 16); put(0xD61F0200u); m.invalidate_code(code, 160);
    mem.write<uint32_t>(at, 0x58000050u); mem.write<uint32_t>(at + 4, 0xD61F0200u); mem.write<uint64_t>(at + 8, code); m.invalidate_code(at, 16);   // ldr x16, #8; br x16
    return true;
}
void set_argument(Machine& m, int index, uint64_t value) { m.mem().write<uint64_t>(m.cpu().sp() + uint64_t(index) * 8, value); }   // where the code above keeps them
}  // namespace gru
