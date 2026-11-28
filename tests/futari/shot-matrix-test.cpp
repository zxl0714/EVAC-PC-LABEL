// Run the eight original PlaySlot and volume routines through the resident
// SoundBank::Play. Only the XACT interfaces and unrelated OS calls are stand-ins.
#include "futari_init.h"
#include <windows.h>
#include <array>
#include <cstdio>
#include <stdexcept>

void FutariApplyInitialShotMatrix(PPCContext&, uint8_t*);
namespace {
struct Mode {
  const char* name;
  PPCFunc* play;
  uint32_t banks, mixer, scale;
};
void Dispatch(uint32_t, PPCContext&, uint8_t*);
void NoOp(PPCContext&, uint8_t*) {}
void Trace(PPCRegister&, PPCRegister&, PPCRegister&, PPCRegister&) {}
bool applyInitialMatrix = true;
void BeforeStart(PPCContext& ctx, uint8_t* base) {
  if (applyInitialMatrix) FutariApplyInitialShotMatrix(ctx, base);
}
}

#undef DEFINE_REX_FUNC
#define DEFINE_REX_FUNC(name) void name(PPCContext& ctx, uint8_t* base)
#undef REX_CALL_INDIRECT_FUNC
#define REX_CALL_INDIRECT_FUNC(address) Dispatch(address, ctx, base)
#define __imp__RtlEnterCriticalSection NoOp
#define __imp__RtlLeaveCriticalSection NoOp
#define FutariAudioCueRequest Trace
#define FutariAudioCueRequestEnd Trace
#define FutariAudioCueBankCall Trace
#define FutariAudioCueBankResult Trace
#define FutariApplyInitialShotMatrix BeforeStart
#include "cue-mix-fixture.inc"
#undef FutariApplyInitialShotMatrix

namespace {
constexpr uint32_t Bank = 0x20000, Cue = 0x21000, Engine = 0x22000;
constexpr uint32_t BankTable = 0x23000, CueTable = 0x23100, EngineTable = 0x23200;
constexpr uint32_t Properties = 0x24000;
enum Method : uint32_t { Prepare = 1, Metadata, Flags, Start, SetMatrix, Notify };
unsigned starts, matrices;
bool failPrepare, expectInitial;
std::array<uint32_t, 16> initial, original;
uint32_t expectedChannels;

void Require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}
void Matrix(PPCContext& ctx, uint8_t* base) {
  Require(ctx.r3.u32 == Cue && ctx.r4.u32 == 2 && ctx.r5.u32 == expectedChannels, "matrix arguments");
  auto& dest = starts ? original : initial;
  for (unsigned i = 0; i < 2 * expectedChannels; ++i)
    dest[i] = REX_LOAD_U32(ctx.r6.u32 + i * 4);
  ++matrices;
  ctx.r3.u64 = 0;
}
void Dispatch(uint32_t method, PPCContext& ctx, uint8_t* base) {
  switch (method) {
    case 0x820EEE00: resident::sub_820EEE00(ctx, base); return;
    case Metadata:
    case Flags: ctx.r3.u64 = Properties; return;
    case Prepare:
      REX_STORE_U32(ctx.r7.u32, failPrepare ? 0 : Cue);
      ctx.r3.u32 = failPrepare ? 0x80004005 : 0;
      return;
    case Start:
      Require(ctx.r3.u32 == Cue && ctx.r4.u32 == 0 && matrices == unsigned(expectInitial),
              "incorrect initial matrix at first sample");
      ++starts;
      break;
    case SetMatrix: Matrix(ctx, base); return;
    case Notify: break;
    default: throw std::runtime_error("unexpected guest method");
  }
  ctx.r3.u64 = 0;
}

void Check(const Mode& mode, uint8_t* base, uint32_t bank, uint32_t id, uint32_t level, uint32_t channels) {
  starts = matrices = 0;
  initial = {}; original = {};
  expectInitial = applyInitialMatrix && bank == 1;
  expectedChannels = channels;
  REX_STORE_U32(mode.mixer - 20, Engine);
  REX_STORE_U32(mode.mixer - 4, channels);
  REX_STORE_U32(mode.banks + 4 + bank * 32, Bank + 0x100 * bank);
  REX_STORE_U32(mode.banks + 28 + bank * 32, 1);
  REX_STORE_U32(mode.banks + 352 + id * 8, bank);
  const uint32_t bankIndex = bank == 1 && id >= 64 ? id - 64 : id;
  REX_STORE_U32(mode.banks + 356 + id * 8, bankIndex);
  for (unsigned i = 0; i < 16; ++i)
    REX_STORE_U32(mode.banks + 96 + 4*i, std::bit_cast<uint32_t>(float(i + 1) / 32));
  constexpr float levelScale = 1.0f / 64.0f;
  REX_STORE_U32(mode.scale, std::bit_cast<uint32_t>(levelScale));
  PPCContext ctx{};
  ctx.r1.u64 = 0x18000;
  ctx.r3.u64 = 1; ctx.r4.u64 = id; ctx.r5.u64 = level; ctx.r6.u64 = 0;
  mode.play(ctx, base);
  Require(ctx.r1.u32 == 0x18000, "unbalanced guest stack");
  if (failPrepare) {
    Require(starts == 0 && matrices == 0, "failed preparation started a cue");
    return;
  }
  Require(starts == 1 && matrices == (expectInitial ? 2u : 1u), "incorrect number of starts or matrices");
  Require(original[0] == std::bit_cast<uint32_t>(float(level) * levelScale), "original gain mismatch");
  if (expectInitial) Require(initial == original, "initial matrix differs from the title's subsequent matrix");
}
}

PPCFunc* rex::runtime::ResolveIndirectFunction(uint32_t method) {
  Require(method == SetMatrix, "unexpected pre-start method");
  return Matrix;
}

int main() {
  try {
    auto* base = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x100000000ull, MEM_RESERVE, PAGE_NOACCESS));
    Require(base != nullptr, "reserve guest memory");
    auto commit = [&](uint32_t at, size_t size) {
      Require(VirtualAlloc(base + at, size, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit guest memory");
    };
    commit(0x10000, 0x20000);
    for (unsigned bank = 0; bank < 3; ++bank) REX_STORE_U32(Bank + 0x100 * bank, BankTable);
    REX_STORE_U32(Cue, CueTable);
    REX_STORE_U32(Engine, EngineTable);
    REX_STORE_U32(BankTable + 12, Prepare); REX_STORE_U32(BankTable + 16, 0x820EEE00);
    REX_STORE_U32(BankTable + 72, Metadata); REX_STORE_U32(BankTable + 80, Flags);
    REX_STORE_U16(Properties + 21, 256);
    REX_STORE_U32(CueTable + 16, SetMatrix); REX_STORE_U32(CueTable + 48, Start);
    REX_STORE_U32(EngineTable + 56, Notify);
    for (const auto& mode : modes) {
      commit((mode.banks - 4096) & ~4095u, 12288);
      commit((mode.mixer - 32) & ~4095u, 8192);
      commit(mode.scale & ~4095u, 4096);
      applyInitialMatrix = false;
      Check(mode, base, 1, 77, 20, 2); // Original order: the first sample has no title matrix.
      applyInitialMatrix = true;
      for (uint32_t id = 0; id < 256; ++id) {
        for (uint32_t channels : {1u, 2u, 6u, 8u}) Check(mode, base, 1, id, id & 127, channels);
      }
      Check(mode, base, 0, 0, 100, 2);
      Check(mode, base, 2, 128, 30, 6);
      failPrepare = true;
      Check(mode, base, 1, 77, 20, 2);
      failPrepare = false;
      std::printf("%s passed\n", mode.name);
    }
    VirtualFree(base, 0, MEM_RELEASE);
    return 0;
  } catch (const std::exception& err) {
    std::fprintf(stderr, "%s\n", err.what());
    return 1;
  }
}
