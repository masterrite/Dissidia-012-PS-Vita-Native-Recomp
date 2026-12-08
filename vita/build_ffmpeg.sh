#!/bin/sh
# Builds FFmpeg's ATRAC decoders for the Vita: ./build_ffmpeg.sh <ffmpeg source> <prefix>
# (FFmpeg n7.1). Then configure with -DD012_VITA_FFMPEG_DIR=<prefix>.
set -e
src=$1; prefix=$2
cd "$src"
./configure --prefix="$prefix" --enable-cross-compile --cross-prefix=arm-vita-eabi- --arch=arm \
  --cpu=cortex-a9 --target-os=none --disable-runtime-cpudetect --enable-neon --disable-programs \
  --disable-doc --disable-everything --disable-avdevice --disable-avformat --disable-swscale \
  --disable-postproc --disable-avfilter --disable-network --disable-pthreads --disable-w32threads \
  --disable-os2threads --enable-decoder=atrac3,atrac3p,atrac3al,atrac3pal --disable-debug \
  --enable-static --disable-shared \
  --extra-cflags="-O2 -mfpu=neon -mfloat-abi=hard -ffunction-sections -fdata-sections"
sed -i 's/^\(CFLAGS=.*\)$/\1 -Wno-incompatible-pointer-types/' ffbuild/config.mak
make -j"$(nproc)" && make install
