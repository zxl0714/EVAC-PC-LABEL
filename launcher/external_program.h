#pragma once
#include "common/paths.h"

namespace cave::launcher {
inline fs::path ExternalProgram(const fs::path& root, std::string_view relative) {
#ifdef _WIN32
    return DataChild(root, relative);
#else
    auto native = FromUtf8(relative);
    native.replace_extension();
    const auto direct = DataChild(root, Utf8(native));
    std::error_code error;
    if (fs::is_regular_file(direct, error)) return direct;

    // Upstream Linux tarballs have a wrapper directory. Prefer a flat installation;
    // if several extracted versions exist, let the user choose which one to keep.
    const auto directory = direct.parent_path();
    fs::path match;
    fs::directory_iterator it(directory, fs::directory_options::skip_permission_denied, error), end;
    for (; !error && it != end; it.increment(error)) {
        std::error_code status_error;
        const auto& entry = *it;
        if (entry.is_symlink(status_error) || !entry.is_directory(status_error)) continue;
        const auto candidate = entry.path() / direct.filename();
        if (!fs::is_regular_file(candidate, status_error)) continue;
        const auto resolved = fs::canonical(candidate, status_error);
        if (status_error || !Within(resolved, directory)) continue;
        if (!match.empty()) return direct;
        match = candidate;
    }
    return error || match.empty() ? direct : match;
#endif
}
}
