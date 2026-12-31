#!/bin/bash
# Prepares an x86-64 Ubuntu 24.04 machine (as root) to build the Linux releases.
#   tools/release/setup.sh        puts everything in $BD_TOOLS (default /opt/blooddraw-tools), about 2 GB
#
# Linux links against Ubuntu 22.04 libraries, so the program runs on glibc 2.34 and later.
set -euo pipefail
T=${BD_TOOLS:-/opt/blooddraw-tools}
BLOOD=0.0.28 WGPU=v29.0.1.1
mkdir -p "$T/dl"
cd "$T"

apt-get update -qq
apt-get install -y -qq clang-19 lld-19 llvm-19 debootstrap unzip curl git >/dev/null

get() { [ -s "dl/$2" ] || { curl -fsSL --retry 3 -o "dl/$2.part" "$1" && mv "dl/$2.part" "dl/$2"; }; }

get "https://github.com/anomalyco/blood/releases/download/v$BLOOD/blood-$BLOOD-linux-x86_64.tar.gz" blood-$BLOOD-linux-x86_64.tar.gz
get "https://github.com/anomalyco/blood/releases/download/v$BLOOD/SHA256SUMS.txt" blood-sums
(cd dl && grep ' blood-.*-linux-x86_64.tar.gz$' blood-sums | sha256sum -c -)
[ -x blood/blood ] || { mkdir -p blood && tar -xzf dl/blood-$BLOOD-linux-x86_64.tar.gz -C blood; }

sysroot() { # deb-arch cpu elf-format mirror
    local a=$1 fmt=$3 R="$T/root-$1" L="$T/links-$1" G=$2-linux-gnu d s f
    get "https://github.com/gfx-rs/wgpu-native/releases/download/$WGPU/wgpu-linux-$2-release.zip" wgpu-$a.zip
    mkdir -p wgpu-$a && unzip -qo dl/wgpu-$a.zip -d wgpu-$a
    if [ ! -e "$R.ok" ]; then
        rm -rf "$R"
        debootstrap --foreign --variant=minbase --arch=$a --components=main,universe \
            --include=libc6-dev,libgcc-11-dev,linux-libc-dev,libxkbcommon-dev,libwayland-dev,libxcb1-dev,libxcb-randr0-dev,libfreetype-dev,libharfbuzz-dev,libfontconfig-dev,libdbus-1-dev \
            jammy "$R" "$4" >"dl/debootstrap-$a.log"
        for d in "$R"/var/cache/apt/archives/*.deb; do dpkg -x "$d" "$R" 2>/dev/null; done
        touch "$R.ok"
    fi
    # Blood lets the `ui` package read headers only from <folder of clang>/../include.
    cp -r wgpu-$a/include/webgpu "$R/usr/include/"
    cp "$R/usr/lib/$G/dbus-1.0/include/dbus/dbus-arch-deps.h" "$R/usr/include/dbus-1.0/dbus/"
    # Some library links are absolute and point outside the sysroot, so make them again here.
    mkdir -p "$L"
    for s in m.so.6 z.so.1 expat.so.1 dbus-1.so.3; do
        f=$(find "$R/usr/lib/$G" "$R/lib/$G" -maxdepth 1 -name "lib$s" -print -quit)
        ln -sfn "$(readlink -f "$f")" "$L/lib${s%%.so*}.so"
    done
    echo "OUTPUT_FORMAT($fmt) GROUP($R/lib/$G/libc.so.6 $R/usr/lib/$G/libc_nonshared.a AS_NEEDED($(find "$R/lib/$G" -name 'ld-linux*' -type f -print -quit)))" > "$L/libc.so"
    rm -f "$R/usr/bin/clang"
    cat > "$R/usr/bin/clang" <<END
#!/bin/sh
exec clang-19 --target=$G --sysroot=$R -DUI_LINUX_HAS_WGPU=1 -Wno-unused-command-line-argument -isystem $R/usr/include/freetype2 -isystem $R/usr/include/harfbuzz -isystem $R/usr/include/dbus-1.0 -L$L -L$T/wgpu-$a/lib -L$R/usr/lib/$G -L$R/lib/$G -Wl,-rpath,\\\$ORIGIN/lib -Wl,-rpath-link,$R/usr/lib/$G:$R/lib/$G "\$@"
END
    chmod +x "$R/usr/bin/clang"
}
sysroot amd64 x86_64 elf64-x86-64 http://archive.ubuntu.com/ubuntu
sysroot arm64 aarch64 elf64-littleaarch64 http://ports.ubuntu.com/ubuntu-ports

echo "Ready: $T"
