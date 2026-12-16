# runtime

The C++ loader that runs the player's own game libraries on Windows.

| Piece | File |
|---|---|
| ELF mapper (relocations, imports, exports, init functions) | `src/elf_loader.cpp` |
| CPU translator interface | `include/gru/cpu.h` |
| Dynarmic backend (0BSD, fetched by CMake at configure time, pinned commit, never vendored) | `src/dynarmic_cpu.cpp` |
| Guest memory regions | `include/gru/guest_memory.h` |
| Machine: memory map, import stubs, svc dispatch, cooperative guest threads | `src/machine.cpp` |
| libc, file and thread/sync stand-ins | `src/libc_shims.cpp`, `src/file_shims.cpp`, `src/thread_shims.cpp` |
| Java VM stand-in (JNIEnv/JavaVM tables, handles, method registry) | `src/jni.cpp` |
| Dev checks | `tests/elf_check.cpp` (summarise a library), `tests/cpu_smoke.cpp` (translator speed test), `tests/init_check.cpp` (runs libil2cpp init + `il2cpp_init` from your own extracted libs) |

Build (CMake, Ninja or Visual Studio, C++20; Boost headers needed by Dynarmic): `cmake -S . -B build && cmake --build build`

Measured: the translator runs about 1.2 billion guest instructions per second on a simple loop, which is the speed class needed for real-time play.

Status: `il2cpp_init` succeeds through the translator (it took ~6 s in the Python prototype).

The engine libraries load, both `JNI_OnLoad`s run (60 native methods registered) and `UnityPlayer.initJni` returns. Its first request is `Context.getClassLoader()`.

Next: Java stand-ins, then graphics.
