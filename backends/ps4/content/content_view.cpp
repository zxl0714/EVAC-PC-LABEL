#include "content_view.h"
#include "common/catalogue.h"
#include "content_io.h"
#include "common/paths.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cwctype>
#include <limits>
#include <stdexcept>

namespace kt::content {
namespace {
namespace fs = std::filesystem;
[[noreturn]] void Invalid(const char* message) { throw std::runtime_error(message); }
using host::CheckPath;
using host::Open;
fs::path Root(const fs::path& path) {
    if (path.empty() || !path.is_absolute() || !CheckPath(path) || !fs::is_directory(path)) { Invalid("Content root must be an existing absolute directory"); }
    return fs::canonical(path);
}
fs::path Relative(std::string_view input) {
    const auto reject = [](const char* message) { throw InvalidPath(message); };
    if (input.empty() || input.size() > 4096) { reject("Invalid virtual content path"); }
    fs::path result;
    try {result = cave::FromUtf8(input);}
    catch (const std::runtime_error&) {throw InvalidPath("Invalid UTF-8 content path");}
    const auto wide = result.u16string();
    std::size_t start = 0;
    while (start < wide.size()) {
        const auto slash = wide.find(u'/', start), end = slash == std::u16string::npos ? wide.size() : slash;
        const auto part = wide.substr(start, end - start);
        if (part.empty() || part == u"." || part == u".." || part.size() > 255 || part.back() == u'.' || part.back() == u' ') { reject("Invalid content path component"); }
        for (const auto c : part) { if (c < 32 || std::u16string_view(u"\\:*?\"<>|").find(c) != std::u16string_view::npos) { reject("Invalid content path character"); } }
        auto stem = part.substr(0, part.find(u'.'));
        for (auto& c : stem) { c = static_cast<char16_t>(std::towupper(c)); }
        if (stem == u"CON" || stem == u"PRN" || stem == u"AUX" || stem == u"NUL" || stem == u"CONIN$" || stem == u"CONOUT$" ||
            (stem.size() == 4 && (stem.starts_with(u"COM") || stem.starts_with(u"LPT")) && stem[3] >= u'1' && stem[3] <= u'9')) { reject("Device names are not content files"); }
        if (slash == std::u16string::npos) { break; }
        start = slash + 1; if (start == wide.size()) { reject("Trailing content path separator"); }
    }
    if (result.is_absolute() || result.has_root_name() || result.has_root_directory()) { reject("Absolute host content paths are not accepted"); }
    return result;
}
Sfo ReadSfo(const fs::path& root) {
    auto file = Open(root, fs::path(L"sce_sys") / L"param.sfo");
    if (!file || file->Size() > 1024 * 1024) { Invalid("Missing or oversized content metadata"); }
    std::vector<std::byte> bytes(static_cast<std::size_t>(file->Size()));
    if (file->ReadAt(0, bytes) != bytes.size()) { Invalid("Incomplete content metadata"); }
    return Sfo::Parse(bytes);
}
std::string Required(const Sfo& sfo, std::string_view key) {
    const auto value = sfo.Text(key); if (!value) { Invalid("Missing or wrongly typed content metadata"); } return *value;
}
}
std::size_t ReadOnlyFile::ReadAt(std::uint64_t offset, std::span<std::byte> output) {
    std::unique_lock lock(mutex_);
    if (info_.directory) { Invalid("Cannot read content directory as a file"); }
    if (offset >= info_.size || output.empty()) { return 0; }
    const auto wanted = static_cast<std::size_t>((std::min)(info_.size - offset, static_cast<std::uint64_t>(output.size())));
    const auto original = offset < original_size_ ?
        static_cast<std::size_t>((std::min)(original_size_ - offset, static_cast<std::uint64_t>(wanted))) : 0;
    std::size_t total = ReadPhysical(offset, output.first(original));
    if (total == original && total < wanted && archive_tail_)
        total += archive_tail_->ReadAt(offset + total - original_size_, output.subspan(total, wanted - total));
    struct Applied { std::uint64_t offset,bytes; };
    std::array<Applied,16> applied; std::size_t applied_count{}; unsigned bit=1;
    if (read_patches_.size()>applied.size()) { Invalid("Too many content read overlays"); }
    for (const auto& patch : read_patches_) {
        const auto begin = (std::max)(offset, patch.offset);
        const auto end = (std::min)(offset + total, patch.offset + patch.replacement.size());
        if (begin < end) {
            std::memcpy(output.data() + static_cast<std::size_t>(begin - offset),
                patch.replacement.data() + static_cast<std::size_t>(begin - patch.offset), static_cast<std::size_t>(end - begin));
            if (!(reported_patches_ & bit)) {
                reported_patches_ |= bit;
                applied[applied_count++]={patch.offset,patch.replacement.size()};
            }
        }
        bit <<= 1;
    }
    lock.unlock();
    // Installation validates originals but does not prove a runtime read.
    // Report each applied range once per file handle, outside its I/O lock.
    for (std::size_t i=0;i<applied_count;++i)
        std::printf("{\"event\":\"native_content_read_overlay_applied\",\"archive_bytes\":%llu,\"patch_offset\":%llu,\"patch_bytes\":%llu,\"read_offset\":%llu,\"read_bytes\":%zu}\n",
                    static_cast<unsigned long long>(info_.size),static_cast<unsigned long long>(applied[i].offset),
                    static_cast<unsigned long long>(applied[i].bytes),static_cast<unsigned long long>(offset),total);
    return total;
}
void ReadOnlyFile::InstallReadPatches(std::shared_ptr<const ReadPatchSet> patches, std::string_view relative) {
    if (!read_patches_.empty()) { Invalid("Read overlays are immutable after file setup"); }
    std::vector<ReadPatch> selected;
    for (const auto& patch : patches->entries) {
        if (patch.path != relative) { continue; }
        if (info_.directory || info_.size != patch.file_size) { Invalid("Read overlay original file size differs"); }
        std::vector<std::byte> original(patch.replacement.size());
        if (ReadAt(patch.offset, original) != original.size() || ReadPatchHash(original) != patch.original_sha256) {
            Invalid("Read overlay original bytes differ from their expected SHA-256");
        }
        selected.push_back(patch);
    }
    read_patches_ = std::move(selected);
}
void ReadOnlyFile::AppendArchive(std::unique_ptr<ReadOnlyFile> tail) {
    if (!tail || archive_tail_ || info_.directory || tail->Info().directory || !tail->Size() ||
        tail->Size() > 512ull*1024*1024 || original_size_ > INT64_MAX-tail->Size())
        Invalid("Invalid X Arrange archive extension");
    info_.size += tail->Size();
    info_.allocation += tail->Info().allocation;
    archive_tail_ = std::move(tail);
}
ContentView::ContentView(const fs::path& app, const fs::path& patch, const fs::path& addons,
                         const fs::path& read_patches,bool merged_patch,const fs::path& arrange_archive)
    : app_(Root(app)), metadata_(ReadSfo(app_)) {
    title_ = Required(metadata_, "TITLE_ID"); content_ = Required(metadata_, "CONTENT_ID");
    if (!ValidContentIdentity(title_, content_)) { Invalid("Invalid application identity"); }
    auto category = Required(metadata_, "CATEGORY");
    if (category=="gp" && patch.empty()) {
        const auto version=cave::Ps4OverlayVersion(app_,metadata_,merged_patch);
        if (!version.empty()) {
            metadata_.SetText("APP_VER",version);
            if (!merged_patch) {category="gd";metadata_.SetText("CATEGORY",category);}
        }
    }
    if (merged_patch) {
        // Repacked complete applications can use the base SFO category. The
        // launcher verifies both archives before requesting a merged launch.
        if (!patch.empty() || (category != "gp" &&
            (category != "gd" || !Open(app_, L"ps4data_patch_body.bin") || !Open(app_, L"ps4data_patch_info.psb.m"))))
            Invalid("Merged content requires a single application root with the game update");
    } else if (category != "gd") { Invalid("The app root must contain a base application"); }
    if (!patch.empty()) {
        patch_ = Root(patch); const auto metadata = ReadSfo(patch_);
        if (Required(metadata, "CATEGORY") != "gp" || Required(metadata, "TITLE_ID") != title_ || Required(metadata, "CONTENT_ID") != content_) { Invalid("Patch does not belong to this application"); }
        if (const auto type = metadata.Integer("APP_TYPE"); type && type != metadata_.Integer("APP_TYPE")) { Invalid("Patch application type differs from base"); }
        metadata_.Overlay(metadata);
    }
    if (!addons.empty()) {
        const auto addon_root = Root(addons);
        std::vector<fs::path> paths;
        for (const auto& entry : fs::directory_iterator(addon_root)) {
            if (!CheckPath(entry.path())) { Invalid("Additional content disappeared during enumeration"); }
            if (entry.is_directory()) { paths.push_back(entry.path()); }
            if (paths.size() > 64) { Invalid("Too many additional content directories"); }
        }
        std::sort(paths.begin(), paths.end());
        for (const auto& path : paths) {
            const auto root = Root(path); const auto metadata = ReadSfo(root);
            const auto title_id = Required(metadata, "TITLE_ID"), content_id = Required(metadata, "CONTENT_ID");
            if (title_id != title_ || !ValidContentIdentity(title_id, content_id) || Required(metadata, "CATEGORY") != "ac") {
                Invalid("Unsupported or mismatched additional content");
            }
            const auto label = content_id.substr(20);
            if (std::any_of(addons_.begin(), addons_.end(), [&](const auto& item) { return item.label == label; })) { Invalid("Duplicate additional content label"); }
            addons_.push_back({label, root});
        }
    }
    // This title stores both optional modes in /app0. Its NoExtraData path
    // interprets the 16-byte field as a NUL-terminated local capability name.
    // These runtime labels are not PSN content IDs or network credentials.
    if (title_ == "CUSA09062" || title_ == "CUSA17078") {
        constexpr std::array labels{"KETSUIBUILTIN001", "KETSUIBUILTIN002"};
        constexpr std::array capabilities{"KETSUI_PS4_DLC1", "KETSUI_PS4_DLC2"};
        static_assert(sizeof("KETSUIBUILTIN001") == 17 && sizeof("KETSUI_PS4_DLC1") == 16);
        for (std::size_t i = 0; i < labels.size(); ++i) {
            if (std::any_of(addons_.begin(), addons_.end(), [&](const auto& item) { return item.label == labels[i]; })) {
                Invalid("Additional content uses a reserved built-in label");
            }
            Addon item{labels[i], {}, AddonStatus::NoExtraData};
            std::memcpy(item.capability.data(), capabilities[i], item.capability.size());
            addons_.push_back(std::move(item));
        }
    }
    if (!arrange_archive.empty()) {
        const auto version = Required(metadata_, "APP_VER");
        const bool supported = (title_ == "CUSA32997" && version == (merged_patch ? "01.04" : "01.00")) ||
            (title_ == "CUSA09062" && (merged_patch ? (version == "01.02" || version == "01.03") : version == "01.00")) ||
            (title_ == "CUSA17078" && !merged_patch && version == "01.00") ||
            (title_ == "CUSA10207" && !merged_patch && version == "01.00");
        if (!supported || !patch_.empty()) Invalid("Prepared archive does not match the selected game version");
        arrange_archive_ = Root(arrange_archive);
        arrange_merged_ = merged_patch;
        for (const auto* path : {"ps4data_info.psb.m", "ps4data_body.bin"}) {
            if (!OpenApp0(path)) Invalid("Missing prepared base archive file");
        }
        if (merged_patch) {
            for (const auto* path : {"ps4data_patch_info.psb.m", "ps4data_patch_body.bin"}) {
                if (!OpenApp0(path)) Invalid("Missing prepared update archive file");
            }
        }
    }
    if (!read_patches.empty()) {
        auto prepared = std::make_shared<ReadPatchSet>(ReadPatchSet::Load(read_patches));
        if (prepared->title != title_ || metadata_.Text("APP_VER") != prepared->version) { Invalid("Read overlay application identity differs"); }
        read_patches_ = std::move(prepared);
        // Validate every target before entering original code. A fresh open
        // also verifies the original range, so later content changes fail closed.
        std::string previous;
        for (const auto& item : read_patches_->entries) {
            if (item.path == previous) { continue; }
            if (!OpenApp0(item.path)) { Invalid("Read overlay original file is missing"); }
            previous = item.path;
        }
    }
}
std::unique_ptr<ReadOnlyFile> ContentView::OpenApp0(std::string_view path, bool allow_directory) const {
    const auto relative = path.empty() && allow_directory ? fs::path{} : Relative(path);
    const bool arrange = !arrange_archive_.empty();
    const bool arrange_update = arrange && arrange_merged_;
    if ((arrange && path == "ps4data_info.psb.m") ||
        (arrange_update && path == "ps4data_patch_info.psb.m")) {
        auto index=Open(arrange_archive_,relative);
        if (!index || index->Size()<8 || index->Size()>4*1024*1024)Invalid("Invalid prepared archive index");
        return index;
    }
    std::unique_ptr<ReadOnlyFile> file;
    if (!patch_.empty()) { file = Open(patch_, relative, allow_directory); }
    if (!file) { file = Open(app_, relative, allow_directory); }
    if (file && read_patches_) {
        const auto name = relative.generic_u8string();
        file->InstallReadPatches(read_patches_, {reinterpret_cast<const char*>(name.data()), name.size()});
    }
    if (file && ((arrange && path == "ps4data_body.bin") ||
                 (arrange_update && path == "ps4data_patch_body.bin")))
        file->AppendArchive(Open(arrange_archive_, relative));
    return file;
}
std::unique_ptr<ReadOnlyFile> ContentView::OpenAddon(std::size_t index, std::string_view path, bool allow_directory) const {
    if (index >= addons_.size() || addons_[index].status != AddonStatus::Installed) { return {}; }
    return Open(addons_[index].root, path.empty() && allow_directory ? fs::path{} : Relative(path), allow_directory);
}
bool ContentView::EntitlementKey(std::size_t index, std::array<std::byte, 16>& output) const {
    if (index >= addons_.size()) { return false; }
    if (addons_[index].status == AddonStatus::NoExtraData) { output = addons_[index].capability; return true; }
    auto file = Open(addons_[index].root, L"entitlement.key");
    if (!file) { return false; }
    if (file->Size() != output.size()) { Invalid("Entitlement key must contain exactly 16 bytes"); }
    std::array<std::byte, 16> value{};
    if (file->ReadAt(0, value) != value.size()) { Invalid("Incomplete entitlement key"); }
    output = value; return true;
}
}
