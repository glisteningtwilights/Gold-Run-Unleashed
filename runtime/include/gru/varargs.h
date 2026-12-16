#pragma once
#include <cstring>
#include "gru/machine.h"

namespace gru {

// Reads C-variadic / va_list / jvalue[] arguments (AAPCS64).
// variant: 0 = C variadic (registers then stack), 1 = va_list pointer, 2 = jvalue[] array
struct ArgReader {
    Machine& m; int variant; const uint64_t* x; int ireg; int freg = 0; uint64_t stack, valist = 0; uint64_t jv = 0;
    ArgReader(Machine& mm, int var, const uint64_t* regs, int first) : m(mm), variant(var), x(regs), ireg(first) {
        stack = m.cpu().sp();
        if (variant == 1) valist = x[first];
        if (variant == 2) jv = x[first];
    }
    uint64_t next_int() {
        if (variant == 2) { uint64_t v = m.mem().read<uint64_t>(jv); jv += 8; return v; }
        if (variant == 1) {
            int32_t gr = m.mem().read<int32_t>(valist + 24);
            if (gr < 0) { uint64_t a = m.mem().read<uint64_t>(valist + 8) + gr; m.mem().write<int32_t>(valist + 24, gr + 8); return m.mem().read<uint64_t>(a); }
            uint64_t sp = m.mem().read<uint64_t>(valist); m.mem().write<uint64_t>(valist, sp + 8); return m.mem().read<uint64_t>(sp);
        }
        if (ireg < 8) return x[ireg++];
        uint64_t v = m.mem().read<uint64_t>(stack); stack += 8; return v;
    }
    // Non-variadic float argument (low 32 bits of a vector register, or a 4-byte stack slot).
    float next_float() {
        uint64_t bits; if (freg < 8) bits = m.cpu().vec_lo(freg++); else { bits = m.mem().read<uint64_t>(stack); stack += 8; }
        uint32_t b = uint32_t(bits); float f; std::memcpy(&f, &b, 4); return f;
    }
    double next_double(bool is_float) {
        uint64_t bits;
        if (variant == 2) { bits = m.mem().read<uint64_t>(jv); jv += 8; }
        else if (variant == 1) {
            int32_t vr = m.mem().read<int32_t>(valist + 28);
            if (vr < 0) { uint64_t a = m.mem().read<uint64_t>(valist + 16) + vr; m.mem().write<int32_t>(valist + 28, vr + 16); bits = m.mem().read<uint64_t>(a); }
            else { uint64_t sp = m.mem().read<uint64_t>(valist); m.mem().write<uint64_t>(valist, sp + 8); bits = m.mem().read<uint64_t>(sp); }
        } else if (freg < 8) bits = m.cpu().vec_lo(freg++);
        else { bits = m.mem().read<uint64_t>(stack); stack += 8; }
        if (is_float && variant == 2) { float f; uint32_t b = uint32_t(bits); std::memcpy(&f, &b, 4); return f; }
        double d; std::memcpy(&d, &bits, 8); return d;
    }
};

std::string format(Machine& m, const std::string& fmt, ArgReader& r);   // printf formatting over guest arguments

}  // namespace gru
