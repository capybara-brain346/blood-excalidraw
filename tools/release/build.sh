#!/bin/bash
# Builds one release archive in dist/.
#   tools/release/build.sh linux-x64|linux-arm64|windows-x64    on Linux, after tools/release/setup.sh
#   tools/release/build.sh macos-arm64                          on an Apple silicon Mac with Blood
set -euo pipefail
cd "$(dirname "$0")/../.."
target=${1:?usage: build.sh macos-arm64|linux-x64|linux-arm64|windows-x64}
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
    windows-x64)
        # Blood refuses inline assembly in the C code of a downloaded package on Windows, and Clang's
        # own <intrin.h> has some. So build with every package as a workspace member. `ui` is in vendor/.
        ws=build/release/windows-ws
        rm -rf "$ws" && mkdir -p "$ws/pkg/text"
        cp -R app core vendor package.blood "$ws/"
        want=$(awk -F'"' '/commit:/ { print $2; exit }' package.lock)
        [ "$(git -C "$T/blood-src" rev-parse HEAD)" = "$want" ] || { echo "$T/blood-src is not at $want, the commit in package.lock" >&2; exit 1; }
        for p in abi color gpu motion text/font; do cp -R "$T/blood-src/pkg/$p" "$ws/pkg/$p"; done
        sed -i 's/, source: \.Blood//; s/, allow_callbacks: \[[^]]*\]//' "$ws/package.blood"
        find "$ws/vendor" -name package.blood -exec sed -i 's/, source: \.Blood//' {} +
        echo 'Workspace { members: [".", "core", "pkg/abi", "pkg/color", "pkg/gpu", "pkg/motion", "pkg/text/font", "vendor/ui", "vendor/ui/app", "vendor/ui/authority", "vendor/ui/desktop", "vendor/ui/doc", "vendor/ui/handoff", "vendor/ui/render_plan", "vendor/ui/tokens"] }' > "$ws/workspace.blood"
        W="$T/win"
        (cd "$ws" && INCLUDE="$W/crt;$W/Include/ucrt;$W/Include/um;$W/Include/shared;$W/Include/winrt" \
            LIB="$W/lib/vc;$W/lib/ucrt;$W/lib/um" BLOOD_CC="$W/bin/clang" BLOOD_CPU=x86-64-v2 \
            blood build blooddraw.main "${small[@]}" --target windows-x64 -o "$out/blooddraw.exe")
        cp "$W/redist/vcruntime140.dll" "$out/"
        ;;
    *) echo "unknown target $target" >&2; exit 1 ;;
esac

cp -R assets/fonts "$out/assets/"
cp README.md "$out/"
cp assets/licenses/* "$out/licenses/"
case "$target" in linux-*) ;; *) rm "$out"/licenses/wgpu-native-* ;; esac

cd "$out/.."
if [ "$target" = windows-x64 ]; then
    file="blooddraw-$target.zip"
    rm -f "../../../dist/$file"
    zip -qr9 "../../../dist/$file" blooddraw
else
    file="blooddraw-$target.tar.gz"
    # COPYFILE_DISABLE keeps macOS from adding ._ files.
    COPYFILE_DISABLE=1 tar -czf "../../../dist/$file" blooddraw
fi
ls -l "../../../dist/$file"
