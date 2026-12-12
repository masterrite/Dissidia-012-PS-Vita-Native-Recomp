// Behaviour double of SceVideodec for testing the wrapper's own logic: sizes,
// cropping, plane layout as the wrapper assumes it, held-back pictures, lifecycle.
#include "psp2/videodec.h"
#include "psp2/kernel/sysmem.h"
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <cstdio>
namespace {
bool g_lib = false; SceVideodecQueryInitInfoHwAvcdec g_init{}; int g_live = 0; std::deque<unsigned> g_held; unsigned g_next = 0;
std::map<SceUID, void*> g_blocks; SceUID g_id = 100; SceAvcdecQueryDecoderInfo g_q{};
}
int g_term_calls = 0, g_max_live = 0;
extern "C" {
SceUID sceKernelAllocMemBlock(const char *, SceKernelMemBlockType, SceSize size, void *) {
  if (size % (1u << 20)) return (SceUID)0x80020000; void *p = std::calloc(1, size); g_blocks[++g_id] = p; return g_id; }
int sceKernelGetMemBlockBase(SceUID id, void **out) { *out = g_blocks.at(id); return 0; }
int sceKernelFreeMemBlock(SceUID id) { std::free(g_blocks.at(id)); g_blocks.erase(id); return 0; }
int sceVideodecInitLibrary(SceVideodecType, const SceVideodecQueryInitInfoHwAvcdec *i) {
  if (g_lib) return (int)0x8062080B; if (i->size != sizeof *i || i->numOfStreams != 1 || i->horizontal % 16 || i->vertical % 16) return (int)0x80620802;
  g_lib = true; g_init = *i; return 0; }
int sceVideodecTermLibrary(SceVideodecType) { if (!g_lib || g_live) return (int)0x80620804; g_lib = false; ++g_term_calls; return 0; }
int sceAvcdecQueryDecoderMemSize(SceVideodecType, const SceAvcdecQueryDecoderInfo *q, SceAvcdecDecoderInfo *m) {
  if (!g_lib) return (int)0x8062000C; if (q->horizontal > g_init.horizontal || q->vertical > g_init.vertical) return (int)0x80620005;
  m->frameMemSize = q->horizontal * q->vertical * 3 / 2 * (q->numOfRefFrames + 1); return 0; }
int sceAvcdecCreateDecoder(SceVideodecType, SceAvcdecCtrl *c, const SceAvcdecQueryDecoderInfo *q) {
  SceAvcdecDecoderInfo m{}; sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, q, &m);
  if (g_live) return (int)0x80620008; if (!c->frameBuf.pBuf || c->frameBuf.size < m.frameMemSize) return (int)0x80620002;
  g_live = 1; g_next = 0; if (g_live > g_max_live) g_max_live = g_live; g_q = *q; c->handle = 7; g_held.clear(); return 0; }
int sceAvcdecDeleteDecoder(SceAvcdecCtrl *c) { if (!g_live || c->handle != 7) return (int)0x80620004; g_live = 0; return 0; }
int sceAvcdecDecode(const SceAvcdecCtrl *c, const SceAvcdecAu *au, SceAvcdecArrayPicture *a) {
  if (!g_live || c->handle != 7) return (int)0x80620004;
  const auto *b = (const uint8_t *)au->es.pBuf; bool slice = false, eos = false;
  for (uint32_t i = 0; i + 3 < au->es.size; ++i) if (b[i] == 0 && b[i+1] == 0 && b[i+2] == 1) { int t = b[i+3] & 31; slice |= t == 1 || t == 5; eos |= t == 11; }
  if (slice) g_held.push_back(g_next++);
  a->numOfOutput = 0;
  if (g_held.empty() || (!eos && g_held.size() <= 2)) return 0;  // two pictures held back for reordering
  unsigned f = g_held.front(); g_held.pop_front();
  SceAvcdecFrame &fr = a->pPicture[0]->frame;
  if (fr.framePitch < g_q.horizontal || fr.frameHeight < g_q.vertical) return (int)0x80620006;
  if (fr.pixelType == SCE_AVCDEC_PIXELFORMAT_RGBA8888) {
    uint32_t *px = (uint32_t *)fr.pPicture[0]; uint32_t p = fr.framePitch, h = fr.frameHeight;
    for (uint32_t r = 0; r < h; ++r) for (uint32_t x = 0; x < p; ++x) px[r * p + x] = (x + 3 * r + f) * 2654435761u;
    a->numOfOutput = 1; return 0; }
  if (fr.pixelType != SCE_AVCDEC_PIXELFORMAT_YUV420_RASTER) return (int)0x80620006;
  uint8_t *y = (uint8_t *)fr.pPicture[0], *cb = (uint8_t *)fr.pPicture[1]; uint32_t p = fr.framePitch, h = fr.frameHeight;
  uint8_t *cr = cb + (p / 2) * (h / 2);
  for (uint32_t r = 0; r < h; ++r) for (uint32_t x = 0; x < p; ++x) y[r * p + x] = (uint8_t)(x + 3 * r + f);
  for (uint32_t r = 0; r < h / 2; ++r) for (uint32_t x = 0; x < p / 2; ++x) { cb[r * (p/2) + x] = (uint8_t)(5 * x + r + f); cr[r * (p/2) + x] = (uint8_t)(x + 7 * r + f); }
  a->numOfOutput = 1; return 0; }
}
