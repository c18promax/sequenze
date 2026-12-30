#!/bin/bash
# The Mac app for every Mac (Apple Silicon and Intel), in a .dmg.   tools/mac-dmg.sh <version>
# Two builds glued together: whisper.cpp picks its code by processor and cannot be built for both at once.
set -euo pipefail
version=${1:?version}
name="Sequenze"; file="Sequenze"; free=OFF
if [ "${2:-}" = libera ]; then name="Sequenze Libera"; file="Sequenze-Libera"; free=ON; fi # the version with the free engine
for arch in arm64 x86_64; do
    cmake -S . -B build-$arch -DPBC_BUILD_APP=ON -DCMAKE_BUILD_TYPE=Release -DPBC_VERSION="$version" -DPBC_FREE_PITCH=$free -DGGML_NATIVE=OFF \
          -DCMAKE_OSX_ARCHITECTURES=$arch -DCMAKE_SYSTEM_PROCESSOR=$arch -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 > configure-$arch.txt || { tail -40 configure-$arch.txt; exit 1; }
    cmake --build build-$arch --config Release -j4
done
if [ "$(uname -m)" = arm64 ]; then ./build-arm64/pbc_tests; else ./build-x86_64/pbc_tests; fi
rm -rf dmg && mkdir dmg
in=PlaybackCustom_artefacts/Release/$name.app
exe=Contents/MacOS/$name
cp -R "build-arm64/$in" dmg/
lipo -create "build-arm64/$in/$exe" "build-x86_64/$in/$exe" -output "dmg/$name.app/$exe"
lipo -info "dmg/$name.app/$exe"
codesign --force --deep --sign - "dmg/$name.app"   # ad-hoc signature (no Apple Developer account)
ln -s /Applications dmg/Applications
hdiutil create -volname "$name" -srcfolder dmg -ov -format UDZO "$file-$version-mac.dmg"
if [ $free = ON ]; then # and the app that makes the codes, only for the one who gives them: not in the release
    c="Sequenze Codici"; in="SequenzeCodici_artefacts/Release/$c.app"; exe="Contents/MacOS/$c"
    rm -rf codici-mac && mkdir codici-mac
    cp -R "build-arm64/$in" codici-mac/
    lipo -create "build-arm64/$in/$exe" "build-x86_64/$in/$exe" -output "codici-mac/$c.app/$exe"
    codesign --force --deep --sign - "codici-mac/$c.app"
    ditto -c -k --keepParent "codici-mac/$c.app" Sequenze-Codici-mac.zip
fi
