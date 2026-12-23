#!/bin/bash
# Costruisce Sequenze su questo Mac, quando GitHub non ha Mac liberi. Mette l'app sulla Scrivania.
# Non tocca la versione installata, le canzoni o le impostazioni. La cartella di lavoro e' ~/Sequenze-build.
set -e
if ! xcode-select -p >/dev/null 2>&1; then
    xcode-select --install || true
    echo "Installa gli strumenti di Apple dalla finestra che si e' aperta, poi rilancia questo comando."
    exit 1
fi
W="$HOME/Sequenze-build"
mkdir -p "$W"; cd "$W"
if [ -d src/.git ]; then git -C src pull -q --ff-only; else git clone -q --depth 1 https://github.com/c18promax/sequenze.git src; fi
[ -x venv/bin/cmake ] || { python3 -m venv venv; venv/bin/pip install -q cmake; }
V=$(curl -fsSL https://api.github.com/repos/c18promax/sequenze/releases/latest | sed -n 's/.*"tag_name": *"v\([^"]*\)".*/\1/p')
echo "Versione ${V:=0.9.0}: ci vogliono alcuni minuti..."
venv/bin/cmake -S src -B build -DPBC_BUILD_APP=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="$(uname -m)" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 -DPBC_VERSION="$V" > configura.log 2>&1 || { tail -20 configura.log; exit 1; }
venv/bin/cmake --build build --config Release -j4 > compila.log 2>&1 || { grep -m5 "error" compila.log || tail -20 compila.log; exit 1; }
./build/pbc_tests | tail -1
D="$HOME/Desktop/Sequenze $V.app"
ditto "build/PlaybackCustom_artefacts/Release/Sequenze.app" "$D"
codesign --force --deep --sign - "$D"
echo "Fatto: \"Sequenze $V\" e' sulla Scrivania."
