#!/usr/bin/env bash
# Makes the macOS download from a finished build: packaging/macos.sh BUILD OUT
set -euo pipefail
cd "$(dirname "$0")/.."
build=$1 out=$2
version=$(sed -n 's/^project(almanac_desktop VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
app="$build/Almanac Desktop.app"
"$(brew --prefix qt)/bin/macdeployqt" "$app"
notes="$app/Contents/Resources/licenses"
packaging/notices.sh "$notes" "$("$(brew --prefix qt)/bin/qmake" -query QT_VERSION)"
# The licence of every Homebrew package a library came from.
for p in qtbase qtconnectivity $(brew deps qtbase); do
    for f in "$(brew --prefix "$p")"/{LICENSE*,COPYING*,LICENCE*}; do
        [ -f "$f" ] && mkdir -p "$notes/$p" && cp "$f" "$notes/$p/"
    done
done || true
# Not signed by a known developer, but whole: without this macOS calls it damaged.
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
mkdir -p "$out" "$build/dmg"
cp -R "$app" "$build/dmg/"
ln -sfn /Applications "$build/dmg/Applications"
hdiutil create -volname "Almanac Desktop" -srcfolder "$build/dmg" -ov -format UDZO \
    "$out/Almanac-Desktop-$version-macos-$(uname -m).dmg"
