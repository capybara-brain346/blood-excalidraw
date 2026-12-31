#!/bin/bash
# Builds one release archive in dist/.
#   tools/release/build.sh linux-x64|linux-arm64    on Linux, after tools/release/setup.sh
#   tools/release/build.sh macos-arm64                          on an Apple silicon Mac with Blood
set -euo pipefail
cd "$(dirname "$0")/../.."
target=${1:?usage: build.sh macos-arm64|linux-x64|linux-arm64}
T=${BD_TOOLS:-/opt/blooddraw-tools}
out="$PWD/build/release/$target/blooddraw"
rm -rf "$out"
mkdir -p "$out/assets" "$out/licenses" dist

if [ "$target" != macos-arm64 ]; then export PATH="/usr/lib/llvm-19/bin:$T/blood:$PATH"; fi

# Smaller by a fifth than the default, and as fast. `--opt z` is smaller still, but takes twice the time for a frame.
small=(--opt s --lto full)

# x86-64-v2 and generic ARM run on every PC since about 2009 and on a Raspberry Pi 4.
case "$target" in
    macos-arm64)
        [ "$(uname -s)" = Darwin ] || { echo "The macOS build needs a Mac: Apple's SDK is only for Apple computers." >&2; exit 1; }
        blood build blooddraw.main "${small[@]}" -o "$out/blooddraw"
        codesign --verify "$out/blooddraw" 2>/dev/null || codesign --force --sign - "$out/blooddraw"
        ;;
    linux-x64)
        # Packed relocations would need glibc 2.36.
        BLOOD_NO_RELR=1 BLOOD_CC="$T/root-amd64/usr/bin/clang" BLOOD_CPU=x86-64-v2 blood build blooddraw.main "${small[@]}" -o "$out/blooddraw"
        mkdir "$out/lib" && cp "$T/wgpu-amd64/lib/libwgpu_native.so" "$out/lib/"
        ;;
    linux-arm64)
        BLOOD_CC="$T/root-arm64/usr/bin/clang" BLOOD_CPU=generic blood build blooddraw.main "${small[@]}" --target linux-arm64 -o "$out/blooddraw"
        mkdir "$out/lib" && cp "$T/wgpu-arm64/lib/libwgpu_native.so" "$out/lib/"
        ;;
    *) echo "unknown target $target" >&2; exit 1 ;;
esac

cp -R assets/fonts "$out/assets/"
cp README.md "$out/"
cp assets/licenses/* "$out/licenses/"
case "$target" in linux-*) ;; *) rm "$out"/licenses/wgpu-native-* ;; esac

cd "$out/.."
file="blooddraw-$target.tar.gz"
# COPYFILE_DISABLE keeps macOS from adding ._ files.
COPYFILE_DISABLE=1 tar -czf "../../../dist/$file" blooddraw
ls -l "../../../dist/$file"
