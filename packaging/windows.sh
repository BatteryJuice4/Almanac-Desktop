#!/usr/bin/env bash
# Makes the Windows downloads (an installer and a folder to unzip) from a finished build, in an
# MSYS2 UCRT64 shell: packaging/windows.sh BUILD OUT
set -euo pipefail
cd "$(dirname "$0")/.."
build=$1 out=$2
version=$(sed -n 's/^project(almanac_desktop VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
dir="$build/Almanac Desktop"
rm -rf "$dir"
mkdir -p "$dir" "$out"
cp "$build/almanac-desktop.exe" "$build/almanac.exe" "$dir/" # the window, and the command line
windeployqt6 --release --no-translations --no-system-d3d-compiler --no-opengl-sw "$dir/almanac-desktop.exe"
# What windeployqt leaves out: the libraries the compiler and Qt themselves need.
more() { find "$dir" -name '*.exe' -o -name '*.dll' | while read -r f; do ldd "$f"; done |
    awk '$3 ~ /^\/ucrt64\// {print $3}' | sort -u; }
more | while read -r f; do cp -n "$f" "$dir/"; done
packaging/notices.sh "$dir/licenses" "$(qmake6 -query QT_VERSION)"
cp packaging/ICU.txt "$dir/licenses/" # (MSYS2's package has none)
# The licence of every MSYS2 package a library came from.
find "$dir" -name '*.dll' -printf '%f\n' | sort -u | while read -r f; do
    find /ucrt64/bin /ucrt64/share/qt6 -name "$f" | head -1
done | xargs pacman -Qqo | sort -u | while read -r p; do
    for l in "/ucrt64/share/licenses/${p#mingw-w64-ucrt-x86_64-}"; do
        [ -d "$l" ] && cp -r "$l" "$dir/licenses/" || echo "no licence file comes with $p"
    done
done
(cd "$build" && zip -qr "../$out/Almanac-Desktop-$version-windows.zip" "Almanac Desktop")
makensis -V2 "-DVERSION=$version" "-DFROM=$(cygpath -wa "$dir")" \
    "-DOUT=$(cygpath -wa "$out/Almanac-Desktop-$version-windows-setup.exe")" packaging/windows.nsi
ls -l "$out"
