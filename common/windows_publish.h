#pragma once
#include <windows.h>
#include <chrono>
#include <filesystem>
#include <thread>

namespace cave {
// Readers and file scanners can briefly prevent an atomic rename on Windows.
template<class BeforeAttempt>
DWORD PublishWindowsPath(const std::filesystem::path& source,const std::filesystem::path& target,
                         bool replace_existing, BeforeAttempt before_attempt) {
  const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace_existing ? MOVEFILE_REPLACE_EXISTING : 0);
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
  for(;;) {
    before_attempt();
    if(MoveFileExW(source.c_str(),target.c_str(),flags))return ERROR_SUCCESS;
    const DWORD error=GetLastError();
    if((error!=ERROR_SHARING_VIOLATION && error!=ERROR_ACCESS_DENIED) ||
        (!replace_existing && GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES) ||
        std::chrono::steady_clock::now()>=deadline)
      return error;
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
  }
}

template<class BeforeAttempt>
DWORD PublishNewDirectory(const std::filesystem::path& source,const std::filesystem::path& target,
                          BeforeAttempt before_attempt) {
  return PublishWindowsPath(source, target, false, before_attempt);
}
}
