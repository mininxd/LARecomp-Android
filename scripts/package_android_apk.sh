#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
sdk="$ANDROID_HOME"
platform="$sdk/platforms/android-35/android.jar"
build_tools="$sdk/build-tools/35.0.1"
sdl="$RUNNER_TEMP/rexglue-sdk/thirdparty/sdl3/android-project/app/src/main/java"
libs="$root/out/build/android-arm64"
runtime="$RUNNER_TEMP/rexglue-sdk/out/install/android-arm64/lib"
out="$RUNNER_TEMP/mcla-apk"
mkdir -p "$out/classes" "$out/dex" "$out/stage/lib/arm64-v8a" "$out/gen"
python3 - "$sdl" "$root/android" "$out/java-sources.txt" <<'PYJAVA'
import pathlib,sys
sdl,app,out=map(pathlib.Path,sys.argv[1:])
files=sorted(sdl.rglob('*.java'))+[app/'MclaActivity.java',app/'StorageAccessActivity.java']
out.write_text('\n'.join(map(str,files))+'\n')
PYJAVA
javac -encoding UTF-8 --release 8 -classpath "$platform" -d "$out/classes" @"$out/java-sources.txt"
mapfile -t classes < <(find "$out/classes" -name '*.class' -print | sort)
java -cp "$build_tools/lib/d8.jar" com.android.tools.r8.D8 --release --min-api 23 --lib "$platform" --output "$out/dex" "${classes[@]}"
"$build_tools/aapt2" compile --dir "$root/android/res" -o "$out/resources.zip"
"$build_tools/aapt2" link -o "$out/base.apk" -I "$platform" --manifest "$root/android/AndroidManifest.xml" --java "$out/gen" -R "$out/resources.zip" --min-sdk-version 23 --target-sdk-version 35 --version-code "${GITHUB_RUN_NUMBER:-1}" --version-name "0.1.${GITHUB_RUN_NUMBER:-1}"
cp "$libs/libmain.so" "$runtime/libSDL3.so" "$runtime/librexruntime.so" "$runtime/librexgpu-xenos.so" "$out/stage/lib/arm64-v8a/"
cp "$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$out/stage/lib/arm64-v8a/"
python3 - "$out/stage/lib/arm64-v8a" "$out/base.apk" "$out/dex/classes.dex" <<'PYPACK'
import pathlib,subprocess,sys,zipfile
libs,apk,dex=map(pathlib.Path,sys.argv[1:])
for lib in sorted(libs.glob('*.so')):
 h=subprocess.check_output(['readelf','-h',str(lib)],text=True)
 if 'ELF64' not in h or 'AArch64' not in h:raise SystemExit(f'{lib.name}: not ARM64 ELF64')
 p=subprocess.check_output(['readelf','-Wl',str(lib)],text=True)
 aligns=[int(line.split()[-1],0) for line in p.splitlines() if line.lstrip().startswith('LOAD ')]
 if not aligns or min(aligns)<16384:raise SystemExit(f'{lib.name}: LOAD segments lack 16 KiB alignment')
 print(f'{lib.name}: ARM64 ELF, LOAD alignment {min(aligns)}')
with zipfile.ZipFile(apk,'a',compression=zipfile.ZIP_DEFLATED,compresslevel=6) as z:
 z.write(dex,'classes.dex')
 for lib in sorted(libs.glob('*.so')):z.write(lib,'lib/arm64-v8a/'+lib.name,compress_type=zipfile.ZIP_STORED)
PYPACK
"$build_tools/zipalign" -P 16 -f 4 "$out/base.apk" "$out/aligned.apk"
key="$RUNNER_TEMP/mcla-signing.jks"
test -n "${MCLA_SIGNING_KEYSTORE:-}"
test -n "${MCLA_SIGNING_PASSWORD:-}"
printf '%s' "$MCLA_SIGNING_KEYSTORE" | base64 --decode > "$key"
"$build_tools/apksigner" sign --ks "$key" --ks-pass "pass:$MCLA_SIGNING_PASSWORD" --key-pass "pass:$MCLA_SIGNING_PASSWORD" --ks-key-alias mininxd --out "$root/MCLA-arm64.apk" "$out/aligned.apk"
"$build_tools/apksigner" verify --verbose "$root/MCLA-arm64.apk"
"$build_tools/zipalign" -c -P 16 4 "$root/MCLA-arm64.apk"
