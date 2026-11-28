#include "futari_init.h"
#include <bit>

namespace {
// Each overlay uses its own channel count, matrix template and level scale.
// PlaySlot's return PC alone cannot distinguish Arcade from Xbox 360.
struct CueLayout {
  uint32_t playReturn, channelCount, matrix, levelScale;
};
constexpr CueLayout layouts[] = {
    {0x88090414, 0x887AC00C, 0x885C4718, 0x88062A38}, // hirow_abnormal
    {0x88090414, 0x887ABFAC, 0x885C46B8, 0x88062A68}, // hirow_normal
    {0x880905D4, 0x887A3444, 0x885BBB28, 0x880634A8}, // kiniro_abnormal
    {0x880905D4, 0x887A3344, 0x885BBA28, 0x880634D8}, // kiniro_normal
    {0x880A065C, 0x887CD5BC, 0x885E5CA8, 0x88071F48}, // palm_abnormal
    {0x880905F4, 0x889018F0, 0x88719FD0, 0x880627A8}, // palm_normal
    {0x88090644, 0x887AD57C, 0x885C5C70, 0x88063348}, // reco_abnormal
    {0x88090644, 0x887AD51C, 0x885C5C10, 0x88063378}, // reco_normal
};
}

void FutariApplyInitialShotMatrix(PPCContext& ctx, uint8_t* base) {
  // SoundBank::Play has finished Prepare. Its prologue saved PlaySlot's
  // nonvolatile registers and LR before allocating its own guest frame.
  const uint32_t callerSp = REX_LOAD_U32(ctx.r1.u32);
  if (ctx.r24.u32 != callerSp + 80) return; // PlaySlot's cue output
  const uint32_t returnPc = REX_LOAD_U32(callerSp - 8);
  const uint32_t mixer = static_cast<uint32_t>(REX_LOAD_U64(callerSp - 32)); // r29
  const uint32_t banks = static_cast<uint32_t>(REX_LOAD_U64(callerSp - 24)); // r30
  for (const auto& layout : layouts) {
    if (returnPc != layout.playReturn || mixer != layout.channelCount + 4 ||
        banks != layout.matrix - 96) continue;

    // Bank 1 is SE. BGM and voice have their own bank objects. PlaySlot
    // looks up each object at banks + 4 + bankIndex * 32.
    if (ctx.r31.u32 != REX_LOAD_U32(banks + 4 + 32)) return;
    const uint32_t channels = REX_LOAD_U32(layout.channelCount);
    if (!channels || channels > 8) return;
    const uint32_t level = static_cast<uint32_t>(REX_LOAD_U64(callerSp - 56)); // r26
    const float gain = static_cast<float>(level) * std::bit_cast<float>(REX_LOAD_U32(layout.levelScale));

    // Match the title's subsequent SetMatrixCoefficients exactly, without
    // changing its shared template while another cue may be using it.
    PPCContext call = ctx;
    const auto csr = ctx.fpscr.getcsr();
    call.r1.u32 -= 0x100;
    REX_STORE_U32(call.r1.u32, ctx.r1.u32);
    const uint32_t matrix = call.r1.u32 + 0x60;
    for (uint32_t i = 0; i < 2 * channels; ++i) {
      const uint32_t value = (i == 0 || i == 3) ? std::bit_cast<uint32_t>(gain)
                                                : REX_LOAD_U32(layout.matrix + 4 * i);
      REX_STORE_U32(matrix + 4 * i, value);
    }
    call.r4.u64 = 2;
    call.r5.u64 = channels;
    call.r6.u64 = matrix;
    const uint32_t method = REX_LOAD_U32(REX_LOAD_U32(call.r3.u32) + 16);
    rex::runtime::ResolveIndirectFunction(method)(call, base);
    ctx.fpscr.setcsr(csr);
    return;
  }
}
