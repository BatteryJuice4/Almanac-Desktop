#!/usr/bin/env bash
# Makes the Linux download from a finished build: packaging/appimage.sh BUILD OUT
# The tools are fetched at fixed versions, and checked. (On a system newer than
# linuxdeploy's own `strip`, such as Arch, set NO_STRIP=1.)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
build=$(realpath "$1") out=$(mkdir -p "$2" && realpath "$2")
version=$(sed -n 's/^project(almanac_desktop VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")
tools=${ALMANAC_PACK_TOOLS:-$build/pack-tools}
mkdir -p "$tools"
gh=https://github.com
get() { # FILE URL SHA256
    [ -f "$tools/$1" ] || curl -fsSL --retry 3 -o "$tools/$1" "$2"
    echo "$3  $tools/$1" | sha256sum -c --quiet
    chmod +x "$tools/$1"
}
get linuxdeploy-x86_64.AppImage \
    $gh/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage \
    c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
get linuxdeploy-plugin-qt-x86_64.AppImage \
    $gh/linuxdeploy/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-qt-x86_64.AppImage \
    15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724
get runtime-x86_64 \
    $gh/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 \
    2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d

dir=$build/AppDir
rm -rf "$dir"
export QMAKE=${QMAKE:-$(command -v qmake6)}
"$root/packaging/notices.sh" "$dir/usr/share/licenses/almanac-desktop" "$("$QMAKE" -query QT_VERSION)"
cp "$root/assets/icon.png" "$build/almanac-desktop.png"
# (both tools without FUSE, which a build machine may not have)
export APPIMAGE_EXTRACT_AND_RUN=1 LDAI_RUNTIME_FILE=$tools/runtime-x86_64
export LDAI_OUTPUT=$out/Almanac-Desktop-$version-x86_64.AppImage
"$tools/linuxdeploy-x86_64.AppImage" --appdir "$dir" -e "$build/almanac-desktop" -e "$build/almanac" \
    -d "$root/packaging/almanac-desktop.desktop" -i "$build/almanac-desktop.png" \
    --custom-apprun "$root/packaging/AppRun" --plugin qt --output appimage
echo "$LDAI_OUTPUT"
