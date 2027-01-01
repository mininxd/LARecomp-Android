# Xbox360XEXRecomp Android migration

Work branch: `main`. The Xbox360XEXRecomp CPU migration and Android renderer changes are integrated here; earlier branch deliveries below are historical.

## Delivery constraints

- Build APKs only in GitHub Actions. Download the artifact from the pushed commit, verify it, then copy it into `/sdcard/cache`.
- Local native tool builds and source checks are permitted; no local Gradle/APK build.
- Keep the original release version, 0.1.68 (code 68); CPU/performance builds must not increment it.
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
- 99 hook locations (98 distinct hooks), 47 existing native overrides, 246 native imports.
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
- The generator now emits an external definition for that import table. Commit c14ec20f57b601bc136643f66f512ecf8a353965 passed GitHub run 53078175904 with this fix, native CRT conversion and renderer default changes.
- Workflow: .github/workflows/apk_build.yml; artifact MCLA-arm64, APK MCLA-arm64.apk. CI passed native differential tests, the release APK build, signature verification and 16 KB alignment verification.

### Open compatibility work

- New upstream XDK D3D9/XAudio HLE is not connected. Kernel/XAM and the existing archive helpers are native C++;
  detected XDK symbol addresses are candidates, not proof of enabled HLE.
- 6995 D3D layout has inferred/inherited fields that require validation.
- Exception continuation, setjmp/longjmp and uncommon SPR/syscall paths stop explicitly; they need a real Android implementation.
- Static audit of all 23 undecoded-function stubs identifies switch-table bases introduced by heuristic entries in android/config/code_referenced.toml. Each table is built in r12 at A-24/A-20 and dispatched by bcctr at A-4; old bodies misdecode pointer words as lwz. Neither old nor new CPU output directly calls these stubs. Example: table 8226B5A4 in android/generated/xex/ppc_recomp.11.cpp and old mcla_recomp.50.cpp. No missing executable function was established within this set; runtime indirect behavior remains untested.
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

### Delivered APK (January 1, 2027)

- Successful code commit: c14ec20f57b601bc136643f66f512ecf8a353965 on xexrecomp-android.
- GitHub run: 53078175904; artifact ID: 18377002537.
- Run URL: https://github.com/mininxd/LARecomp-Android/actions/runs/53078175904.
- Artifact archive SHA-256: 8d70d54c744f481fc68f54cec0538152b4b4102946d1e0cd8c1f109d98e85686 (matched GitHub metadata).
- Copied APK: /sdcard/cache/MCLA-arm64.apk (38613718 bytes).
- APK SHA-256: 287ff849bc33b0ee8902c2f24c06e5d9b580b55ccadde9f098f49dff253178ee (destination verified).
- Delivery time: 2027-01-01T03:07:21.464614+00:00.
- Downloaded archive and APK ZIP integrity checks passed; every packaged native library was verified as ARM64 ELF.
- This follow-up records delivery only; the APK corresponds to the code commit above. No APK was built locally, installed, or gameplay-tested.

### Android no-AA and bridge performance follow-up (January 1, 2027)

- The supplied newer app log confirms Xbox360XEXRecomp e15b096 was selected. It does not establish an FPS improvement or complete gameplay compatibility.
- Those logs show AA set off while some tiled menu/world passes still request 4x MSAA, fall back to 100% scene resolution, and present near 3.8 FPS. The renderer-wide mode did not cover those per-pass requests.
- Added a hook at 8217A5B8, before BeginTiledRendering's first sample-count comparison. With AA off it changes the pass's 2x/4x request to 1x before tile dimensions/count, cache keys and paired colour/depth surfaces are calculated. The applied mode is latched at startup/swap, preserving the existing mode-change settling. No GPU register layout is changed after a surface is created.
- Android startup explicitly disables swap FXAA and temporal AA alongside the existing AA-off preset. This needs device verification; single-sampled passes may still encounter other dynamic-resolution exclusions.
- Removed full PPC/XEX context conversion from 13 audited no-argument hooks, including the GPU fence polling hook. Native imports, callbacks and register-dependent hooks retain full state conversion.
- Regenerated the affected CPU partition and adapters from the supplied image. Hook tests execute generated bool/void adapters, verify untouched context bytes and fallback synchronization, and exercise the actual no-MSAA hook with AA enabled/disabled and 1x/2x/4x requests. The affected CPU partition and Android adapters passed host syntax checks against the pinned SDK headers.
- Geometry overlay values now average submissions per recorded present. Frame-log draws/vertices/triangles share one interval; shader lifetime and shader interval totals are labeled separately. Vertices are neither capped nor dropped.
- Focused metrics tests pass, including zero presents and reset recovery. The broader existing D3D9 host test cannot pass as checked in: duplicate a1 declarations prevent compilation; a temporary local rename exposed the older intercept-table count assertion at suite 22. The temporary unrelated test edit was restored.
- The original run-68 APK manifest was downloaded and checked: versionName 0.1.68, versionCode 68. The workflow now holds both values fixed instead of the migration's 0.2 suffix/run-number changes.
- Commit fd832b4e676ef780f0c1aab135d19ad5b511f319 passed GitHub run 53082241261. Its APK was downloaded, signature/manifest and native-library alignment checked, then copied to /sdcard/cache/MCLA-arm64.apk. SHA-256: 899026c42f43e56b0f26b7df205c8b98a9c7fe9ed8db632dffeae035a71de220. A later delivery below supersedes it when present.


### Additional lag audit and GPU recording follow-up (January 1, 2027)

- The recorded steady-state present rate is around 3.8 FPS. GPU timestamp intervals average about 91–92 ms per measured submission; they measure device execution elapsed time, not the duration of the CPU queue-submit call. Fence and handoff numbers in the five-second reports are interval totals.
- First-use graphics pipeline creation also stalls for hundreds of milliseconds in the supplied logs. Existing synchronous creation avoids the missing geometry seen with skipped pipelines; cache persistence is already enabled. This follow-up does not re-enable draw skipping.
- Sampled draw stages attribute about 35% to the combined texture-request/render-target stage in one steady-state interval. This does not isolate decompression, uploads, or render-target work. The active renderer uses GPU compute for ordinary BCn loads; optimizing the disabled shadow recorder's CPU decoder would not address that path.
- Found a separate CPU recording bottleneck: GPU timer begin/end used the generic external-callback command, marking every measured submission for serial recording. Added a typed deferred timestamp command so otherwise eligible submissions can use the existing command-recording workers. Arbitrary external callbacks still require serial recording.
- Timestamp query reset/write order, per-submission slot ownership, completion checks, valid-bit arithmetic and pool destruction order are preserved. This changes host command recording eligibility; its effect on device FPS still needs a new device run.
- Added a host regression check that compiles the actual patched deferred-command implementation and exercises timestamp ordering/arguments, transferred streams, hoisted commands, and serial callback classification with mocked Vulkan entry points.

### Main delivery and automatic culling (January 1, 2027)

- Main commit 628fa7394f9868651136720732f519566543b537 passed GitHub run 53084609895. Its APK was downloaded and copied to /sdcard/cache/MCLA-arm64.apk; SHA-256: 44ad694110aab01f23d09db4733e32dbac66174a095284d04d7e867bae94fe13. Version 0.1.68/code 68 and the original signing certificate were verified. The following changes supersede that build when their CI delivery is recorded below.
- Restored the original successful-build Discord notification in .github/workflows/apk_build.yml using secrets.DISCORD_WEBHOOK. CPU migration commit 8924b0f05 had removed it. The notification follows artifact upload and links the build run and APK.
- Added automatic depth-never draw rejection before submission/pipeline/upload work, preserving stencil, shader exports and active visibility queries. Solid clipped triangles with disjoint host viewport/scissor bounds are rejected before vertex submission. Logs report depth_never and vp_scissor counts; these checks do not assume object bounds.
- Android automatically backface-culls solid opaque main-scene triangles with ordinary vertex shaders, depth writes and unblended colour. Existing guest cull modes and winding stay intact. Menus, reflection/shadow phases, translucent/cutout geometry, special vertex shaders, stencil, shader side effects and visibility-query geometry are excluded. This is an aggressive scene policy: intentionally double-sided opaque meshes may lose their back surfaces. No new culling setting or toggle is added.
- Positive occlusion-query results remain positive when normalizing render scale, with overflow-safe rounding. This preserves the game's existing visibility decisions; it does not introduce a new object-level occlusion system.
- Android automatically uses Vulkan dynamic rendering whenever the device exposes the feature, consistently across render passes, graphics pipelines, HDR restore and transfer pipelines. There is no Android toggle gate. Devices without the feature retain the required render-pass path; the supplied Mali-G57 MC2 driver reports dynamicRendering=no.
- Fixed dynamic scene resolution's first-surface latch: a rejected auxiliary surface can no longer prevent a later matching scene surface from being scaled. Single-sampled scene draws and resolves use the same squeeze/stretch policy. Unsupported 2x/4x resolves stay full-size; the existing no-AA guest hook selects 1x before tiled surface allocation.
- Focused host checks exercise automatic backface state/phase handling, early draw rejection, occlusion normalization, scene selection/squeeze/stretch, all six dynamic-rendering selections, and deferred timestamps. CI runs these against the patched SDK before building the APK. No APK is built locally. Device FPS, cull savings and visual effects still require a new gameplay run.

### Automatic culling APK delivered (January 1, 2027)

- Main code commit: 9c212d917cfef32bf5bb2052dd2c80978fd0e9f4.
- GitHub run 53089976181 succeeded, including all native checks, the patched SDK and APK builds, alignment/signature verification, artifact upload, and the restored Discord notification step.
- Run URL: https://github.com/mininxd/LARecomp-Android/actions/runs/53089976181. Artifact ID: 18382431555.
- Downloaded artifact archive SHA-256: cf0e9ded2e42383279700db18fffc133fa25bffe6855c04bf4f64198e16f908f (matched GitHub metadata).
- Copied APK: /sdcard/cache/MCLA-arm64.apk (38621018 bytes), verified at 2027-01-01T05:34:14.693823+00:00.
- APK SHA-256: dbb90ae0edacfb7dac00fc07d8198cbdf3f632ba094b6301be7d618196934316 (destination verified).
- Version remains 0.1.68/code 68. APK signature matches the original release certificate; ZIP integrity, ARM64 native libraries, and stored-entry alignment checks passed.
- This receipt records delivery of the code commit above. The APK was built only in GitHub Actions; gameplay and FPS remain unverified.

### Pause-map draw distance (January 1, 2027)

- Latest supplied logs reach 1.842 million submitted vertices and about 3,484 draws per present, with the main scene already at 20% resolution and 1x MSAA. Lower resolution alone does not reduce those geometry submissions.
- Pause detection now reads the exact PAUSEMOVIE entry's enabled/suspended flags, matching the UI manager's own update conditions. It has no timeout or new option and is evaluated again for each view/frame, so low FPS cannot expire the pause signal.
- At 822C08C4 the main camera's temporary far clip is limited to 10 game world units while paused, before either perspective or orthographic projection and CPU-frustum construction. If the incoming near plane would meet/exceed the cap, it is temporarily reduced to 1. The normal camera update supplies gameplay values on resume. UI panel views have separate projection builders.
- The city submission loop at 822D8F00 skips records whose nearest X/Z bounds distance exceeds 10, using the existing next-record path at 822D8F60. This rejects both per-record city submission paths before drawing and leaves simulation/streaming state alone. The distance at record+268 is linear, published at 822D7FDC; the metric interpretation is inferred from the game's world scale. Sectors intersecting the radius remain whole, and traffic, sky, foliage and separate auxiliary dispatches retain their own paths.
- The frame scope logs pause activation/restoration and sampled city-chunk rejection counts. Host checks execute the actual state reader, projection clamp, scoped cull policy, and regenerated city loop with draw spies; CI runs them before the Android build. New device FPS and visuals still require a gameplay run.

### Pause-map APK delivered (January 1, 2027)

- Main code commit: 89b00a92b4419d5a3bc9a2bb2d9b67fb868c09cb.
- GitHub run 53097879376 succeeded, including the pause-state/clipping/city-submission checks, native runtime and release APK builds, alignment/signature verification, artifact upload, and Discord notification step.
- Run URL: https://github.com/mininxd/LARecomp-Android/actions/runs/53097879376. Artifact ID: 18385209692.
- Downloaded artifact archive SHA-256: 7fcaf9b3ef49f633e8fd5099860c2c1b88b02068439bef4bed655bc3fecb19ae (matched GitHub metadata).
- Copied APK: /sdcard/cache/MCLA-arm64.apk (38606230 bytes), verified at 2027-01-01T06:20:03.019946+00:00.
- APK SHA-256: 9566c3669f85bfa982f1daf3a135a0099c6752c4647ad65465140b631be8ffef (destination verified).
- Version remains 0.1.68/code 68, and the signature matches the original release certificate. ZIP integrity, ARM64 native libraries, and stored-entry alignment checks passed.
- The APK was built only in GitHub Actions. Pause-menu vertex savings, FPS, and visuals remain unverified on the device.
