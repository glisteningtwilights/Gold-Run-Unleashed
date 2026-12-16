// Runs a tiny hand-assembled AArch64 loop through the translator and reports speed.
#include "gru/cpu.h"
#include <chrono>
#include <cstdio>
int main() {
    static uint32_t code[] = {
        0xd2800000,  // mov x0, #0
        0xd29c2001,  // movz x1, #0xE100
        0xf2a0bea1,  // movk x1, #0x05F5, lsl #16   (x1 = 100,000,000)
        0x91000400,  // loop: add x0, x0, #1
        0xf1000421,  //       subs x1, x1, #1
        0x54ffffc1,  //       b.ne loop
        0xd4000001,  // svc #0 (halt)
    };
    gru::GuestMemory mem;
    mem.map(0x1000, reinterpret_cast<uint8_t*>(code), sizeof(code));
    auto cpu = gru::make_dynarmic_cpu(mem);
    cpu->set_pc(0x1000);
    auto t0 = std::chrono::steady_clock::now();
    cpu->run();
    double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("x0 = %llu (expected 100000000), %.2f s, ~%.0f M guest instr/s\n", (unsigned long long)cpu->reg(0), s, 300.0 / s);
    return cpu->reg(0) == 100000000 ? 0 : 1;
}
