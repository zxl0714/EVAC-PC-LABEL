#pragma once
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

namespace cave::ps2::menu {
// Boot ELF virtual addresses. Preserve the title's Shift-JIS control codes:
// DaiOuJou uses 81 5E for line breaks and 81 8F / 81 97 for endings.
struct Prompt {
    std::uint32_t address, fingerprint, length;
    std::string_view text;
};
inline constexpr Prompt galuda[] = {
#include "games/espgaluda/english_menu.inc"
};
inline constexpr Prompt ibara[] = {
#include "games/ibara/english_menu.inc"
};
inline constexpr Prompt doj[] = {
#include "games/daioujou-ps2/english_menu.inc"
};

constexpr std::span<const Prompt> Prompts(std::string_view game) {
    if (game=="espgaluda") return galuda;
    if (game=="ibara") return ibara;
    if (game=="daioujou-ps2") return doj;
    return {};
}

constexpr bool Valid(std::span<const Prompt> prompts) {
    std::size_t end=0;
    for (const auto& p:prompts) {
        if (p.address<end || p.text.empty() || p.text.size()>p.length) return false;
        end=std::size_t(p.address)+p.length+1;
        if (end>32*1024*1024) return false;
    }
    return true;
}
static_assert(Valid(galuda) && Valid(ibara) && Valid(doj));

// Run only after loading boot.elf, before guest execution. Check the entire
// set first so an unrecognized revision stays in its original language.
inline bool Install(std::string_view game, std::uint8_t* ram) {
    const auto prompts=Prompts(game);
    if (!ram || prompts.empty()) return false;
    for (const auto& p:prompts) {
        const auto* source=ram+p.address;
        std::uint32_t hash=2166136261u;
        for (std::uint32_t i=0;i<p.length;++i) hash=(hash^source[i])*16777619u;
        if (source[p.length]!=0 || hash!=p.fingerprint) return false;
    }
    for (const auto& p:prompts) {
        std::memcpy(ram+p.address,p.text.data(),p.text.size());
        ram[p.address+p.text.size()]=0;
    }
    return true;
}
}
