#include "arcade_recomp.h"
#include "common/config_update.h"
#include <algorithm>
#ifdef _WIN32
#include "common/windows_publish.h"
#endif

namespace cave::launcher {
namespace {
bool EqualAscii(std::string_view left, std::string_view right) {
    auto lower=[](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
    return std::ranges::equal(left, right, {}, lower, lower);
}
fs::path FindNamedZip(const fs::path& directory, std::string_view filename) {
    const auto exact = DataChild(directory, filename);
    if (fs::is_regular_file(exact)) return exact;
    fs::path found;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (EqualAscii(Utf8(entry.path().filename()), filename) && entry.is_regular_file() &&
            (found.empty() || entry.path() < found)) {
            found = entry.path();
        }
    }
    return found.empty() ? fs::path{} : DataChild(directory, Utf8(found.filename()));
}
}
fs::path FindArcadeZip(std::string_view game, const fs::path& data) {
    if (!fs::is_directory(data)) return IsArcadeRomFile(game, data) ? data : fs::path{};
    const auto* entry = FindArcadeRecomp(game);
    if (!entry) return {};
    const auto world = FindNamedZip(data, entry->rom);
    if (!world.empty() || game == "donpachi") return world;
    return FindNamedZip(data, fs::path(entry->rom).stem().string() + "j.zip");
}

namespace {
#ifdef _WIN32
bool AsciiPath(const fs::path& path) {
    return !path.empty() && std::ranges::all_of(path.native(), [](wchar_t c) { return c < 128; });
}
#endif

fs::path ArcadeFileArgument(const fs::path& path, [[maybe_unused]] const fs::path& directory) {
#ifdef _WIN32
    // SDL supplies UTF-8 to these games' narrow file APIs. An ASCII relative
    // path works even when the Windows system code page differs.
    if (!AsciiPath(path)) {
        const auto relative = path.lexically_relative(directory);
        if (AsciiPath(relative)) return relative;
    }
#endif
    return path;
}

fs::path ArcadeRomArgument(const LaunchSpec& launch, const fs::path& rom) {
    const auto directory = launch.executable.parent_path();
    const auto argument = ArcadeFileArgument(rom, directory);
#ifdef _WIN32
    if (!rom.empty() && !AsciiPath(argument)) {
        // A separately selected Unicode directory may have no ASCII path from
        // the game. Keep the original ZIP and give upstream a verified copy.
        const auto digest = Sha256(rom);
        const auto prepared = DataChild(launch.paths.prepared, "rom-input/" + digest + "/" + Utf8(rom.filename()));
        if (!fs::is_regular_file(prepared) || Sha256(prepared) != digest) {
            fs::create_directories(prepared.parent_path());
            const auto temp = DataChild(prepared.parent_path(), "copy-" + std::to_string(GetCurrentProcessId()) +
                                                                "-" + std::to_string(GetTickCount64()) + ".tmp");
            try {
                fs::copy_file(rom, temp);
                if (Sha256(temp) != digest) throw std::runtime_error("Arcade ROM changed while preparing it");
                PublishWindowsPath(temp, prepared, true);
            } catch (...) {
                std::error_code ignored;
                fs::remove(temp, ignored);
                throw;
            }
        }
        return prepared.lexically_relative(directory);
    }
#endif
    return argument;
}

void ConfigureRegionalRom(LaunchSpec& launch, const fs::path& zip, const fs::path& argument) {
    const auto stem = fs::path(FindArcadeRecomp(launch.game)->rom).stem().string();
    const auto program = launch.executable.parent_path();
    std::optional<std::string> before;
    if (fs::exists(launch.configuration)) before = Ini::ReadText(launch.configuration);
    const auto ini = Ini::Parse(before.value_or(""));
    std::vector<IniEdit> edits;
    if (!zip.empty()) {
        const auto path = Utf8(argument);
        const auto* previous = ini.Get("files", "rom");
        if (previous && previous->text == path) return;
        edits.push_back({"files", "rom", path});
        // Upstream's --rom imports the selected ZIP even when a DAT already exists.
        // Later launches use the saved path and the game's normal DAT cache.
        // Migrate an older absolute spelling of this same ROM without changing
        // the region the player chose in the upstream menu.
        if (!previous || previous->text != Utf8(zip)) {
            launch.arguments = {fs::path("--rom").native(), argument.native()};
            const bool japanese = EqualAscii(Utf8(zip.filename()), stem + "j.zip");
            edits.push_back({"game", "version", japanese ? "japan" : "world"});
        }
    } else {
        const bool world = fs::is_regular_file(program / (stem + ".dat"));
        const bool japan = fs::is_regular_file(program / (stem + "_jpn.dat"));
        if (world == japan) return;
        const auto* version = ini.Get("game", "version");
        const bool selected_japan = version && EqualAscii(version->text, "japan");
        if (selected_japan == japan) return;
        edits.push_back({"game", "version", japan ? "japan" : "world"});
    }
    UpdateIniFile(launch.configuration, before, edits);
}
} // namespace

void ConfigureArcadeFiles(LaunchSpec& launch, const fs::path& eeprom) {
    const auto zip = FindArcadeZip(launch.game, launch.paths.data);
    const auto rom = ArcadeRomArgument(launch, zip);
    if (launch.game != "donpachi") {
        ConfigureRegionalRom(launch, zip, rom);
    } else {
        if (zip.empty()) throw std::runtime_error("Missing donpachi.zip");
        launch.arguments = {fs::path("--usa").native(), fs::path("--rom").native(), rom.native()};
    }
    const auto directory = launch.executable.parent_path();
    launch.arguments.insert(launch.arguments.end(), {fs::path("--settings").native(),
        ArcadeFileArgument(launch.configuration, directory).native(), fs::path("--eeprom").native(),
        ArcadeFileArgument(eeprom, directory).native()});
}
}
