#!/bin/bash
# Makes third_party/libssh2: libssh2 (at a commit with every security fix up to 2026-12-28: the last release, 1.11.1, lacks
# them) with os/ssh/libssh2.patch applied, and Monocypher beside it for Ed25519. Before moving to a newer one, read its RELEASE-NOTES.
#   tools/mklibssh2.sh [a clone of libssh2 [Monocypher's source folder]]      without them, they're fetched
set -eu
T=$(cd "$(dirname "$0")/.." && pwd)
COMMIT=35c9bd6625b1f1c754a7c2bd6a67116b6a357a8b
MONO=4.0.3 MONO_SHA=a7cbae546fbdc489bca632c3747e1ceb8ca3d4bd39e2706a0916f28ccd280e50
OUT=$T/third_party/libssh2
W=$(mktemp -d); trap 'rm -rf "${W:?}"' EXIT
if [ $# -gt 0 ]; then L=$1; else L=$W/clone; git clone -q https://github.com/libssh2/libssh2.git "$L"; fi
mkdir "$W/l"; git -C "$L" archive "$COMMIT" src include COPYING | tar x -C "$W/l"
if [ $# -gt 1 ]; then M=$2; else
    curl -sSL -o "$W/mono.tar.gz" "https://github.com/LoupVaillant/Monocypher/archive/refs/tags/$MONO.tar.gz"
    echo "$MONO_SHA  $W/mono.tar.gz" | sha256sum -c --quiet
    tar xzf "$W/mono.tar.gz" -C "$W"; M=$W/Monocypher-$MONO
fi
patch -s -d "$W/l/src" -p1 < "$T/os/ssh/libssh2.patch"

N=$W/out
mkdir -p "$N/src" "$N/include"
for f in bcrypt_pbkdf chacha channel cipher-chachapoly comp crypt global hostkey keepalive kex knownhost mac mbedtls misc packet pem poly1305 \
         publickey scp session sftp transport userauth userauth_kbd_packet version agent; do cp "$W/l/src/$f.c" "$N/src/ssh2_$f.c"; done
cp "$W/l/src/blowfish.c" "$N/src/blowfish.inc"
sed -i 's/#include "blowfish.c"/#include "blowfish.inc"/' "$N/src/ssh2_bcrypt_pbkdf.c"
for f in "$W"/l/src/*.h; do case $(basename "$f") in openssl.h|os400qc3.h|wincng.h|libgcrypt.h) ;; *) cp "$f" "$N/src/" ;; esac; done
cp "$W"/l/include/*.h "$N/include/"
cp "$M/src/monocypher.c" "$M/src/monocypher.h" "$M/src/optional/monocypher-ed25519.c" "$M/src/optional/monocypher-ed25519.h" "$N/src/"
cp "$W/l/COPYING" "$N/LICENSE"; cp "$M/LICENCE.md" "$N/LICENSE-monocypher.md"
cat > "$N/src/libssh2_config.h" <<'C'
/* What Core 2 and a PC both have. */
#define LIBSSH2_MBEDTLS
#define HAVE_UNISTD_H
#define HAVE_INTTYPES_H
#define HAVE_SYS_SELECT_H
#define HAVE_SYS_UIO_H
#define HAVE_SYS_SOCKET_H
#define HAVE_SYS_TIME_H
#define HAVE_SYS_IOCTL_H
#define HAVE_SNPRINTF
#define HAVE_GETTIMEOFDAY
#define HAVE_O_NONBLOCK
C
cat > "$N/README.md" <<R
[libssh2](https://libssh2.org) (BSD licence, see LICENSE) at commit $COMMIT, and
[Monocypher](https://monocypher.org) $MONO (BSD or public domain, see LICENSE-monocypher.md), for \`ssh\`, \`scp\` and \`sftp\`.
Everything in here is made by \`tools/mklibssh2.sh\`: change \`os/ssh/libssh2.patch\`, then run that.
R
if [ -d "$OUT" ] && ! grep -q "made by \`tools/mklibssh2.sh\`" "$OUT/README.md" 2>/dev/null; then echo "$OUT isn't something this script made"; exit 1; fi
mkdir -p "$OUT"
(cd "$N" && find . -type f) | while read -r f; do cmp -s "$N/$f" "$OUT/$f" || { mkdir -p "$(dirname "$OUT/$f")"; cp "$N/$f" "$OUT/$f"; }; done   # only what changed
(cd "$OUT" && find . -type f) | while read -r f; do [ -e "$N/$f" ] || rm "${OUT:?}/${f:?}"; done   # what this version no longer has
echo "third_party/libssh2: $(find "$OUT" -type f | wc -l) files, $(du -sh "$OUT" | cut -f1)"
