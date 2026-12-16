# runtime

The C++ loader that runs the player's own game libraries on Windows.

| Piece | File |
|---|---|
| ELF mapper (relocations, imports, exports, init functions) | `src/elf_loader.cpp` |
| CPU translator interface | `include/gru/cpu.h` |
| Dynarmic backend (0BSD, fetched by CMake at configure time, pinned commit, never vendored) | `src/dynarmic_cpu.cpp` |
| Guest memory regions | `include/gru/guest_memory.h` |
| Dev checks | `tests/elf_check.cpp` (summarise a library), `tests/cpu_smoke.cpp` (translator speed test) |

Build (CMake, Ninja or Visual Studio, C++20; Boost headers needed by Dynarmic): `cmake -S . -B build && cmake --build build`

Measured: the translator runs about 1.2 billion guest instructions per second on a simple loop, which is the speed class needed for real-time play.

Next: libc and Java stand-ins, then run `il2cpp_init` through the translator.
