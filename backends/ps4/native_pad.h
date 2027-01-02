#pragma once
#include <cstdint>
#include <filesystem>
#include <string_view>
#include "input/keyboard_config.h"

std::uint64_t ResolvePadImport(std::string_view identifier, std::string_view library, std::string_view module);
// Called only by the runtime-owned window's message loop. No global key polling.
#ifndef _WIN32
void PrepareNativePadHost();
#endif
void NativePadAttachWindow(void* window);
void NativePadDetachWindow(void* window);
void NativePadWindowFocus(void* window, bool focused);
std::uint32_t NativePadWindowKey(void* window, unsigned key, bool down);
// Optional physical input binding; configured before the window/pad starts.
bool ConfigureNativePadMouseLeft(std::wstring_view button);
bool NativePadMouseLeftMapped();
void ReadNativePadForPs2(void*, unsigned port, std::uint32_t* buttons, std::uint8_t* axes) noexcept;
// Read/validate fully before publishing; only before pad/window initialization.
void ConfigureNativePadKeyboard(const std::filesystem::path& path);
void ConfigureNativePadSettings(const kt::input::KeyboardBindings& bindings, bool gamepad, double deadzone,
                                const kt::input::KeyboardBindings& second={},bool swap_players=false,
                                bool left_stick_as_dpad=false,bool solo=false,unsigned shift=0);
bool ConfigureNativeDiagnosticTaps(unsigned milliseconds);
// Opt-in developer entry only: H holds Circle for this duration (0..2000 ms);
// Shift+H holds it for at most 30 s, normal H shortens it, focus loss clears it.
bool ConfigureNativeDiagnosticCircleHold(unsigned milliseconds);
// Same developer-only trigger for titles whose confirmation button is Cross.
bool ConfigureNativeDiagnosticCrossHold(unsigned milliseconds);
bool PadSelfTest();
int PadDemo();
