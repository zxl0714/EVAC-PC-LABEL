#pragma once
#include "prepared_cache.h"
namespace cave::ps4 {
void InstallGuestFaultDiagnostics();
int RunGuestProcess(const PreparedGame& prepared);
}
