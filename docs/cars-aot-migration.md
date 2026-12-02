# Cars AOT migration — milestone 1

Decision: Cars first, AOT only for the real game, keep existing DFDRecomp, dual DXVK. All supported builds are AOT only; no Unicorn diagnostics or fallback.

## Implemented
- CMake AOT mode includes generated units and does not build/link Unicorn.
- Build script validates symbols; generated output and game input outside repo. Hosted CI only synthetic fixture, never commercial binaries or AOT output derived from them.
- Launcher verifies exact executable SHA-256 for AOT. The synthetic fixture APK is not a Cars game APK.
- AOT stdcall callback via generated dispatch, missing functions trap. Cancellation at indirect/API boundaries.
- Select two backend libraries only if legacy is actually packaged. Older DXVK must provide Android window, custom Vulkan loader, and present-counter exports; no silent fallback.
- Mock D3D test initializes TEB.

## Next gates
1. Fix hardware golden x87 discrepancies (ALU/SSE currently pass on arm64); study pcrecomp and SwARc under MIT, test each change vs x86 reference. No copying unlicensed game code.
2. Implement AOT scheduler: preserve native call stacks across waits, guest TEBs and synchronization, no reentrant guest dispatch on same stack; synthetic CreateThread/Wait/Resume tests. Existing Unicorn scheduler does not work in AOT; CreateThread currently explicitly fails. No gameplay claim.
3. AOT private local build, no uploads. For a phone-only workflow establish a local build environment or a private self-hosted runner under owner's control; standard Android NDK host tools require a supported build host.
4. Port DXVK 1.9.2b Android WSI from pinned licensed upstream; LBM's SDL2 window handles are not ANativeWindow. Add native surface creation, loader injection, counter, and ABI tests, compile both and verify driver capabilities. Current package contains modern backend only.
5. Reach menu and race; compare Windows reference, input, audio, frame pacing, temperatures, actual backbuffer size and GPU timing. Target 30 FPS, not a promise.

## Local private build
Use the existing modern DXVK payload from a trusted build environment. Invoke android/cars-probe/build.py with --aot --private-game --config configs/cars-bringup.toml, --exe pointing outside the repository, --out outside the repository, and the SDK/NDK/graphics paths. Do not upload resulting APK or generated code. See --help.

## Scheduler milestone
Implemented stackful, serialized AOT guest threads via parked host threads; separate guest TEB/stack, real suspend state, yield at Sleep/Wait/Present, logical critical-section ownership. Synthetic smoke tests cover suspend, wake, shared memory and exit code. This does not implement instruction preemption, priority scheduling, or complete Windows semantics; compute-only loops can starve other threads. Device gameplay still unverified.

## Legacy DXVK implementation
Pinned original 1.9.2b source c8dc91f (zlib, mirror misyltoad/dxvk-native), reproducible Android WSI adaptation in android/third_party/build_legacy_dxvk.py. Uses actual ANativeWindow, selected Vulkan procedure loader and successful present count; no SDL window impersonation. CI builds legacy independently and only packages it if it compiles and exports the required symbols, then marks the dual milestone failed if legacy fails. No claim of Vulkan device compatibility until tested. The old backend still requires supported texture and shader features; Vulkan 1.1 alone is not sufficient. Reference research: LEGO Batman Android and NFSU2/NFSMW ports; no game code copied.

## Legacy build regression
CI run 46751793074 compiled and audited the AOT fixture successfully, but legacy DXVK compilation stopped at the incompatible NDK Vulkan Android header (VkFormatFeatureFlags2). Use the exact Khronos Vulkan-Headers v1.2.182 Android header matching the bundled core, preserve Apache-2.0 license, and give the legacy ELF a distinct SONAME verified by llvm-readelf. Mock D3D9 CreateWindowExA test now installs the GuestSpace mapping callback before validating guest strings. Both corrections require new CI results; x87 remains pending.

## AOT-only enforcement
The Android launcher and host runner compile generated units only. Public CI builds only a synthetic fixture, and package audits reject Unicorn symbols and dependencies. The old mixed-mode benchmark is retired; native hardware golden tests remain mandatory. Commercial input and generated outputs stay local. Gameplay remains unverified.

## Private real-game build on an ARM64 host
Public CI exports a reusable graphics SDK (DXVK headers, Android native libraries and driver assets), without any game code. The local build script can select ARM64-host LLVM tools if present. A compatible host NDK CMake toolchain, SDK build tools, JDK and recompiler are still required. This is an experimental route: the official NDK does not ship Android/Termux host tools; a community toolchain must be verified on the device. The resulting APK requires the matching local executable and game assets. Do not upload it to public CI.

## Native Bink bridge (experimental)
FFmpeg 7.1.5 pinned at 3a0867c2bfda4a4d4309ca1a8cbdc6175e67f587, LGPL-only shared libraries. Ten imported Bink stdcall entry points are routed to native HLE. The Cars-facing 32-bit structure has the first seven metadata fields; no host pointers are exposed. Supports file-backed Bink 1 video, BGRA8888 copy (surface 3, observed in Cars), frame timing, frame advance, seek by restart/decode, track 0 volume and Android AAudio PCM. Other surface formats, arbitrary sound callbacks, other Bink flags and tracks are not implemented. No DLL or movie assets are included. Real video/audio playback still requires testing with legally obtained game files; CI only verifies compilation. References: FFmpeg libavformat/bink.c and public Bink ABI documentation. No proprietary SDK code copied.
