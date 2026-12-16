# APK feasibility check (2026-12-16)

Target: 26.6.5.21458 (versioncode 202606050), `.apkm` bundle with base plus arm64-v8a and armeabi-v7a splits. Nothing from the APK is stored in this repo.

## Findings

- Engine: Unity 6000.0.85f2, IL2CPP (arm64 `libil2cpp.so` about 60 MB).
- `global-metadata.dat`: metadata version 31, valid header, readable strings. No encryption or obfuscation found.
- `data.unity3d` is a standard UnityFS bundle and opens without decryption: about 119,000 objects and 15 scenes. It is the only game-content bundle in the APK.
- UI is Unity uGUI with TextMeshPro.
- Shaders are not recoverable as source and will need rewriting.
- Native libraries that need a Windows answer: Burst-generated code, ozz-animation bindings, and several closed libraries.
- Ads, purchasing, analytics, backend configuration and remote images each sit in separate manager classes, which fits the planned services layer.

## Code dump check

`tools/dump-check` loads the arm64 binary and the v31 metadata with the Cpp2IL libraries.

- Loads cleanly in about 1 second.
- 10,535 types and 74,571 methods; 97.5% of methods map to code addresses.
- Main game assembly: 24,620 methods, 99.5% mapped.

## Loader surface

- `libunity.so` imports about 400 system functions (about 245 C library, 85 Android NDK, 40 threading, 20 EGL) and references about 175 Java classes.
- `libil2cpp.so` imports about 250 system functions, almost all plain C library.
- OpenGL ES, Vulkan and audio libraries are loaded at runtime rather than linked.

## Loader prototype

`tools/loader-prototype` (Python and Unicorn, throwaway) loads the arm64 `libil2cpp.so`, applies all relocations, runs its startup code with stand-ins for the C library, files and threads, and starts the runtime: 80 assemblies load, including the main game assembly, and a managed method runs through the runtime. The engine library (`libunity.so`), Java stand-ins, graphics, audio and input are not done yet.

## Decision

The project uses a loader: the original ARM64 libraries run from the player's own APK through a CPU translator, with this project's own stand-ins for the Android and Unity-engine surface. See the design spec.

## Still unknown

- CPU translator speed on real gameplay (the prototype emulator is far slower than the planned JIT).
- How much of the Java-side surface must be stood in for before the game boots.
- Whether Burst-compiled code behaves the same way.
- What startup does when the publisher's servers are unreachable.

## Engine stage (loader prototype, stage 3)

- All three libs (libil2cpp, libmain, libunity) load together; 464 libunity init functions run; both `JNI_OnLoad`s return 0x10006.
- The engine registers 60 native methods across 12 `com/unity3d/player/*` classes via RegisterNatives.
- `UnityPlayer.initJni` returns cleanly; first Java call requested: `getClassLoader`.
- Next: fill Java stand-ins, then EGL/GLES (ANGLE). The Python/Unicorn prototype has served its purpose; further work moves to the C++ loader.

The Python prototype that produced these measurements has been replaced by the C++ runtime, which reproduces them (same relocation counts, 464 libunity init functions, 60 registered natives, `initJni` first asking for `getClassLoader`) and runs `il2cpp_init` in about 1.3 s instead of 6 s.
