#pragma once
#include "launcher/update_check.h"

namespace cave::launcher::update {
bool PackagedInstallation(const fs::path& root, std::string_view version) noexcept;
void DownloadProgram(const fs::path& root, const Release& release);
void InstallProgram(const fs::path& root, const Release& release);
void RecoverProgram(const fs::path& root);
fs::path ArchivePath(const fs::path& root, const Release& release);
}
