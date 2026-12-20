#pragma once
#include "xcontent.h"

namespace rex::system {
// Preserve the emulated device delay outside explicit local save reads.
// OPEN_ALWAYS can create a file even when the caller expects a read.
enum class DeferredWork { Other, SaveList, SaveOpen };
constexpr DeferredWork ContentOpenWork(XContentType type, uint32_t flags) {
  return type == XContentType::kSavedGame && (flags & 0xf) == 3
             ? DeferredWork::SaveOpen : DeferredWork::Other;
}
constexpr DeferredWork ContentListWork(XContentType type) {
  return type == XContentType::kSavedGame ? DeferredWork::SaveList : DeferredWork::Other;
}
constexpr uint32_t DeferredDelayMs(DeferredWork work, bool fast_reads) {
  return fast_reads && (work == DeferredWork::SaveList || work == DeferredWork::SaveOpen)
             ? 16u : 100u;
}
}  // namespace rex::system
