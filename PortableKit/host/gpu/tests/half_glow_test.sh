#!/bin/sh
# "Half-size glow" over a software GXM (half_glow_test.cpp). VITASDK's headers only; the program is this computer's.
#   half_glow_test.sh [FRAMES] [SEED] [SAMPLES: 2 or 4 for multisampling] [join [glow], late, shadow, sepia, ties, bloom, taken or replay STATE OUT.ppm]
# replay: the last frame of a captured state (vita/STATES or the like; game memory, for your own computer only) as a picture.
# In the environment: LESS=1: fewer draws a frame (too few for the layer to be worth it); NOGLOW=1: replay without the layer.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); PK=$HERE/../../..; ROOT=$PK/..
OUT=${TMPDIR:-/tmp}/half_glow_test; mkdir -p "$OUT/inc"
for d in psp2 psp2common vitasdk; do ln -sfn "${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include/$d" "$OUT/inc/$d"; done
F="-std=gnu++20 -O2 -g -w -D__vita__=1 -DD012_RENDERER_TEST=1 -I$PK/include -I$PK/host -I$PK/host/gpu -I$PK/third_party -I$ROOT/port-src/port/vita/compat/include -isystem $OUT/inc"
OBJECTS=; JOBS=
for f in host/gpu/gxm_renderer host/gpu/draw_prep host/gpu/texture_decode host/gpu/ge_state host/gpu/ge_census host/gpu/tests/half_glow_test src/guest_memory; do
    ${CXX:-g++} $F -c "$PK/$f.cpp" -o "$OUT/$(basename $f).o" &
    JOBS="$JOBS $!"
    OBJECTS="$OBJECTS $OUT/$(basename $f).o"
done
for j in $JOBS; do wait "$j" || { echo "a file did not compile"; exit 1; }; done
# A function of the renderer's own that is declared and never defined would be hidden by the next step.
if nm -C "$OUT/gxm_renderer.o" | grep ' U .*gxm::(anonymous'; then echo "undefined in gxm_renderer.cpp"; exit 1; fi
# What the frames never call (the reader's timings, the write watch) is left unresolved.
${CXX:-g++} $OBJECTS -o "$OUT/run" -pthread -Wl,--unresolved-symbols=ignore-in-object-files
"$OUT/run" "$@"
