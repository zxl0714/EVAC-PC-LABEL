#pragma once
#include "common/paths.h"
#include <nlohmann/json.hpp>
#include <map>

namespace cave::launcher::reports {
using ReportNotes = std::map<std::string, std::string>;
// The caller validates the selected session against the collection's log list.
std::string BuildLogArchive(const fs::path& session, nlohmann::json metadata,
                            const ReportNotes& diagnostics = {});
}
