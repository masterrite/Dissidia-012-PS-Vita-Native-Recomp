Host test of the Vita movie decoder wrapper (host/movie/avc_decoder_vita.inc)
against a behaviour double of SceVideodec (mock.cpp, psp2/). It checks the
wrapper's own logic -- SPS sizing, cropping, plane copies, held-back pictures,
drain, reset after a seek, a size change, two decoders at once -- not the
hardware. What only the console can show: the real plane layout and colours.

  cd PortableKit/tests/movie_vita
  gen() { ffmpeg -loglevel error -y -f lavfi -i testsrc=size=$1:rate=30 -frames:v 12 -pix_fmt yuv420p $2 -f h264 $3; }
  gen 480x272 "-c:v libx264 -profile:v main" main480x272.264
  gen 478x270 "-c:v libx264 -profile:v high -x264-params cqm=jvt" high478x270.264
  gen 480x272 "-c:v libx264 -profile:v high -flags +ildct+ilme -x264-params interlaced=1" inter480x272.264
  gen 720x480 "-c:v libx264 -profile:v baseline" base720x480.264
  g++ -std=c++20 -g -O1 -fsanitize=address,undefined -D__vita__ -I. -I../../host -I../../include \
      test.cpp mock.cpp ../../host/movie/avc_decoder.cpp -o test && ./test
