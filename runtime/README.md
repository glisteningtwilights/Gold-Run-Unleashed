# runtime

The C++ loader that runs the player's own game libraries on Windows.

Status: started. `src/elf_loader.cpp` maps an AArch64 shared object, applies relocations and reports imports, exports and init functions. `tests/elf_check.cpp` is a dev check that prints a summary for a library you give it.

Build (any platform with CMake and a C++20 compiler): `cmake -S . -B build && cmake --build build`

Next: CPU translator interface, libc and Java stand-ins, graphics.
