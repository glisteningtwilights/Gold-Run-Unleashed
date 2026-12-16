# loader-prototype

Throwaway proof of concept for the loader approach. Python plus the Unicorn CPU emulator (`pip install unicorn pyelftools`). It maps a player-supplied arm64 Android library into emulated memory, applies relocations, stands in for the C library and threads, and runs the library's code.

Result so far: the game's `libil2cpp.so` starts up, loads its metadata, initialises the runtime and runs a managed method. See `docs/apk-feasibility.md`.

The production loader will be C++ with a faster translator. This prototype exists to learn which Android surface the game needs, and is not part of any release.

    python demo_il2cpp.py <libil2cpp.so> <Data folder>
