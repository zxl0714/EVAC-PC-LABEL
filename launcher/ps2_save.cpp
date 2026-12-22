#include "ps2_save.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <set>
#include <stdexcept>

namespace cave::launcher {
namespace {
using Header = std::array<unsigned char, 512>;
constexpr size_t kCardSize = 8 * 1024 * 1024;

std::string_view SavePrefix(std::string_view game) {
    if (game == "rtype-final") return "BASLUS-20780";
    if (game == "espgaluda") return "BISLPS-25352";
    if (game == "daioujou-ps2") return "BISLPS-25233";
    if (game == "ibara") return "BISLPM-66301";
    throw std::runtime_error("This game does not support PS2 memory cards.");
}

struct Entry { std::string name; size_t size; };

// EMS PSU uses memory card directory entries, then file data in 1 KiB clusters.
Entry ReadEntry(std::istream& input, bool directory) {
    Header bytes{};
    if (!input.read(reinterpret_cast<char*>(bytes.data()), bytes.size()) ||
        (bytes[0] & 0x30) != (directory ? 0x20 : 0x10))
        throw std::runtime_error("Invalid or incomplete PSU entry.");
    const auto first = bytes.begin() + 64;
    const auto last = std::find(first, first + 32, 0);
    const auto size = size_t(bytes[4]) | size_t(bytes[5]) << 8 |
                      size_t(bytes[6]) << 16 | size_t(bytes[7]) << 24;
    return {std::string(first, last), size};
}

std::string NameKey(const std::string& name) {
    const auto invalid = [] { throw std::runtime_error("Invalid PSU save name."); };
    if (name.empty() || name.back() == '.' || name.back() == ' ' ||
        name.find_first_of("<>:\"/\\|?*") != name.npos) invalid();
    auto key = name;
    for (auto& c : key) {
        if (c < 32 || c > 126) invalid();
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    }
    auto stem = key.substr(0, key.find('.'));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
        (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
         stem.back() >= '0' && stem.back() <= '9')) invalid();
    return key;
}
}

fs::path ImportPs2Save(const GamePaths& paths, std::string_view game, const fs::path& source) {
    GameSession session(paths.root);
    ValidateOutputs(paths);
    if (!fs::is_regular_file(source) || fs::file_size(source) > kCardSize + kCardSize / 2)
        throw std::runtime_error("Invalid PSU file size.");
    std::ifstream input(source, std::ios::binary);
    const auto folder = ReadEntry(input, true);
    NameKey(folder.name);
    if (!folder.name.starts_with(SavePrefix(game)) &&
        !(game == "rtype-final" && folder.name.starts_with("BESLES-51952")))
        throw std::runtime_error("This save does not match the selected PS2 game or region.");
    if (folder.size < 3 || folder.size > 8192 ||
        ReadEntry(input, true).name != "." || ReadEntry(input, true).name != "..")
        throw std::runtime_error("Invalid PSU directory.");

    const auto card = paths.profile / "mc0";
    const auto dest = card / folder.name;
    if (IsLinkedPath(card) || IsLinkedPath(dest) || (fs::exists(dest) && !fs::is_directory(dest)))
        throw std::runtime_error("Invalid memory card path.");
    fs::create_directories(card);
    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    const auto stage = paths.profile / ("psu-import-" + stamp);
    if (!fs::create_directory(stage)) throw std::runtime_error("Cannot stage the save.");
    fs::path backup;
    try {
        std::set<std::string> files;
        size_t remaining = kCardSize;
        for (size_t i = 2; i < folder.size; ++i) {
            const auto entry = ReadEntry(input, false);
            if (!files.insert(NameKey(entry.name)).second || entry.size > remaining)
                throw std::runtime_error("Duplicate or oversized PSU entry.");
            remaining -= entry.size;
            std::ofstream out;
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out.open(stage / entry.name, std::ios::binary);
            std::array<char, 1024> cluster{};
            for (size_t pos = 0; pos < entry.size; pos += cluster.size()) {
                if (!input.read(cluster.data(), cluster.size()))
                    throw std::runtime_error("Truncated PSU file data.");
                out.write(cluster.data(), std::min(entry.size - pos, cluster.size()));
            }
            out.close();
        }
        if (input.peek() != EOF || input.bad()) throw std::runtime_error("Invalid PSU file length.");
        input.close();
        if (fs::exists(dest)) {
            backup = paths.profile / (folder.name + ".backup-" + stamp);
            if (fs::exists(backup)) throw std::runtime_error("Save backup already exists.");
            fs::rename(dest, backup);
        }
        try { fs::rename(stage, dest); }
        catch (...) {
            if (!backup.empty()) fs::rename(backup, dest);
            throw;
        }
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(stage, ignored);
        throw;
    }
    return backup;
}
} // namespace cave::launcher
