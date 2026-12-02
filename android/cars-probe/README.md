# Cars ARM64 — modo AOT estático (revisão atual)

O APK AOT compila C++ gerado em ARM64, com DXVK Native e áudio AAudio; sem biblioteca Unicorn. Para o jogo real, o build local exige `--private-game --config configs/cars-bringup.toml --coverage /caminho/privado/cobertura.tsv`. Apenas blocos verificados de .text não gravável são gerados; destinos ausentes produzem trap explícito, sem fallback de CPU. O arquivo de cobertura deve corresponder ao PE auditado. O teste público usa somente fixture sintética. Menu, corrida e desempenho no aparelho ainda não validados. O histórico abaixo inclui revisões antigas de diagnóstico.

# Cars: sonda Android ARM64

APK de diagnóstico, ainda **não jogável**. Executa os fontes recompilados da
versão medida do Cars e mostra o trap real. Não inclui o executável, assets ou
um teste do triângulo. A seleção do PE usa o seletor de documentos do Android,
com verificação de tamanho e SHA-256 antes da execução. O processo `:cars`
separa a execução nativa da Activity que seleciona o arquivo.

O backend desta sonda não desenha o jogo: alcançar uma janela interrompe a
execução com uma mensagem explícita. O x87 atual exige host Linux x86-64 com
`long double` de 80 bits; no Android ARM64 sua primeira operação produz um
trap explícito. Não há substituição por resultados simulados.

## Compilação privada no Linux

Requer CMake, NDK r28c, Android SDK 35, Build Tools 35 e JDK. Compile primeiro
o recompilador de PC com o CMake da raiz. Mantenha `--out` fora do repositório.

```bash
python3 android/cars-probe/build.py \
  --exe /caminho/privado/Cars.exe \
  --recompiler /caminho/CarsRecomp/build/carsrecomp \
  --ndk /caminho/android-ndk-r28c \
  --build-tools /caminho/sdk/build-tools/35.0.0 \
  --android-jar /caminho/sdk/platforms/android-35/android.jar \
  --out /caminho/privado/cars-apk
```

Pode-se fornecer `--ecj /caminho/ecj.jar` como alternativa ao `javac`.
O script mantém uma chave de desenvolvimento em `--out/debug.jks`; preserve-a
para instalar novas builds sobre a anterior. Não publique essa chave nem os
arquivos gerados pelo script.

Validação efetuada: compilação NDK ARM64, manifesto/API/ABI, integridade ZIP,
assinatura APK e alinhamento de 16 KiB. Instalação e execução em aparelho ainda
dependem de validação no dispositivo.

## v0.22: DXVK Native integration
The local game launcher now builds against real DXVK Native headers and packages DXVK 3.1.1, Android WSI patches, libadrenotools and the two pinned Turnip builds. System Vulkan remains selectable. The custom driver loader follows the existing Cars PoC and the KGSL check used by Strato; driver selection follows PistonPort's vendor separation. MoonfallCurse's driver-quirk policy informs the Gen8-only opt-in. No PanVK custom loading is claimed. The original PE runs through Unicorn; this is not yet a native recompilation or complete D3D9 guest ABI. Missing calls still stop explicitly. The APK workflow uses a synthetic fixture and includes no game data.

The Android DXVK build additionally routes device state, transforms, sampler state, shader constants, SM2/3 shaders, vertex declarations, 2D textures, and full-level texture/surface locks to the real D3D9 backend. Partial locks, unsupported resources, and missing COM slots remain explicit errors. Guest shadow storage is bounded (16 MiB arena); not production-ready for arbitrary assets.

Mali: EGL renderer detection separates Turnip and PanVK. PanVK Kbase RC3 lowmem is pinned to the PanProbe release manifest SHA-256. Direct ICD loading follows PanProbe's vkinfo loader, checks /dev/mali0 and both Android WSI extensions before passing its entry point to DXVK. Experimental: not tested in Cars on Mali. Sources: https://github.com/zenithblue-oss/panvk-kbase-android and https://github.com/zenithblue-oss/panprobe .

## v0.23
On-device v0.22 log: successful CreateDevice on Adreno 610, 640x480 A8R8G8B8 + D24S8, followed by missing slot 21. Route SetGammaRamp/GetGammaRamp using the 1536-byte x86 layout and correct void stdcall stack cleanup. Additional real DXVK surface, reset, cursor and status methods are implemented; unsupported slots still trap. No rendered Cars frame verified yet.

## v0.24: audio absence contract
The v0.23 phone log confirms two Vulkan Presents after a black Clear, successful Reset and subsequent D3D9 buffer calls. The first unresolved API is dsound.dll ordinal 11 (DirectSoundCreate8). Both named and ordinal imports now return the documented DSERR_NODRIVER with a cleared output pointer, rather than aborting the runtime or simulating a working audio device. The game may accept muted mode or may reject the HRESULT; actual Android audio playback is not implemented. Reset logs distinguish guest-requested dimensions from the DXVK-resolved dimensions (previous log showed 2288x608). No forced size change until the cause is established.

## v0.25 Android audio
v0.24 on device stopped after DSERR_NODRIVER with Unsupported sound configuration. Android now opens a real shared stereo PCM16 AAudio stream and exposes DirectSound8/Buffer COM methods for mono/stereo PCM8/16 buffers, lock/unlock, playback, loop, position, frequency, gain and pan. Callback reads only host-owned PCM. Unsupported 3D, FX, hardware allocation, notifications and primary direct-write mode remain incomplete. No audio playback or Cars menu confirmed on device yet. Linux synthetic no-driver test remains unchanged.

## v0.26: cooperative guest threads
v0.25 device log confirms AAudio start=0 and DirectSound8 factory; first unresolved import CreateThread. Single Unicorn engine now time-slices actual x86 thread contexts with separate TEB/TLS and bounded stacks. Waits retry their HLE call, sleep yields, critical sections check guest ownership, thread handles signal on return/ExitThread. Priority adjusts instruction quantum. No host-parallel guest execution, SEH, blocking nested callbacks, full Windows scheduling, or real menu validated yet. Audio buffer requests now log before validation.

## v0.27: startup throughput and primary audio
The v0.26 device trace contained 729601 lines (104816996 bytes), dominated by 717310 GetLastError/SetLastError/TlsGetValue calls. These now batch through their existing real HLE handlers without full x87/SSE register transfer or executable-cache invalidation per call; other handlers retain conservative cache invalidation. API trace sampling and five-second thread/heap/present counters replace per-call spam. Primary DirectSound buffer flags 0x91 previously rejected: primary CTRL3D now supports a validated listener COM interface and primary gain affects the stereo mixer. Secondary positional 3D/FX remains unsupported. The device log showed texture upload and ongoing allocations but no menu or audible output; no claim that this build completes initialization.

## v0.28: indexed Win32 heap
Device v0.27: 88,046 bytes, 963 lines, two initial presents, primary audio listener created; worker remained CREATE_SUSPENDED, main continued asset loads. 20,766 live heap blocks at last sample. Replace linear gap scan with best-fit size/address indexes and address coalescing, track per-heap capacity, support resize/destroy/environment/thread allocation via same indexes. Android heap address range increased from 32 to 256 MiB (demand paged, not committed upfront). Diagnostic export available while execution continues. No forced resume or fake presents/audio; actual menu unverified.

## v0.29: first scene / buffer lock
Device v0.28 reached BeginScene, SetTexture, VertexBuffer::Lock, then guest null write EIP 0x00674962. Exact failed Lock flags and HRESULT were absent from log, so cause is not proven. The bridge now acquires real native VB/IB locks before returning success, accepts common documented lock flags (including NOSYSLOCK), preserves readable content and respects READONLY, logs args and actual result, releases outstanding native locks at teardown. DuplicateHandle now supports the scheduler's current-thread pseudohandle; error diagnostics identify actual faulting thread. Regression mock exercises native failure, discard+NOSYSLOCK and read-only writes. No first drawn frame or audio playback yet confirmed.

## v0.30: real D3D9 queries
Device v0.29 displayed the original Cars loading screen, completed 223 Vulkan presents, then trapped at IDirect3DDevice9 slot 118 (CreateQuery). Add native DXVK CreateQuery support including null-output feature probe, query COM lifetime, GetDevice/GetType/GetDataSize/Issue/GetData. Preserve S_FALSE, failures and actual query output. Sample repeated D3D calls to avoid rendering log growth. Original loading screen confirmed; main menu, gameplay and audible audio not yet verified. Query QueryInterface remains explicitly unimplemented. CPU still uses Unicorn; no claim of fully native CPU recompilation.

## v0.31: thermal protection and render pacing
Device v0.30 passed CreateQuery type 9, continued loading and reached 4,525 guest presents before surface-lost and repeated native-window-in-use errors. Exporting via a document-picker while running was unsafe. Runtime now checks atomic lifecycle cancellation at each Unicorn batch and before Present; surface destruction/backgrounding requests stop, and export stops the runtime before opening the picker. Android severe thermal status also requests stop. Cooperative post-Present 50 ms yield limits the guest renderer to at most 20 FPS without blocking other guest threads or reducing texture resolution. GetTickCount/timeGetTime join safe read-only fast HLE batch. Device trace still shows millions of TLS calls and continued asset loading; menu and audio are unconfirmed. This is a conservative diagnostic cap, not a final performance fix; thermal protection depends on Android reporting status, and a blocked native driver call may delay cancellation.

## v0.32
v0.31: 1784 actual Vulkan presents, crash at 0x006a118e while populating DirectSound buffers, last shadow near 0x10fe2c54 at end of 16 MiB shared arena. Audio lock storage now transient in indexed process heap, released at Unlock/Release, 96 MiB host PCM budget, up to 1024 objects. Mixer visits only active voices per callback. Batch vetted Win32 heap handlers without repeated cache invalidation; fullscreen immersive landscape, fixed 960x540 surface scaled to screen, real DXVK present FPS, Xbox-style multitouch overlay sending PC DirectInput scan codes. Adaptive render deadline 30 FPS/15 FPS at moderate thermal status, severe stops. Keyboard mapping based on PC Cars 2006 defaults; actual interaction and gameplay remain to be validated on device. No XInput emulation or analog steering, no audio 3D secondary support, no guarantee of performance increase.

## v0.33 — dual diagnostic backend and optional Bink
Device v0.32 reached 4073 guest presents, completed loading thread tid 16, then stopped at binkw32.dll!_BinkSetSoundSystem@8. Bink sound initialization and movie open now report explicit unavailable/NULL, using the documented stdcall ABI; null close is safe, invalid non-null close and unsupported decoding operations still trap. This is an intentional no-cinematics diagnostic mode, not video decoding. Progress depends on whether Cars handles the failure. Gameplay sound remains the existing DirectSound/AAudio mixer. Legacy DXVK build and AOT synthetic build passed CI run 46752994964; package both graphics backends in the diagnostic APK as well, rather than only the synthetic APK. No game binaries or proprietary assets included. Actual menu, racing and AOT game performance remain unverified.

## v0.34 lifecycle
v0.33 exited with reason 21 while loading, not a Vulkan device loss and not the thermal stop (23). Keep screen on during execution; Android API 34+ SurfaceView follows attachment. Temporarily hidden activity pauses guest CPU at runtime checkpoints rather than aborting. Actual surface loss stops safely (24), activity destroy 25, finish 21, export 22, severe thermal 23. Moderate thermal status adds 2ms cooling intervals after 8ms active time at CPU checkpoints, in addition to frame pacing. No claim of device temperature or FPS improvement until measured. Older Android may still destroy the surface when hidden. No automatic recreation after actual surface loss; relaunch required.

## v0.35: driver inode reuse
Device v0.34 enumerated the expected Turnip Gen8 but failed strict mapping isolation because both current and deleted freedreno libraries appeared in /proc/self/maps. prepareDriver previously replaced every packaged file on every launch. Reuse byte-identical installed files after SHA-256 verification; verify temporary extraction before atomic rename and refuse to replace a mapped driver. Dedicated :cars process exits after the native runtime and activity are finished/destroyed to avoid reusing stale linker namespaces across game launches. Do not disable the strict mapping check. User can force-stop v0.34 and relaunch as a temporary workaround; actual fix and both DXVK paths require device validation.

## v0.36: legacy state cache
v0.35 confirmed Turnip Gen8 driver isolation and enumerated the legacy D3D9 device. The run stopped inside CreateDevice after 'Creating new state cache file', before 'Using compiler threads'. Legacy DXVK defaults to a relative cache filename and calls std::filesystem::create_directories with an empty path if creation fails. Provide a writable private per-backend/driver cache path, disable disk state cache only if unavailable, use non-throwing directory creation, catch and log CreateDevice exceptions within the legacy DSO, and mark Vulkan device / D3D9 device / swapchain stages. This fixes a concrete exception path; the exact runtime exception and on-device success are not yet verified. No proprietary files included.
