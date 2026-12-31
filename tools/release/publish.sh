#!/bin/bash
# Publishes dist/ as the GitHub release of the version in app/main.blood. Needs a signed-in `gh`.
#   1. Change VERSION in app/main.blood, commit and push it.
#   2. tools/release/build.sh for each target, from that commit.
#   3. tools/release/publish.sh
set -euo pipefail
cd "$(dirname "$0")/../.."
version=$(sed -n 's/^pub const VERSION: str = "\(.*\)"$/\1/p' app/main.blood)
tag="v$version"
files=(blooddraw-macos-arm64.tar.gz blooddraw-linux-x64.tar.gz blooddraw-linux-arm64.tar.gz blooddraw-windows-x64.zip)

[ -z "$(git status --porcelain)" ] || { echo "commit your changes first" >&2; exit 1; }
git fetch -q origin
[ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] || { echo "HEAD is not origin/main" >&2; exit 1; }
cd dist
# install.sh and install.ps1 need all four files in the latest release.
for f in "${files[@]}"; do [ -f "$f" ] || { echo "dist/$f is missing" >&2; exit 1; }; done
if command -v sha256sum >/dev/null; then sha256sum "${files[@]}"; else shasum -a 256 "${files[@]}"; fi > SHA256SUMS.txt
gh release create "$tag" --target "$(git rev-parse HEAD)" --title "BloodDraw $version" --generate-notes "${files[@]}" SHA256SUMS.txt
