#pragma once
#include "common/sdl_game_exit.h"
#include <rex/ui/window.h>
#include <rex/ui/windowed_app_context.h>
#include <atomic>
#include <functional>
#include <limits>
#include <thread>

namespace cave::xbox360 {
class LinuxGameExit final : public rex::ui::WindowInputListener, public rex::ui::WindowListener {
public:
    static std::unique_ptr<LinuxGameExit> Attach(rex::ui::Window& window, const Ini& config,
                                                std::string_view game, std::function<void()> close) {
        auto result = std::unique_ptr<LinuxGameExit>(new LinuxGameExit(window, std::move(close)));
        result->exit_.Configure(config, game);
        if (!result->exit_.Enabled()) return {};
        if (result->exit_.HasController()) result->StartControllerPolling();
        window.AddListener(result.get());
        window.AddInputListener(result.get(), std::numeric_limits<size_t>::max());
        return result;
    }
    ~LinuxGameExit() override {
        if (poller_.joinable()) { poller_.request_stop(); poller_.join(); }
        if (poll_) poll_->owner = nullptr;
        window_.RemoveInputListener(this);
        window_.RemoveListener(this);
    }

    void OnLostFocus(rex::ui::UISetupEvent&) override { exit_.Reset(); }
    void OnKeyDown(rex::ui::KeyEvent& event) override {
        const auto key = static_cast<uint16_t>(event.virtual_key());
        if (!event.prev_state() && window_.HasFocus() && exit_.Key(launcher::ExitVirtualKey(key), key, true)) {
            event.set_handled(true);
            close_();
        }
    }
    void OnKeyUp(rex::ui::KeyEvent& event) override {
        const auto key = static_cast<uint16_t>(event.virtual_key());
        exit_.Key(launcher::ExitVirtualKey(key), key, false);
    }

private:
    LinuxGameExit(rex::ui::Window& window, std::function<void()> close)
        : window_(window), close_(std::move(close)) {}

    // ReX owns the SDL event loop. Only schedule a poll when a player bound a
    // stick shortcut, and keep at most one outstanding call while the UI is busy.
    struct Poll {
        LinuxGameExit* owner{}; // Only accessed on the UI thread.
        std::atomic_bool pending{};
    };
    void StartControllerPolling() {
        poll_ = std::make_shared<Poll>();
        poll_->owner = this;
        poller_ = std::jthread([poll=poll_, &ui=window_.app_context()](std::stop_token stop) {
            while (!stop.stop_requested()) {
                if (!poll->pending.exchange(true) && !ui.CallInUIThreadDeferred([poll] {
                    poll->pending = false;
                    auto* owner = poll->owner;
                    if (owner && owner->exit_.PollController(owner->window_.HasFocus())) owner->close_();
                })) return;
                std::this_thread::sleep_for(std::chrono::milliseconds(12));
            }
        });
    }
    rex::ui::Window& window_;
    std::function<void()> close_;
    SdlGameExit exit_;
    std::shared_ptr<Poll> poll_;
    std::jthread poller_;
};
}
