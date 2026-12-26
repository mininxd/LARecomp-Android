<p align="center">
  <a href="https://larecomp.com">
    <picture>
      <source media="(prefers-color-scheme: light)" srcset=".github/images/logo-black.png">
      <img src=".github/images/logo.png" alt="LARecomp Android" width="640">
    </picture>
  </a>
</p>

<p align="center">
  An Android ARM64 static recompilation port of Midnight Club: Los Angeles (Vulkan 1.1 + SDL3). Bring your own copy of the game.
</p>

---

> [!IMPORTANT]
> **This repository does not distribute any game assets.** You must supply your own legally obtained Xbox 360 copy (`default.xex` and `xarchive_*.rpf` files).

## Scope

This repository is Android-only (`arm64-v8a`, Vulkan 1.1+, SDL3). Windows, Linux, macOS, and PS5 host builds have been removed.

## In-game settings

The game's Settings tab has one native Performance page. It exposes the Android performance controls, dynamic-resolution bounds and target, anti-aliasing/upscaling choices, and the CAS/FSR output filters. Display and Controls pages, custom QUIT GAME and RESTART GAME buttons, and reflection or environment-map cadence rows are not included. The game's original save-button behavior remains unchanged.

Rendering, performance and input options remain runtime cvars with Android startup defaults (dynamic resolution 20-100%, 720-line guest render height, mobile-low detail and density, reflections and environment maps updated every frame, shadows/foliage shadows/fullscreen blur/motion blur/depth of field/anti-aliasing off). Closing the game still waits for any career save in progress before exiting.

## Repository Layout

- `android/` — Android app, Gradle build, Java glue, C++ runtime sources, and pre-generated recompiled code.
- `cmake/rexglue_android.cmake` — CMake integration included by `android/CMakeLists.txt`.
- `patches/` — ReXGlue SDK patches applied cleanly at CI build time (see [patches/README.md](patches/README.md)).
- `scripts/package_android_apk.sh` — APK packaging script.
- `.github/workflows/apk_build.yml` — GitHub Actions workflow that builds, aligns, signs, and uploads `MCLA-arm64.apk`.

## Building (GitHub Actions)

APKs are built in CI via `.github/workflows/apk_build.yml` on pushes to `main` or manual `workflow_dispatch`. The workflow:

1. Checks out pinned `rexglue-sdk` (`f5337cdc`) and applies the Android patch series in `patches/`.
2. Cross-compiles the ReXGlue Vulkan runtime for `arm64-v8a` (`android-35`, NDK `28.2.13676358`, D3D12/FSR/Tracy disabled).
3. Runs `./gradlew assembleRelease` in `android/`.
4. Verifies signature and 16 KiB page alignment (`zipalign -c -P 16 4`), then uploads the `MCLA-arm64` artifact.

## License

See [LICENSE](LICENSE), [LICENSE-ADDITIONAL-TERMS.md](LICENSE-ADDITIONAL-TERMS.md), [NOTICE](NOTICE), and [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
