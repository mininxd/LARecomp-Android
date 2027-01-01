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

## Progress

- Built native `xex_recomp` and `xex_symbols` in `/tmp/mcla-xex-tools` (host tools only).
- Scanned the supplied XEX; report and initial configuration are in `/tmp/mcla-xex-tools`.
- Clean SDK working copy for Android changes: `/tmp/mcla-xex-sdk`.
- Android host port, regenerated code, CI validation, and APK delivery are in progress.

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

### Verification and continuation

- ARM64 helper test built and passed on the local ARM64 host: /tmp/mcla-xex-tools/arm64-test.
- Bridge syntax check passed against the pinned, Android-patched SDK headers with clang++-19 and libc++.
- All generated CPU partition syntax checks are running, log /tmp/mcla-xex-tools/all-syntax.log.
  Partitions 43/44 saw SIGBUS while the first integration script rewrote mapped inputs; repeat those after the checks settle.
- Generated interop syntax checks are running, log /tmp/mcla-xex-tools/interop-generated.log.
- Context round-trip test building, log /tmp/mcla-xex-tools/context-test.log; add the direct host-field checks before its final run.
- Temporary pinned patched SDK headers: /tmp/mcla-rex-headers/include. Dependencies at /tmp/mcla-deps/{simde,spdlog,fmt}.
- Original XEXRecomp output /tmp/mcla-xex-generated; prepared config /tmp/mcla-xex-config.
- GitHub workflow enables pushes on xexrecomp-android and removes unsolicited Discord notifications.
- No migration commit or push yet. Finish verification, push, monitor matching Actions run, verify and copy APK into /sdcard/cache.

### Open compatibility work

- New upstream XDK D3D9/XAudio HLE is not connected. Kernel/XAM and the existing archive helpers are native C++;
  detected XDK symbol addresses are candidates, not proof of enabled HLE.
- 6995 D3D layout has inferred/inherited fields that require validation.
- Exception continuation, setjmp/longjmp and uncommon SPR/syscall paths stop explicitly; they need a real Android implementation.
- Gameplay/performance have not been verified. A build passing cannot close those questions.

### Latest verification

- Initial pass finished: 62 CPU partitions passed. The two SIGBUS cases are being retried after atomic regeneration.
- Generated hook adapters, image mappings, and a representative wrapper partition passed syntax checks.
- First executable context test passed (all GPR/FPR/vector/CR state and 8 FPSCR modes); final rerun includes direct host-field assertions.
- Helpers test continues to pass. All checks so far are native host checks, not APK builds.

### Ready for first CI build

- All 64 CPU partition syntax checks passed, including the clean retries of 43/44.
- Native ARM64 helpers and final executable context tests passed; direct host-field assertions included.
- Hook/image/representative adapter source checks passed against the patched SDK headers.
- The effective-address displacement macro now wraps to 32 bits without relying on Windows-only edge mappings.
- Final diff checks and branch push follow. APK delivery and gameplay remain unverified.
