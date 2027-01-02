#pragma once
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <mutex>
namespace cave::xbox360 {
// The guest continues to run while the system UI is open. Titles decide
// whether to pause immediately or after completing their scene transition.
class Guide {
    static inline std::mutex lock;
    static inline bool open{};
public:
    static bool Active() {std::lock_guard guard(lock); return open;}
    enum class Action { Toggle, Open, Close };
    static bool Change(Action action=Action::Toggle) {
        std::lock_guard guard(lock);
        if((action==Action::Open && open) || (action==Action::Close && !open))return false;
        auto* runtime=rex::Runtime::instance();
        auto* kernel=runtime?runtime->kernel_state():nullptr;
        if(!kernel)return false;
        open=!open;
        kernel->BroadcastNotification(9,open);
        return true;
    }
};
}
