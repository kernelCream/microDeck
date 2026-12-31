#!/bin/bash
# Makes third_party/micropython: the parts of MicroPython that Tandem's python is built from, with os/python/tandem.patch
# applied and what its own build generates (the names it knows, the library in os/python/lib as bytecode).
# Run it after a change to os/python/lib, manifest.py, mpconfigport.h, or to a name (MP_QSTR_...) in modtandem.c.
#   tools/mkpython.sh [a MicroPython 1.29 source tree with mpy-cross built]
set -eu
T=$(cd "$(dirname "$0")/.." && pwd)
SRC=${1:-$T/../../esp32/tools/micropython}
OUT=$T/third_party/micropython
W=$(mktemp -d); trap 'rm -rf "${W:?}"' EXIT
grep -q "define MICROPY_VERSION_MINOR 29" "$SRC/py/mpconfig.h" || { echo "MicroPython 1.29 isn't in $SRC"; exit 1; }
[ -x "$SRC/mpy-cross/build/mpy-cross" ] || { echo "build $SRC/mpy-cross first (make -C mpy-cross)"; exit 1; }
mkdir -p "$W/mp/lib" "$W/port"
cp -r "$SRC"/{py,extmod,shared,tools} "$W/mp/"
mkdir -p "$W/mp/mpy-cross/build"; cp -r "$SRC/mpy-cross/mpy_cross" "$W/mp/mpy-cross/"; cp "$SRC/mpy-cross/build/mpy-cross" "$W/mp/mpy-cross/build/"
cp -r "$SRC"/lib/uzlib "$W/mp/lib/"
cp -r "$SRC/lib/micropython-lib" "$W/mp/lib/"
patch -s -d "$W/mp" -p1 < "$T/os/python/tandem.patch"
cp "$T"/os/python/*.{c,h,py} "$W/port/"; cp -r "$T/os/python/lib" "$W/port/"
EXT="modasyncio modbinascii moddeflate modframebuf modheapq modjson modrandom modselect"
cat > "$W/port/Makefile" <<M
include $W/mp/py/mkenv.mk
FROZEN_MANIFEST = $W/port/manifest.py
MPY_LIB_DIR = $W/mp/lib/micropython-lib
MPY_CROSS_FLAGS = -msmall-int-bits=31
MPY_TOOL_FLAGS = -mlongint-impl=mpz -mmpz-dig-size=16
MICROPY_MPYCROSS = $W/mp/mpy-cross/build/mpy-cross
MICROPY_ROM_TEXT_COMPRESSION = 0
include \$(TOP)/py/py.mk
CFLAGS += -I. -I\$(TOP) -I\$(BUILD) -std=gnu11
SRC_C = modtandem.c
SRC_QSTR += modtandem.c $(for e in $EXT; do printf 'extmod/%s.c ' "$e"; done) shared/readline/readline.c shared/runtime/pyexec.c
OBJ = \$(PY_CORE_O)
.PHONY: gen
gen: \$(BUILD)/genhdr/moduledefs.h \$(BUILD)/genhdr/mpversion.h \$(BUILD)/genhdr/qstrdefs.generated.h \$(BUILD)/genhdr/root_pointers.h \$(BUILD)/frozen_content.c
include \$(TOP)/py/mkrules.mk
M
make -s -C "$W/port" BUILD=build MICROPY_GIT_TAG=v1.29.0 MICROPY_GIT_HASH=tandem gen -j"$(nproc)"

N=$W/out
mkdir -p "$N"/{py,extmod,shared/readline,shared/runtime,lib/uzlib,genhdr}
for f in "$W"/mp/py/*.[ch]; do   # but the machine code emitters, which aren't used
    case $(basename "$f") in mpstate.c|asm*.c|emitn*|emitinline*.c|nativeglue.c|modthread.c) ;; *) cp "$f" "$N/py/" ;; esac
done
for e in $EXT; do cp "$W/mp/extmod/$e.c" "$N/extmod/"; done
cp "$W"/mp/extmod/*.h "$N/extmod/"
cp "$W"/mp/shared/readline/*.[ch] "$N/shared/readline/"
cp "$W"/mp/shared/runtime/{pyexec.c,pyexec.h,interrupt_char.h} "$N/shared/runtime/"
cp "$W"/mp/lib/uzlib/*.[ch] "$N/lib/uzlib/"
cp "$W"/port/build/genhdr/{moduledefs,mpversion,qstrdefs.generated,root_pointers}.h "$N/genhdr/"
cp "$W/port/build/frozen_content.c" "$N/"
cp "$SRC/LICENSE" "$N/"
cat > "$N/README.md" <<R
Parts of [MicroPython](https://micropython.org) 1.29 (MIT licence, see LICENSE), for the \`python\` command.
Everything in here is made by \`tools/mkpython.sh\`: change \`os/python/\` (the port, its patch, the library), then run that.
R
if [ -d "$OUT" ] && ! grep -q "made by \`tools/mkpython.sh\`" "$OUT/README.md" 2>/dev/null; then echo "$OUT isn't something this script made"; exit 1; fi
mkdir -p "$OUT"
(cd "$N" && find . -type f) | while read -r f; do cmp -s "$N/$f" "$OUT/$f" || { mkdir -p "$(dirname "$OUT/$f")"; cp "$N/$f" "$OUT/$f"; }; done   # only what changed, so a build does no more than it must
(cd "$OUT" && find . -type f) | while read -r f; do [ -e "$N/$f" ] || rm "${OUT:?}/${f:?}"; done   # what this version no longer has
echo "third_party/micropython: $(find "$OUT" -type f | wc -l) files, $(du -sh "$OUT" | cut -f1)"
