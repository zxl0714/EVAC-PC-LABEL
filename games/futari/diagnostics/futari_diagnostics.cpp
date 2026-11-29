// Title-specific module hooks use the collection's shared crash reporter.
#include "futari_diagnostics.h"
#ifdef _WIN32
#include "diagnostics/crash_reporter.h"
#else
#include <rex/logging.h>
#endif
void FutariDiagnosticsModule(const char* path,const char* phase,uint64_t memory_base,uint32_t image_base,uint32_t image_size) {
#ifdef _WIN32
    cave::xbox360::CrashModule(path,phase,memory_base,image_base,image_size);
#else
    REXLOG_INFO("Futari module {}: {} host_base={:X} image_base={:08X} size={:08X}",phase,path,memory_base,image_base,image_size);
#endif
}
