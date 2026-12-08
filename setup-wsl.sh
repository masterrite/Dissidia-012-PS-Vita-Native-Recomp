#!/bin/bash
# Sets up the build inside WSL's Ubuntu and builds the VPK once:
#   build tools (apt), VitaSDK (~/vitasdk), FFmpeg's ATRAC decoders for the Vita
#   (~/ffmpeg-vita), then ./build.sh. Safe to run again: done steps are skipped.
# usage (from this folder, inside Ubuntu):  bash setup-wsl.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
export VITASDK=${VITASDK:-$HOME/vitasdk}

echo "== build tools"
need=""
for p in build-essential cmake ninja-build python3 git curl wget xz-utils bzip2 pkg-config nasm ccache rsync; do
    dpkg -s "$p" >/dev/null 2>&1 || need="$need $p"
done
if [ -n "$need" ]; then
    if [ "$(id -u)" = 0 ]; then apt-get update && apt-get install -y $need
    else sudo apt-get update && sudo apt-get install -y $need; fi
fi

echo "== VitaSDK in $VITASDK"
if [ ! -x "$VITASDK/bin/arm-vita-eabi-gcc" ]; then
    rm -rf /tmp/vdpm
    # VDPM_REF=<commit> builds the toolchain from that vdpm commit; without it,
    # the current one, whose hash is saved beside the toolchain so that a
    # later setup can ask for the same one.
    if [ -n "${VDPM_REF:-}" ]; then
        git clone https://github.com/vitasdk/vdpm /tmp/vdpm
        (cd /tmp/vdpm && git checkout --quiet "$VDPM_REF")
    else
        git clone --depth 1 https://github.com/vitasdk/vdpm /tmp/vdpm
    fi
    vdpm_commit=$(cd /tmp/vdpm && git rev-parse HEAD)
    echo "vdpm commit: $vdpm_commit (VDPM_REF=$vdpm_commit to use it again)"
    # The toolchain alone: the build needs no vdpm packages (FFmpeg is built below).
    (cd /tmp/vdpm && ./bootstrap-vitasdk.sh)
    echo "$vdpm_commit" > "$VITASDK/vdpm-commit.txt"
fi
export PATH="$VITASDK/bin:$PATH"
arm-vita-eabi-gcc --version | head -1

echo "== FFmpeg (ATRAC decoders only) in $HOME/ffmpeg-vita"
if [ ! -f "$HOME/ffmpeg-vita/lib/libavcodec.a" ]; then
    rm -rf "$HOME/ffmpeg-src"
    git clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git "$HOME/ffmpeg-src"
    bash "$here/vita/build_ffmpeg.sh" "$HOME/ffmpeg-src" "$HOME/ffmpeg-vita"
fi

# Keep VITASDK for later shells.
grep -q "export VITASDK=" "$HOME/.bashrc" 2>/dev/null || {
    echo "export VITASDK=$VITASDK"
    echo 'export PATH="$VITASDK/bin:$PATH"'
} >> "$HOME/.bashrc"

echo "== building (the first build compiles all the game code)"
start=$(date +%s)
FFMPEG_DIR="$HOME/ffmpeg-vita" bash "$here/build.sh"
echo "took $(( ($(date +%s) - start) / 60 )) min"

# A copy on the Windows side, if asked for: COPY_TO=/mnt/c/Users/<you>/Desktop bash setup-wsl.sh
if [ -n "${COPY_TO:-}" ]; then
    cp "$here/build/D012Native.vpk" "$COPY_TO/" && echo "copied to $COPY_TO"
fi
