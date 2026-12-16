# loader-prototype

Throwaway proof of concept for the loader approach. Python plus the Unicorn CPU emulator (`pip install unicorn pyelftools`). It maps a player-supplied arm64 Android library into emulated memory, applies relocations, stands in for the C library and threads, and runs the library's code.

Result so far: the game's `libil2cpp.so` starts up, loads its metadata, initialises the runtime and runs a managed method. See `docs/apk-feasibility.md`.

The production loader will be C++ with a faster translator. This prototype exists to learn which Android surface the game needs, and is not part of any release.

    python demo_il2cpp.py <libil2cpp.so> <Data folder>

## Stage 3: engine libraries and fake Java VM

`jni.py` stands in for the JavaVM/JNIEnv. `run_engine_stage.py` loads libil2cpp, libmain and libunity, runs their init arrays (464 entries in libunity) and calls both `JNI_OnLoad`s. Result: both succeed; the engine registers 60 native methods across 12 `com/unity3d/player/*` classes (render, pause/resume, input, surface changes, etc.). These are the entry points the host must call to drive the engine.

`run_engine_init.py` additionally calls `UnityPlayer.initJni(context, 0)`. It returns cleanly and its first Java request is `Context.getClassLoader()`. Every Java call the engine makes lands in a registry (`jvm.methods`) that logs unimplemented ones, so the Java stand-ins can be filled in one call at a time.
