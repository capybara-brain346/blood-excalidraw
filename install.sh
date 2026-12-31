#!/bin/sh
# Installs BloodDraw on macOS and Linux:
#   curl -fsSL https://raw.githubusercontent.com/capybara-brain346/blood-excalidraw/main/install.sh | sh
#
#   BLOODDRAW_VERSION=0.1.0   install this version, not the latest
#   sh install.sh --uninstall remove the program; drawings stay
#
# Files: ~/.local/share/blooddraw (program), ~/.local/bin/blooddraw (command).
set -eu

REPO=capybara-brain346/blood-excalidraw
APP_DIR="$HOME/.local/share/blooddraw"
BIN_DIR="$HOME/.local/bin"

die() { echo "blooddraw: $*" >&2; exit 1; }

if [ "${1:-}" = --uninstall ]; then
    rm -rf "$APP_DIR"
    rm -f "$BIN_DIR/blooddraw"
    echo "BloodDraw is removed. Your drawings and ~/.blooddraw are still there."
    exit 0
fi

command -v curl >/dev/null || die "curl is not installed"
command -v tar >/dev/null || die "tar is not installed"

os=$(uname -s)
cpu=$(uname -m)
# A shell under Rosetta says x86_64 on an Apple silicon Mac.
if [ "$os" = Darwin ] && [ "$(sysctl -n sysctl.proc_translated 2>/dev/null || echo 0)" = 1 ]; then cpu=arm64; fi
case "$os $cpu" in
    "Darwin arm64") target=macos-arm64 ;;
    "Linux x86_64" | "Linux amd64") target=linux-x64 ;;
    "Linux aarch64" | "Linux arm64") target=linux-arm64 ;;
    "Darwin "*) die "there is no build for Intel Macs" ;;
    *) die "there is no build for $os $cpu" ;;
esac

if [ "$os" = Darwin ]; then
    major=$(sw_vers -productVersion | cut -d. -f1)
    [ "$major" -ge 15 ] || die "macOS 15 or later is necessary"
else
    glibc=$(getconf GNU_LIBC_VERSION 2>/dev/null | awk '{print $2}')
    [ -n "$glibc" ] || die "this system does not use glibc (Alpine, for example), so the build cannot run"
    minor=$(echo "$glibc" | cut -d. -f2)
    [ "${glibc%%.*}" -gt 2 ] || [ "$minor" -ge 34 ] || die "glibc 2.34 or later is necessary; this system has $glibc"
fi

file="blooddraw-$target.tar.gz"
if [ -n "${BLOODDRAW_BASE_URL:-}" ]; then
    base=$BLOODDRAW_BASE_URL
elif [ -n "${BLOODDRAW_VERSION:-}" ]; then
    base="https://github.com/$REPO/releases/download/v${BLOODDRAW_VERSION#v}"
else
    base="https://github.com/$REPO/releases/latest/download"
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

echo "Downloading $file"
curl -fSL --progress-bar --retry 3 -o "$tmp/$file" "$base/$file" || die "could not download $base/$file"
curl -fsSL --retry 3 -o "$tmp/sums" "$base/SHA256SUMS.txt" || die "could not download the checksums"

want=$(awk -v f="$file" '$2 == f { print $1 }' "$tmp/sums")
[ -n "$want" ] || die "SHA256SUMS.txt has no line for $file"
if command -v sha256sum >/dev/null; then got=$(sha256sum "$tmp/$file"); else got=$(shasum -a 256 "$tmp/$file"); fi
[ "${got%% *}" = "$want" ] || die "the checksum of $file is wrong; nothing was installed"

tar -xzf "$tmp/$file" -C "$tmp"
[ -x "$tmp/blooddraw/blooddraw" ] || die "the archive does not contain the program"

# Swap the whole folder, so that an update leaves no old files.
mkdir -p "$(dirname "$APP_DIR")" "$BIN_DIR"
rm -rf "$APP_DIR.new"
cp -R "$tmp/blooddraw" "$APP_DIR.new"
rm -rf "$APP_DIR"
mv "$APP_DIR.new" "$APP_DIR"

# A script, not a link: the program finds its fonts beside its own path.
rm -f "$BIN_DIR/blooddraw"
printf '#!/bin/sh\nexec "%s/blooddraw" "$@"\n' "$APP_DIR" > "$BIN_DIR/blooddraw"
chmod +x "$BIN_DIR/blooddraw"

if [ "$os" = Linux ]; then
    missing=$(ldd "$APP_DIR/blooddraw" 2>/dev/null | awk '/not found/ { print $1 }' | sort -u | tr '\n' ' ')
    if [ -n "$missing" ]; then
        echo
        echo "BloodDraw is installed, but these system libraries are missing: $missing"
        echo "  Debian, Ubuntu: sudo apt install libwayland-client0 libxkbcommon0 libxcb1 libxcb-randr0 libharfbuzz0b libfontconfig1 libfreetype6 libdbus-1-3 mesa-vulkan-drivers"
        echo "  Fedora:         sudo dnf install libwayland-client libxkbcommon libxcb harfbuzz fontconfig freetype dbus-libs mesa-vulkan-drivers"
        echo "  Arch:           sudo pacman -S wayland libxkbcommon libxcb harfbuzz fontconfig freetype2 dbus vulkan-icd-loader"
        exit 1
    fi
fi

version=$("$BIN_DIR/blooddraw" --version) || die "the program is installed in $APP_DIR but does not start"
echo "Installed $version"
case ":$PATH:" in
    *":$BIN_DIR:"*) echo "Run: blooddraw" ;;
    *)
        echo "Run: $BIN_DIR/blooddraw"
        echo "To run it as \`blooddraw\`, add this line to your shell profile:"
        echo "  export PATH=\"\$HOME/.local/bin:\$PATH\""
        ;;
esac
if [ "$os" = Linux ]; then echo "The window needs a Vulkan driver."; fi
