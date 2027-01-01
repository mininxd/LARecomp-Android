# Xbox360XEXRecomp Android migration

Work branch: `xexrecomp-android`. The existing ReXGlue build remains on `main` until the replacement is validated.

## Delivery constraints

- Build APKs only in GitHub Actions. Download the artifact from the pushed commit, verify it, then copy it into `/sdcard/cache`.
- Local native tool builds and source checks are permitted; no local Gradle/APK build.
- Game data lives at `/sdcard/mcla` and must never be committed or uploaded to CI.

## SDK and image

- Source SDK: sibling `Xbox360XEXRecomp`, commit `e15b096` (full pin recorded in CI).
- `default.xex`: title `545407F8`, entry `821322B8`, image base `82000000`, XDK library build **6995**.
- The SDK has no exact 6995 signature set. Initial scan recovered 64/101 functions; derived layout uses 7645 as reference (33 observed fields, 7 inferred between observations, 59 inherited). These categories must remain visible.
- Independently confirmed by existing MCLA wrappers: DrawVertices `8241D230`, DrawIndexedVertices `8241D620`, SetViewport `82416540`.
- Prioritize native XDK replacements for graphics/audio and kernel services. Keep archive data external.

## Stage 1 implementation (January 1, 2027)

The approach is now a CPU migration with Android service adapters. A full Windows-runtime
port is separate unfinished work. Do not describe this as complete ReXGlue removal.

- New C++ output: android/generated/xex, 30,270 functions, all 30,094 prior entries preserved.
- 98 hook locations (97 distinct hooks), 47 existing native overrides, 246 native imports.
- ARM64 NEON port of the upstream CPU helpers under android/xex/runtime/cpu; upstream MIT license included.
- Android bridge: android/xex/xex_bridge.cpp and .h. Per-thread nested frames, scalar/vector/CR/FPSCR conversion,
  native imports and callbacks, GPU MMIO forwarded to the existing Android handler.
- CMake defaults this branch to MCLA_XEXRECOMP=ON; OFF retains baseline for comparison.
- All large RPF assets remain external. No APK has been built locally.
- Reproduction tools: tools/xex/{CMakeLists.txt,prepare.py,integrate.py}. prepare adds old entry hints and hooks;
  integrate isolates the ABI and emits adapters. Writes now preserve unchanged files and replace changed files atomically.
- Current XEX SHA-1: 03e5e2c6a5666edc79bd3b230ffaa5fcc03ef7e6.

### Verification and CI

- All 64 CPU partitions passed host syntax checks, including clean retries after atomic regeneration.
- Generated hook/image adapters and a representative wrapper partition passed checks against the pinned Android SDK headers.
- ARM64 helper and executable context conversion tests passed, including direct host-field assertions and eight FPSCR modes.
- Native CRT differential check passed **6,128 cases** against extracted generated originals: seeded inputs, upper pointer bits, guard bytes, return values, nonvolatile GPRs, overlap in both directions, equal pointers and stack scratch aliasing. CI also runs this check on Ubuntu x86 before its Android build.
- First migration commit: 8924b0f0596a66b6134928c965cf4b25babd62b6. GitHub run 53072367136 built the SDK and compiled every Android source, then failed linking MclaXexImports.
- The generator now emits an external definition for that import table. The next build includes this fix, native CRT conversion and renderer default changes. APK delivery is pending a successful run.
- Workflow: .github/workflows/apk_build.yml; artifact MCLA-arm64, APK MCLA-arm64.apk. Watch the exact pushed commit, verify the downloaded artifact, then copy it into /sdcard/cache.

### Open compatibility work

- New upstream XDK D3D9/XAudio HLE is not connected. Kernel/XAM and the existing archive helpers are native C++;
  detected XDK symbol addresses are candidates, not proof of enabled HLE.
- 6995 D3D layout has inferred/inherited fields that require validation.
- Exception continuation, setjmp/longjmp and uncommon SPR/syscall paths stop explicitly; they need a real Android implementation.
- Generated output includes 23 explicit undecoded-function stubs. Preserved entry coverage does not prove every entry has decoded executable code.
- Gameplay/performance have not been verified. A build passing cannot close those questions.

### Native XDK CRT work and real-device evidence

- Added direct native CPU memory copy 823DA950 and fill 823D9890, marked overridden before codegen.
- Differential test passes 6,128 cases against generated originals, including stack scratch aliasing.
- Recompiled with these overrides: 30,270 functions, 10,946 exact summaries. Integration regenerated atomically.
- New file android/xex/crt_memory.cpp linked by cmake/xexrecomp_android.cmake.
- Device log /sdcard/mcla/app_logs.txt: ADVAN 6781, MT6789, Mali-G57 MC2, Vulkan 1.1.177.
  This cannot use upstream Vulkan 1.3 renderer without a substantial feature-backport.
- /sdcard/mcla/diag_watchdog.txt reports thousands of pipeline skips and missing geometry.
  Changed defaults to synchronous shader creation, query async=false and wait=500ms; shadow recorder off.

### Temporary continuation files

- Host tools and checks: /tmp/mcla-xex-tools.
- Clean source SDK: /tmp/mcla-xex-sdk.
- Prepared config: /tmp/mcla-xex-config; raw generated output: /tmp/mcla-xex-generated.
- Patched SDK headers: /tmp/mcla-rex-headers/include; dependencies: /tmp/mcla-deps/{simde,spdlog,fmt}.
