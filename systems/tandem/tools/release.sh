#!/bin/bash
# Packs both cores' built images for others to install (tools/install.sh --from):   tools/release.sh 2026.12.31
# -> release/tandem-2026.12.31.zip. Build both cores first; this packs what's there, so it's what was tried on a deck.
set -e
cd "$(dirname "$0")/.."
N=tandem-${1:?which version? like 2026.12.31}; D=release/$N
[ ! -e "$D" ] || { echo "$D is there already."; exit 1; }
for c in core1:cardputer core2:cyd; do
    b=${c#*:}/build; o=$D/${c%:*}
    mkdir -p "$o"
    (cd "$b" && cp --parents flash_args $(sed -n 's/^0x[0-9a-f]* //p' flash_args) "$OLDPWD/$o")
done
cp ../../LICENSE "$D/" 2>/dev/null || true
cp third_party/libssh2/LICENSE "$D/LICENSE-libssh2" ; cp third_party/micropython/LICENSE "$D/LICENSE-micropython"
printf '%s\nSource: %s\nInstall: systems/tandem/INSTALL.md\n' "$N" "$(git rev-parse HEAD)" > "$D/VERSION"
(cd "$D" && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS)
(cd release && zip -qr "$N.zip" "$N")
ls -l "release/$N.zip"
