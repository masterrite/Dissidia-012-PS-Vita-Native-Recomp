#pragma once
// Test double of the VitaSDK header (structs copied field for field from docs.vitasdk.org).
#include <cstdint>
extern "C" {
typedef enum SceVideodecType { SCE_VIDEODEC_TYPE_HW_AVCDEC = 0x1001 } SceVideodecType;
typedef enum SceAvcdecPixelFormat { SCE_AVCDEC_PIXELFORMAT_RGBA8888 = 0x00, SCE_AVCDEC_PIXELFORMAT_RGBA565 = 0x01,
  SCE_AVCDEC_PIXELFORMAT_RGBA5551 = 0x02, SCE_AVCDEC_PIXELFORMAT_YUV420_RASTER = 0x10, SCE_AVCDEC_PIXELFORMAT_YUV420_PACKED_RASTER = 0x20 } SceAvcdecPixelFormat;
typedef struct SceVideodecQueryInitInfoHwAvcdec { uint32_t size, horizontal, vertical, numOfRefFrames, numOfStreams; } SceVideodecQueryInitInfoHwAvcdec;
typedef struct SceVideodecTimeStamp { uint32_t upper, lower; } SceVideodecTimeStamp;
typedef struct SceAvcdecQueryDecoderInfo { uint32_t horizontal, vertical, numOfRefFrames; } SceAvcdecQueryDecoderInfo;
typedef struct SceAvcdecDecoderInfo { uint32_t frameMemSize; } SceAvcdecDecoderInfo;
typedef struct SceAvcdecBuf { void *pBuf; uint32_t size; } SceAvcdecBuf;
typedef struct SceAvcdecCtrl { uint32_t handle; SceAvcdecBuf frameBuf; } SceAvcdecCtrl;
typedef struct SceAvcdecAu { SceVideodecTimeStamp pts, dts; SceAvcdecBuf es; } SceAvcdecAu;
typedef struct SceAvcdecInfo { uint32_t numUnitsInTick, timeScale; uint8_t fixedFrameRateFlag, aspectRatioIdc; uint16_t sarWidth, sarHeight;
  uint8_t colourPrimaries, transferCharacteristics, matrixCoefficients, videoFullRangeFlag; uint8_t picStruct[2]; uint8_t ctType; SceVideodecTimeStamp pts; } SceAvcdecInfo;
typedef struct SceAvcdecFrameOptionRGBA { uint8_t alpha, cscCoefficient, reserved[14]; } SceAvcdecFrameOptionRGBA;
typedef union SceAvcdecFrameOption { uint8_t reserved[16]; SceAvcdecFrameOptionRGBA rgba; } SceAvcdecFrameOption;
typedef struct SceAvcdecFrame { uint32_t pixelType, framePitch, frameWidth, frameHeight, horizontalSize, verticalSize,
  frameCropLeftOffset, frameCropRightOffset, frameCropTopOffset, frameCropBottomOffset; SceAvcdecFrameOption opt; void *pPicture[2]; } SceAvcdecFrame;
typedef struct SceAvcdecPicture { uint32_t size; SceAvcdecFrame frame; SceAvcdecInfo info; } SceAvcdecPicture;
typedef struct SceAvcdecArrayPicture { uint32_t numOfOutput, numOfElm; SceAvcdecPicture **pPicture; } SceAvcdecArrayPicture;
int sceVideodecInitLibrary(SceVideodecType, const SceVideodecQueryInitInfoHwAvcdec *);
int sceVideodecTermLibrary(SceVideodecType);
int sceAvcdecQueryDecoderMemSize(SceVideodecType, const SceAvcdecQueryDecoderInfo *, SceAvcdecDecoderInfo *);
int sceAvcdecCreateDecoder(SceVideodecType, SceAvcdecCtrl *, const SceAvcdecQueryDecoderInfo *);
int sceAvcdecDeleteDecoder(SceAvcdecCtrl *);
int sceAvcdecDecode(const SceAvcdecCtrl *, const SceAvcdecAu *, SceAvcdecArrayPicture *);
}
static_assert(sizeof(SceAvcdecFrame) == 0x40 || sizeof(void*) == 8, "layout");
