#pragma once
#include "common/paths.h"

namespace cave::launcher::reports {
// A reader holds this while packaging a session. Cleanup takes exclusive access.
class LogAccess {
public:
    LogAccess(const fs::path& logs, bool exclusive);
    ~LogAccess();
    LogAccess(const LogAccess&) = delete;
    LogAccess& operator=(const LogAccess&) = delete;
private:
    intptr_t handle_{-1};
};
void PruneLogs(const fs::path& root) noexcept;
}
