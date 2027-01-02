#pragma once
#include "common/ini.h"
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cave {
inline constexpr bool SupportsEnglishMenu(std::string_view id) {
    return id=="futari" || id=="sdoj" || id=="espgaluda2" ||
            id=="espgaluda" || id=="ibara" || id=="daioujou-ps2";
}

inline constexpr std::array<std::string_view,16> kButtons{
    "up","down","left","right","south","east","west","north","start","select","l1","r1","l2","r2","l3","r3"};
inline constexpr std::array<std::string_view,4> kRightStickButtons{
    "right_stick_up","right_stick_down","right_stick_left","right_stick_right"};
struct Binding {
    std::vector<std::uint16_t> keys;
    std::string text;
    std::size_t line{};
    std::string section;
};
struct DisplaySelection {
    bool fullscreen{};
    unsigned width{1280}, height{720};
    bool operator==(const DisplaySelection&) const = default;
};
inline constexpr std::array<DisplaySelection,11> kWindowSelections{{
    {false,1280,720},{false,1600,900},{false,1920,1080},
    {false,2560,1440},{false,3840,2160},
    {false,1280,800},{false,1440,900},{false,1680,1050},{false,1920,1200},{false,2560,1600},{false,3840,2400}}};
struct Settings {
    bool fullscreen{}, vsync{}, gamepad_enabled{true}, community_enabled{true};
    bool swap_players{};
    bool xbox360_reflex{true}, amd_anti_lag{}, fast_save_reads{}, ps4_fast_startup{}, xbox360_fast_intro{};
    unsigned window_width{1280}, window_height{720};
    double deadzone{0.20}, volume{1.0};
    unsigned sdoj_frame_delay{0};
    unsigned g2_frame_delay{0};
    bool guwange_post_swap_wait{true};
    bool guwange_japanese{};
    bool neo{true};
    bool english_translation{};
    std::string log_level{"info"}, endpoint{"https://xiaolu.life/cave/api/v1"}, nickname{"Player"};
    std::array<Binding,16> keyboard;
    // Opt-in per-title axes: Guwange Xbox 360 mode independently moves Shikigami.
    std::array<Binding,4> keyboard_right_stick;
    std::array<Binding,16> keyboard_p2;
    std::array<Binding,4> keyboard_p2_right_stick;
    const auto& Keyboard(bool player_two) const { return player_two ? keyboard_p2 : keyboard; }
    const auto& KeyboardRightStick(bool player_two) const {
        return player_two ? keyboard_p2_right_stick : keyboard_right_stick;
    }
    bool solo_auto{};
    unsigned stick_shift{}; // 0 off, 1 L3, 2 R3, 3 L1, 4 R1
    bool HasSecondKeyboardPlayer() const;
};
std::string WithPackageDisplayDefaults(const fs::path& root, std::string snapshot);
Settings ResolveSettings(const Ini& ini, std::string_view game_id);
// Public defaults only; do not accidentally edit a selected game's override.
Settings ResolveSharedSettings(const Ini& ini);
Settings PreviewSharedPreferences(std::string_view before, bool fullscreen, std::string_view nickname);
void SaveSharedPreferences(const fs::path& root, std::string_view before, bool fullscreen, std::string_view nickname);
// Saves only the display selection; an unsaved nickname draft is not submitted.
void SaveSharedDisplay(const fs::path& root, std::string_view before, DisplaySelection display);
Settings PreviewSharedPreferences(std::string_view before, DisplaySelection display, std::string_view nickname);
void SaveSharedPreferences(const fs::path& root, std::string_view before, DisplaySelection display, std::string_view nickname);
Settings ParseSettings(std::string_view text, std::string_view game_id);
Settings LoadSettings(const fs::path& path, std::string_view game_id);
Binding XboxGuideBinding(const Ini& ini,std::string_view game={});
std::uint16_t KeyCode(std::string_view name);
std::string KeyName(std::uint16_t code);
bool ValidUtf8(std::string_view value);
std::string_view DefaultConfig();
// Read-only lookup: user-data/config.ini wins; accept the legacy root file.
fs::path ConfigPath(const fs::path& root);
// Explicit first-launch operation. Read-only inspection never calls this.
fs::path EnsureConfig(const fs::path& root);
}  // namespace cave
