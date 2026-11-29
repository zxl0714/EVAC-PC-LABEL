#pragma once

#include <cstdint>

#ifdef _WIN32
#define SDOJ_MODULE_SUFFIX ".dll"
#else
#define SDOJ_MODULE_SUFFIX ".so"
#endif
namespace sdoj {
#if defined(SDOJ_TITLE_UPDATE) && SDOJ_TITLE_UPDATE
inline constexpr bool kTitleUpdate = true;
inline constexpr char kNormalModule[] = "sdoj_tu101_CA022100" SDOJ_MODULE_SUFFIX;
inline constexpr char kArrangeModule[] = "sdoj_tu101_CA022110" SDOJ_MODULE_SUFFIX;
#else
inline constexpr bool kTitleUpdate = false;
inline constexpr char kNormalModule[] = "sdoj_CA022100" SDOJ_MODULE_SUFFIX;
inline constexpr char kArrangeModule[] = "sdoj_CA022110" SDOJ_MODULE_SUFFIX;
#endif

#undef SDOJ_MODULE_SUFFIX

inline constexpr std::uint32_t kFrameCounter = kTitleUpdate ? 0x82633748 : 0x82633548;
inline constexpr std::uint32_t kCallbackFlag = kTitleUpdate ? 0x8279C970 : 0x8279C770;
inline constexpr std::uint32_t kPendingFramesCallback = kTitleUpdate ? 0x8219EB18 : 0x8219DE60;
inline constexpr std::uint32_t kGameplaySelectionOffset = kTitleUpdate ? 0xB8 : 0x98;

// The two gameplay overlays insert 32 bytes before their mutable render and
// input state. Absolute code positions are mapped separately for each overlay.
inline constexpr std::uint32_t OverlayData(std::uint32_t base) {
    return base + (kTitleUpdate ? 0x20 : 0);
}
}
