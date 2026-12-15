# APK feasibility check: first pass (2026-12-16)

Target: 26.6.5.21458 (versioncode 202606050), `.apkm` bundle with base plus arm64-v8a and armeabi-v7a splits. Only file listings, headers and strings were inspected. No dump or extraction tool has been run yet.

## Findings

- Engine: Unity 6000.0.85f2.
- Scripting backend: IL2CPP (arm64 `libil2cpp.so` about 60 MB).
- `global-metadata.dat`: valid magic, metadata version 31, all header section ranges in bounds, strings readable. No sign of file-level encryption or obfuscation.
- `data.unity3d` has a standard UnityFS header. Contents not yet opened, so asset-level encryption is not ruled out.
- Native libraries that need a Windows answer: Burst-generated code, ozz-animation bindings (open source), and several closed libraries.
- Third-party SDKs present: AppLovin, Bugsnag, BidMachine, Google User Messaging Platform.

## Implications

- Metadata v31 needs a recent dump tool (Cpp2IL or Il2CppInspectorRedux class).
- AssetRipper needs a build with Unity 6 support.
- Burst code needs its own handling.

## Still unknown

- Whether a dump tool runs cleanly on this binary and metadata.
- Whether asset bundles are encrypted or custom-packed.
- How much startup depends on the publisher's servers.
- Which UI framework the game uses.
