#!/bin/sh
# Build the MinGW Windows executable and a portable zip.
# The zip contains the program, the READMEs, the changelog, LICENSE and THIRD_PARTY_NOTICES.md. It does not
# contain a data folder. BurnDot creates burndot-data only after the
# person running it chooses portable mode or a folder.
set -eu
cd "$(dirname "$0")/.."
cmake -S . -B build-mingw -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-toolchain.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw --parallel
mkdir -p dist/burndot
cp build-mingw/burndot.exe dist/burndot/burndot.exe
cp build-mingw/burndot-cli.exe dist/burndot/burndot-cli.exe
cp README.md README_CN.md CHANGELOG.md LICENSE THIRD_PARTY_NOTICES.md dist/burndot/
version=$(sed -n 's/^project(burndot VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
name="BurnDot-$version-windows-x64"
rm -f "dist/$name.zip"
( cd dist/burndot && zip -r -X "../$name.zip" . )
rm -rf dist/burndot
( cd dist && sha256sum "$name.zip" > SHA256SUMS.txt )
echo "wrote dist/$name.zip"
