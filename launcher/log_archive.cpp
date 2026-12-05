#include "log_archive.h"
#include <nlohmann/json.hpp>
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#include <io.h>
#include <share.h>
#include <fcntl.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace cave::launcher::reports {
namespace {
constexpr size_t MiB = 1024 * 1024;
constexpr size_t MaxArchive = 32 * MiB, MaxText = 128 * MiB, MaxFiles = 250;
constexpr size_t CompactText = 20 * MiB, MaxExcerpt = 4 * MiB;
struct Oversize {};
struct Source {
    std::string name;
    fs::path path;
    const std::string* note{};
    uintmax_t size{};
};
using Stream = std::unique_ptr<FILE, decltype(&std::fclose)>;
Stream OpenLog(const fs::path& root, const fs::path& path) {
    if (IsLinkedPath(path) || !Within(fs::canonical(path), root))
        throw std::runtime_error("Invalid log path");
#ifdef _WIN32
    Stream stream(_wfsopen(path.c_str(), L"rb", _SH_DENYNO), std::fclose);
    if (!stream) throw std::runtime_error("Cannot open log");
    const auto handle=reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stream.get())));
    std::wstring resolved(32768, L'\0');
    const auto length=GetFinalPathNameByHandleW(handle,resolved.data(),DWORD(resolved.size()),FILE_NAME_NORMALIZED);
    if (!length || length>=resolved.size() || GetFileType(handle)!=FILE_TYPE_DISK)
        throw std::runtime_error("Invalid log file");
    resolved.resize(length);
    if (resolved.starts_with(LR"(\\?\UNC\)")) resolved=L"\\\\"+resolved.substr(8);
    else if (resolved.starts_with(LR"(\\?\)")) resolved.erase(0,4);
    if (!Within(fs::canonical(resolved),root)) throw std::runtime_error("Invalid log path");
#else
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    struct stat status{};
    if (fd < 0) throw std::runtime_error("Cannot open log");
    Stream stream(fdopen(fd, "rb"), std::fclose);
    if (!stream) { close(fd); throw std::runtime_error("Cannot read log"); }
    if (fstat(fd, &status) || !S_ISREG(status.st_mode) ||
        !Within(fs::canonical("/proc/self/fd/" + std::to_string(fd)), root))
        throw std::runtime_error("Invalid log file");
#endif
    return stream;
}

class Zip {
public:
    Zip() {
        zip_.m_pIO_opaque = this;
        zip_.m_pWrite = [](void* context, mz_uint64 offset, const void* data, size_t size) -> size_t {
            auto& self = *static_cast<Zip*>(context);
            if (size > MaxArchive - self.bytes_.size()) { self.oversize_ = true; return 0; }
            if (offset != self.bytes_.size()) return 0;
            try { self.bytes_.append(static_cast<const char*>(data), size); return size; }
            catch (...) { return 0; }
        };
        Check(mz_zip_writer_init(&zip_, 0));
    }
    ~Zip() { mz_zip_writer_end(&zip_); }
    void Text(const std::string& name, std::string_view text) {
        Check(mz_zip_writer_add_mem(&zip_, name.c_str(), text.data(), text.size(), MZ_DEFAULT_COMPRESSION));
    }
    void File(const std::string& name, FILE* file, uintmax_t size) {
        Check(mz_zip_writer_add_cfile(&zip_, name.c_str(), file, size, nullptr, nullptr, 0,
                                     MZ_DEFAULT_COMPRESSION, nullptr, 0, nullptr, 0));
    }
    std::string Finish() { Check(mz_zip_writer_finalize_archive(&zip_)); return std::move(bytes_); }
private:
    void Check(bool ok) {
        if (oversize_) throw Oversize{};
        if (!ok) throw std::runtime_error("Cannot write log archive");
    }
    mz_zip_archive zip_{};
    std::string bytes_;
    bool oversize_{};
};

bool TextFile(const fs::path& file) {
    constexpr std::array extensions{".log", ".txt", ".json", ".jsonl", ".ini", ".csv"};
    return std::ranges::find(extensions, Utf8(file.extension())) != extensions.end();
}
int Priority(const Source& source) {
    const auto name = source.name.substr(source.name.find_last_of('/') + 1);
    if (source.note || name == "run.ini" || name == "run.json" || name == "result.json" ||
        name == "launcher-exit.txt" || name.find("crash") != name.npos || name.find("error") != name.npos) return 0;
    if (name.starts_with("stderr")) return 1;
    if (name.starts_with("stdout")) return 2;
    return 3;
}
// Keep the launch and failure tails. Use part of the allowance for errors in the middle.
std::string Excerpt(FILE* file, uintmax_t size, size_t budget) {
    std::string result(budget / 4, '\0');
    result.resize(std::fread(result.data(), 1, result.size(), file));
    const size_t tail = budget / 2;
    const auto tailOffset = size - tail;
    const auto readAt = [&](uintmax_t offset) {
#ifdef _WIN32
        return _fseeki64(file, static_cast<int64_t>(offset), SEEK_SET);
#else
        return fseeko(file, static_cast<off_t>(offset), SEEK_SET);
#endif
    };
    result += "\n[... middle omitted; selected error context follows ...]\n";
    std::array<char, 8192> buffer{};
    std::string previous;
    bool after = false;
    size_t allowance = budget / 4 - 160;
    uintmax_t offset = result.size();
    while (allowance && offset < tailOffset && std::fgets(buffer.data(), int(buffer.size()), file)) {
        std::string_view line(buffer.data());
        offset += std::max<size_t>(1, line.size());
        const bool error = line.find("\"error\":0") == line.npos && line.find("\"error\":null") == line.npos &&
            (line.find("error") != line.npos || line.find("ERROR") != line.npos ||
             line.find("fatal") != line.npos || line.find("exception") != line.npos ||
             line.find("assert") != line.npos || line.find("failed") != line.npos);
        if (error || after) {
            if (error && !after) {
                const auto count = std::min(allowance, previous.size());
                result.append(previous, 0, count); allowance -= count;
            }
            const auto count = std::min(allowance, line.size());
            result.append(line.substr(0, count)); allowance -= count;
        }
        after = error;
        previous.assign(line);
    }
    if (readAt(tailOffset)) throw std::runtime_error("Cannot seek in log");
    result += "\n[... end of original log ...]\n";
    const auto start = result.size();
    result.resize(start + tail);
    result.resize(start + std::fread(result.data() + start, 1, tail, file));
    if (std::ferror(file)) throw std::runtime_error("Cannot read log excerpt");
    return result;
}
}

std::string BuildLogArchive(const fs::path& session, nlohmann::json metadata, const ReportNotes& diagnostics) {
    if (IsLinkedPath(session)) throw std::runtime_error("Invalid log session");
    const auto root = fs::canonical(fs::is_directory(session) ? session : session.parent_path());
    std::vector<Source> sources;
    auto collect = [&](const fs::path& path) {
        const auto relative = path.lexically_relative(root).generic_u8string();
        std::string name(relative.begin(), relative.end());
        if (name.find_first_of("\\:") != name.npos) throw std::runtime_error("Invalid log filename");
        if (!diagnostics.contains(name)) sources.push_back({name, path, nullptr, fs::file_size(path)});
    };
    if (fs::is_directory(session)) {
        for (auto it = fs::recursive_directory_iterator(session); it != fs::recursive_directory_iterator(); ++it) {
            if (it.depth() >= 3 || IsLinkedPath(it->path())) it.disable_recursion_pending();
            if (fs::is_regular_file(it->symlink_status()) && !IsLinkedPath(it->path()) && TextFile(it->path()))
                collect(it->path());
        }
    } else if (fs::is_regular_file(session) && TextFile(session)) collect(session);
    if (sources.empty() && std::ranges::none_of(diagnostics, [](const auto& note){return note.first.starts_with("auto-crash-");}))
        throw std::runtime_error("This session has no text logs");
    for (const auto& [name, text] : diagnostics) sources.push_back({name, {}, &text, text.size()});
    std::ranges::sort(sources, [](const auto& a, const auto& b) {
        return std::tuple(Priority(a), a.size, a.name) < std::tuple(Priority(b), b.size, b.name);
    });
    auto pack = [&](bool compact) {
        Zip zip;
        size_t files = 0, bytes = 0, omitted = 0;
        std::string selection;
        for (const auto& source : sources) {
            const auto name = "logs/" + source.name;
            if (!compact && (files == MaxFiles || source.size > MaxText - bytes)) throw Oversize{};
            if (compact && (files == MaxFiles - 1 || CompactText - bytes < 1024)) { ++omitted; continue; }
            const size_t budget = compact ? std::min(MaxExcerpt, CompactText - bytes) : MaxText;
            if (source.note) {
                const auto text = std::string_view(*source.note).substr(0, budget);
                zip.Text(name, text); bytes += text.size();
            } else {
                const auto stream = OpenLog(root, source.path);
                if (source.size <= budget) {
                    zip.File(name, stream.get(), source.size); bytes += size_t(source.size);
                } else {
                    const auto text = Excerpt(stream.get(), source.size, budget);
                    zip.Text(name, text); bytes += text.size();
                }
            }
            if (source.size > budget) selection += source.name + ": " + std::to_string(source.size) + " original bytes\n";
            ++files;
        }
        if (compact) {
            selection = "Diagnostic excerpts. Files omitted: " + std::to_string(omitted) + "\nTruncated logs:\n" + selection;
            // Use a name distinct from every player's file.
            std::string name = "upload-selection.txt";
            while (std::ranges::any_of(sources, [&](const auto& s){ return s.name == name; })) name = "_" + name;
            zip.Text("logs/" + name, selection); bytes += selection.size(); ++files;
        }
        metadata["files"] = files; metadata["bytes"] = bytes;
        zip.Text("report.json", metadata.dump());
        return zip.Finish();
    };
    uintmax_t total=0;
    for (const auto& source:sources) {
        if (source.size>MaxText-total || sources.size()>MaxFiles) return pack(true);
        total+=source.size;
    }
    try { return pack(false); }
    catch (const Oversize&) { return pack(true); }
}
}
