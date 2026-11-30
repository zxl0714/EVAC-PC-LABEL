#include "dodonpachi_data.h"
#include "common/config_update.h"
#include <algorithm>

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
    if (game == "donpachi") return FindNamedZip(data, "donpachi.zip");
    if (game != "dodonpachi") return {};
    const auto world = FindNamedZip(data, "ddonpach.zip");
    return world.empty() ? FindNamedZip(data, "ddonpachj.zip") : world;
}

void ConfigureDoDonPachi(LaunchSpec& launch) {
    const auto zip = FindArcadeZip(launch.game,launch.paths.data);
    const auto program = launch.executable.parent_path();
    std::optional<std::string> before;
    if (fs::exists(launch.configuration)) before = Ini::ReadText(launch.configuration);
    const auto ini = Ini::Parse(before.value_or(""));
    std::vector<IniEdit> edits;
    if (!zip.empty()) {
        const auto path = Utf8(zip);
        const auto* previous = ini.Get("files", "rom");
        if (previous && previous->text == path) return;
        edits.push_back({"files", "rom", path});
        // Upstream's --rom imports the selected ZIP even when a DAT already exists.
        // Later launches use the saved path and the game's normal DAT cache.
        launch.arguments = {fs::path("--rom").native(), zip.native()};
        const bool japanese = EqualAscii(Utf8(zip.filename()), "ddonpachj.zip");
        edits.push_back({"game", "version", japanese ? "japan" : "world"});
    } else {
        const bool world = fs::is_regular_file(program / "ddonpach.dat");
        const bool japan = fs::is_regular_file(program / "ddonpach_jpn.dat");
        if (world == japan) return;
        const auto* version = ini.Get("game", "version");
        const bool selected_japan = version && EqualAscii(version->text, "japan");
        if (selected_japan == japan) return;
        edits.push_back({"game", "version", japan ? "japan" : "world"});
    }
    UpdateIniFile(launch.configuration, before, edits);
}
}
