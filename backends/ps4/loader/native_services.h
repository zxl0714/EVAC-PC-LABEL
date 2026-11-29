#pragma once
#include "image_reader.h"
#include "../native_audio.h"
#include "../native_avplayer.h"
#include "../native_content.h"
#include "../native_cxx.h"
#include "../native_dialogs.h"
#include "../native_equeue.h"
#include "../native_event_flag.h"
#include "../native_files.h"
#include "../native_fios.h"
#include "../native_format.h"
#include "../native_gnm.h"
#include "../native_libc.h"
#include "../native_libc_time.h"
#include "../native_math.h"
#include "../native_memory.h"
#include "../native_mspace.h"
#include "../native_ngs2.h"
#include "../native_np.h"
#include "../native_pad.h"
#include "../native_profile.h"
#include "../native_rtc.h"
#include "../native_screenshot.h"
#include "../native_semaphore.h"
#include "../native_storage.h"
#include "../native_sync.h"
#include "../native_text.h"
#include "../native_threads.h"
#include "../native_time.h"
#include "../native_user.h"
#include "../native_video.h"

namespace cave::ps4 {
// Library-qualified OS services are identical on both hosts. The loader owns
// process-local imports such as PRX handles, the stack canary and finalizers.
inline std::uint64_t ResolveNativeService(const Import &symbol) {
    if (symbol.type != 2)
        return 0;
    for (auto resolve :
         {ResolveGnmImport, ResolveSystemStatusImport, ResolveRtcImport, ResolveFiosImport, ResolveFileImport,
          ResolveContentImport, ResolveNgs2Import, ResolveAvPlayerImport, ResolveAudioImport, ResolveNpImport,
          ResolvePadImport, ResolveVideoImport, ResolveStorageImport, ResolveScreenshotImport,
          ResolveUserImport, ResolveDialogImport, ResolveEventFlagImport, ResolveLibcCalendarImport}) {
        if (const auto address = resolve(symbol.nid, symbol.library, symbol.module))
            return address;
    }
    if (symbol.library == "libkernel" && symbol.module == "libkernel") {
        for (auto resolve :
             {ResolveProfileImport, ResolveEqueueImport, ResolveMemoryImport, ResolveTimeImport,
              ResolveMutexImport, ResolveSemaphoreImport, ResolveThreadImport}) {
            if (const auto address = resolve(symbol.nid))
                return address;
        }
    } else if (symbol.library == "libc" && symbol.module == "libc") {
        for (auto resolve : {ResolveMathImport, ResolveCxxGuardImport, ResolveLibcMemoryImport,
                             ResolveTextImport, ResolveFormatImport, ResolveMspaceImport}) {
            if (const auto address = resolve(symbol.nid))
                return address;
        }
    }
    return 0;
}
} // namespace cave::ps4
