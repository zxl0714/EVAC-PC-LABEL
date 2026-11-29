#include "native_video.h"
#ifdef _WIN32
#include "common/window_geometry.h"
#include "common/windows_fullscreen_cursor.h"
#include <windows.h>
#else
#include "video/sdl_window.h"
#endif
#include "native_async_log.h"
#include "native_diagnostics.h"
#include "native_host_timing.h"
#include "native_user.h"
#include "native_profile.h"
#include "native_memory.h"
#include "native_display_clock.h"
#include "native_equeue.h"
#include "native_pad.h"
#include "native_audio.h"
#include "graphics/display_layout.h"
#include "graphics/vulkan_device.h"
#include "graphics/shader_compiler.h"
#include "native_gpu.h"
#include "native_gnm.h"
#include "native_resident_gpu.h"
#include "diagnostics/monotonic_clock.h"

#include "diagnostics/timing_trace.h"
#include <cinttypes>
#include <algorithm>
#include <atomic>
#include <array>
#include <cstddef>
#include <condition_variable>
#include <cstdio>
#include <limits>
#include <memory>
#include <map>
#include <mutex>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>
#include <thread>

#define KT_SYSV __attribute__((sysv_abi))

namespace {
constexpr int kValue = static_cast<int>(0x80290001u);
constexpr int kAddress = static_cast<int>(0x80290002u);
constexpr int kBusy = static_cast<int>(0x80290009u);
constexpr int kHandle = static_cast<int>(0x8029000bu);
constexpr int kMemory = static_cast<int>(0x8029100cu);
constexpr int kFatal = static_cast<int>(0x802900ffu);
#ifdef _WIN32
constexpr wchar_t kClass[] = L"KetsuiNativeVideo";
constexpr UINT kFinish = WM_APP + 210;
constexpr UINT kDeathLabelView = WM_APP + 211;
constexpr LONG kStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;

bool IsTimelineMarkerKey(UINT message, WPARAM key, LPARAM flags) noexcept {
    return message == WM_KEYDOWN && key == VK_F8 && !(flags & (1ll << 30));
}

#endif

void RecordTimelineMarker() {
    static std::atomic<std::uint64_t> next_id{1};
    const auto id = next_id.fetch_add(1, std::memory_order_relaxed);
    const auto clock = kt::diagnostics::MonotonicMicroseconds();
    NativeLogf("{\"event\":\"native_timeline_marker\",\"id\":%" PRIu64 ",\"clock_us\":%" PRIu64 ",\"source\":\"F8\"}\n", id, clock);
}

// A virtual SDR output mode for the guest, independent of resized PC client
// area. Refresh=UNKNOWN until a real presentation clock is connected.
struct Resolution {
    std::int32_t full_width, full_height, pane_width, pane_height;
    std::uint64_t refresh;
    float diagonal_inches;
    std::uint16_t flags, reserved0;
    std::uint32_t reserved1[3], tail_padding;
};
static_assert(sizeof(Resolution) == 48 && offsetof(Resolution, refresh) == 16);

using BufferAttribute = kt::gfx::DisplayAttribute;

struct MemoryPin {
    void* address{};
    std::uint64_t physical{};
    MemoryPin() = default;
    MemoryPin(const MemoryPin&) = delete;
    MemoryPin& operator=(const MemoryPin&) = delete;
    MemoryPin(MemoryPin&& other) noexcept : address(std::exchange(other.address, nullptr)), physical(other.physical) {}
    MemoryPin& operator=(MemoryPin&& other) noexcept {
        if (address) { ReleaseNativeMemoryRange(address, 0x33); }
        address = std::exchange(other.address, nullptr); physical = other.physical;
        return *this;
    }
    ~MemoryPin() { if (address) { ReleaseNativeMemoryRange(address, 0x33); } }
    bool Retain(void* pointer, std::uint64_t bytes) {
        if (!RetainNativeMemoryRange(pointer, bytes, &physical, 0x33)) { return false; }
        address = pointer; return true;
    }
};
struct DisplaySurface {
    kt::gfx::VulkanDevice* device;
    kt::gfx::DisplayLayout layout;
    std::uint64_t id;
    DisplaySurface(kt::gfx::VulkanDevice* owner, const kt::gfx::DisplayLayout& description)
        : device(owner), layout(description), id(owner ? owner->CreateDisplayImage(description) : 0) {}
    ~DisplaySurface() {
        try { if (device) { device->DestroyDisplayImage(id); } }
        catch (...) { UnsupportedApi("native_video_image_release_failure", id, nullptr); }
    }
};
struct DisplayBuffer { MemoryPin memory; std::shared_ptr<DisplaySurface> surface; };
struct DisplayGroup {
    int first{};
    std::vector<DisplayBuffer> buffers;
};

struct WindowJob
#ifndef _WIN32
    : kt::video::SdlWindow
#endif
{
    NativeDisplaySettings display;
    std::array<std::atomic<std::uint64_t>, 16> buffer_labels{};
    std::shared_ptr<NativeDisplayClock> clock;
#ifdef _WIN32
    cave::FullscreenCursor cursor;
    HANDLE ready{}, quit{}, thread{};
    std::atomic<HWND> window{};
    HWND death_label_view{}; // UI thread; the parent owns its lifetime.
#endif
    std::atomic<bool> death_label_keys_active{};
    std::mutex key_mutex;
    std::array<cave::DeathLabelKeyEvent,128> key_events{};
    unsigned key_count{};

    void* ResidentSurface() {
#ifdef _WIN32
        return window.load();
#else
        return &surface;
#endif
    }

    void QueueKey(unsigned code,bool down,uint16_t buttons=0) {
        std::lock_guard lock(key_mutex);
        if (!code || key_count==key_events.size()) {
            key_events[0]={};
            key_count=1;
        }
        if (code) key_events[key_count++]={code,down,buttons};
    }
    static unsigned ReadKeys(void* context,cave::DeathLabelKeyEvent* result,unsigned capacity) noexcept {
        auto& job=*static_cast<WindowJob*>(context);
        std::lock_guard lock(job.key_mutex);
        const auto count=std::min(capacity,job.key_count);
        std::copy_n(job.key_events.begin(),count,result);
        std::move(job.key_events.begin()+count,job.key_events.begin()+job.key_count,job.key_events.begin());
        job.key_count-=count;
        return count;
    }
    std::atomic<bool> renderer_active{}, zero_extent_waiting{}, startup_visible{true};
    bool visible = true;
#ifdef _WIN32
    std::atomic<unsigned> width{}, height{}, toggles{};
    std::atomic<bool> fullscreen{}, quit_requested{};
    std::atomic<DWORD> failure{};
    WINDOWPLACEMENT saved{}; // UI-thread-only
    LONG_PTR saved_style{};
    ~WindowJob() {
        if (ready) { CloseHandle(ready); }
        if (quit) { CloseHandle(quit); }
        if (thread) { CloseHandle(thread); }
    }
#endif
};
struct VideoState {
    NativeDisplaySettings display;
    std::mutex mutex;
    std::condition_variable window_returned;
    bool window_borrowed{};
    std::shared_ptr<WindowJob> active;
    // Retain only the last port's label metadata, not its HWND, clock or OS
    // handles. Already-built commands may still carry those label addresses.
    std::shared_ptr<WindowJob> closed;
    int closed_handle{}, stopping_handle{};
    int handle{}, next = 1;
    bool startup_hidden{};
    bool diagnostic_unpaced{};
    // Groups (and their memory pins) are destroyed before their Vulkan owner.
    std::unique_ptr<kt::gfx::VulkanDevice> graphics;
    std::map<std::uint64_t, std::weak_ptr<DisplaySurface>> surface_cache;
    std::array<DisplayGroup, 4> groups;
};
VideoState& State() { static VideoState state; return state; }

#ifdef _WIN32
bool ToggleFullscreen(HWND window, WindowJob& job) {
    if (!job.fullscreen.load()) {
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        job.saved.length = sizeof(job.saved);
        if (!GetWindowPlacement(window, &job.saved) || !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) { return false; }
        job.saved_style = GetWindowLongPtrW(window, GWL_STYLE);
        SetLastError(0);
        if (!SetWindowLongPtrW(window, GWL_STYLE, job.saved_style & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW)) && GetLastError()) { return false; }
        const auto& bounds = monitor.rcMonitor;
        if (!SetWindowPos(window, nullptr, bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
                          SWP_FRAMECHANGED | SWP_NOOWNERZORDER | SWP_NOZORDER)) {
            SetWindowLongPtrW(window, GWL_STYLE, job.saved_style);
            SetWindowPlacement(window, &job.saved);
            return false;
        }
        job.fullscreen.store(true);
    } else {
        SetLastError(0);
        if (!SetWindowLongPtrW(window, GWL_STYLE, job.saved_style) && GetLastError()) { return false; }
        if (!SetWindowPlacement(window, &job.saved) || !SetWindowPos(window, nullptr, 0, 0, 0, 0,
             SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOOWNERZORDER | SWP_NOZORDER)) { return false; }
        job.fullscreen.store(false);
    }
    job.cursor.FullscreenChanged(window, job.fullscreen.load());
    ++job.toggles;
    std::printf("{\"event\":\"native_video_fullscreen\",\"enabled\":%s,\"client_width\":%u,\"client_height\":%u}\n",
                job.fullscreen.load() ? "true" : "false", job.width.load(), job.height.load());
    return true;
}

LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    auto* job = reinterpret_cast<WindowJob*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        job = static_cast<WindowJob*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(job));
        NativePadAttachWindow(window);
    }
    if (!job) { return DefWindowProcW(window, message, wparam, lparam); }
    if (message == kDeathLabelView) {
        job->death_label_keys_active=false;
        job->QueueKey(0,false);
        if (!wparam) {
            if (job->death_label_view) ShowWindow(job->death_label_view, SW_HIDE);
            return 0;
        }
        if (job->quit_requested.load()) return 0;
        if (!job->death_label_view) {
            RECT client{};
            if (!GetClientRect(window, &client)) return 0;
            // Keep each device bound to its own native presentation target.
            // The disabled child leaves focus and input with the host.
            job->death_label_view = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", nullptr,
                WS_CHILD | WS_DISABLED | WS_CLIPSIBLINGS | SS_BLACKRECT,
                0, 0, client.right, client.bottom, window, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!job->death_label_view) {
                std::fprintf(stderr, "Cannot create Death Label view (win32=%lu)\n", GetLastError());
                return 0;
            }
        }
        job->death_label_keys_active=true;
        ShowWindow(job->death_label_view, SW_SHOWNA);
        return reinterpret_cast<LRESULT>(job->death_label_view);
    }
    if (job->cursor.Handle(window, message, wparam, lparam, job->fullscreen.load()))
        return message == WM_SETCURSOR ? TRUE : 0;
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS) {
        NativePadWindowFocus(window, message == WM_SETFOCUS);
        if (job->death_label_keys_active && message==WM_KILLFOCUS) job->QueueKey(0,false);
        if (message == WM_KILLFOCUS && GetCapture() == window) { ReleaseCapture(); }
    }
    if ((message == WM_LBUTTONDOWN || message == WM_LBUTTONUP) && NativePadMouseLeftMapped()) {
        if (message == WM_LBUTTONDOWN) {
            SetCapture(window);
            if (GetCapture() != window) { return 0; }
        }
        const bool down=message==WM_LBUTTONDOWN;
        const auto buttons=NativePadWindowKey(window,VK_LBUTTON,down);
        if (job->death_label_keys_active) job->QueueKey(VK_LBUTTON,down,static_cast<uint16_t>(buttons));
        if (message == WM_LBUTTONUP && GetCapture() == window) { ReleaseCapture(); }
        return 0;
    }
    if (message == WM_CAPTURECHANGED || message == WM_CANCELMODE) {
        NativePadWindowKey(window, VK_LBUTTON, false);
        if (job->death_label_keys_active) job->QueueKey(VK_LBUTTON,false);
        if (message == WM_CANCELMODE && GetCapture() == window) { ReleaseCapture(); }
    }
    if (message == WM_SIZE) {
        job->width.store(LOWORD(lparam)); job->height.store(HIWORD(lparam));
        if (job->death_label_view) {
            SetWindowPos(job->death_label_view, nullptr, 0, 0, LOWORD(lparam), HIWORD(lparam),
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
        }
        std::printf("{\"event\":\"native_video_window_size\",\"width\":%u,\"height\":%u,\"minimized\":%s}\n",
            job->width.load(), job->height.load(), wparam == SIZE_MINIMIZED ? "true" : "false");
        return 0;
    }
    if (message == WM_DPICHANGED && !job->fullscreen.load()) {
        const auto* bounds = reinterpret_cast<RECT*>(lparam);
        SetWindowPos(window, nullptr, bounds->left, bounds->top, bounds->right - bounds->left, bounds->bottom - bounds->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    if ((message == WM_KEYDOWN && wparam == VK_F11) ||
        (message == WM_SYSKEYDOWN && wparam == VK_RETURN && (lparam & (1ll << 29)))) {
        if (!(lparam & (1ll << 30)) && !ToggleFullscreen(window, *job)) {
            UnsupportedApi("native_video_fullscreen_failure", GetLastError(), nullptr);
        }
        return 0;
    }
    if (message == WM_CLOSE) {
        NativePadWindowFocus(window, false);
        if (!job->quit_requested.exchange(true)) {
            std::puts("{\"event\":\"native_video_window_close_requested\",\"source\":\"WM_CLOSE\"}");
        }
        SetEvent(job->quit);
        // Keep HWND alive until the runtime has drained/detached the renderer.
        // Close() owns final destruction on this UI thread.
        ShowWindow(window, SW_HIDE);
        return 0;
    }
    if (message == kFinish) { DestroyWindow(window); return 0; }
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        if (job->renderer_active.load()) { EndPaint(window, &paint); return 0; }
        FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        if (job->startup_visible.load()) {
            RECT bounds{}; GetClientRect(window, &bounds);
            const auto saved_dc = SaveDC(dc);
            SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(180, 180, 180));
            SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
            DrawTextW(dc, L"Ketsui native runtime - graphics initializing", -1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (saved_dc) { RestoreDC(dc, saved_dc); }
        }
        EndPaint(window, &paint);
        return 0;
    }
    if (message == WM_DESTROY) { PostQuitMessage(0); return 0; }
    if (message == WM_NCDESTROY) {
        NativePadDetachWindow(window);
        job->window.store(nullptr);
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    }
    if (message == WM_KEYDOWN || message == WM_KEYUP) {
        const bool down=message==WM_KEYDOWN;
        const auto buttons=NativePadWindowKey(window,static_cast<unsigned>(wparam),down);
        if (job->death_label_keys_active && wparam<256 && (message==WM_KEYUP || !(lparam & (1ll<<30))))
            job->QueueKey(static_cast<unsigned>(wparam),down,static_cast<uint16_t>(buttons));
        // Observe only: a configured F8 game binding still receives the key.
        if (IsTimelineMarkerKey(message, wparam, lparam)) { RecordTimelineMarker(); }
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

BOOL CALLBACK RegisterWindow(PINIT_ONCE, PVOID, PVOID*) {
    WNDCLASSEXW type{};
    type.cbSize = sizeof(type);
    type.style = CS_OWNDC;
    type.lpfnWndProc = WindowProcedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    type.lpszClassName = kClass;
    return RegisterClassExW(&type) != 0;
}

DWORD WINAPI WindowThread(void* argument) noexcept {
    std::unique_ptr<std::shared_ptr<WindowJob>> owned(static_cast<std::shared_ptr<WindowJob>*>(argument));
    const auto job = *owned;
    const auto previous_dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    RECT bounds{0, 0, static_cast<LONG>(GetNativeProfile().output_width), static_cast<LONG>(GetNativeProfile().output_height)};
    HWND window = nullptr;
    if (AdjustWindowRectExForDpi(&bounds, kStyle, FALSE, 0, GetDpiForSystem())) {
        window = CreateWindowExW(0, kClass, job->display.title.c_str(), kStyle,
             CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left, bounds.bottom - bounds.top,
             nullptr, nullptr, GetModuleHandleW(nullptr), job.get());
    }
    if (!window) { job->failure.store(GetLastError()); SetEvent(job->ready); }
    else {
        job->window.store(window);
        try { cave::FitGameWindow(window,job->display.window_width,job->display.window_height); }
        catch(const std::exception& error) {
            std::fprintf(stderr,"Game window sizing failed: %s\n",error.what());
            job->failure.store(ERROR_GEN_FAILURE);DestroyWindow(window);SetEvent(job->ready);
            if(previous_dpi)SetThreadDpiAwarenessContext(previous_dpi);
            return 0;
        }
        if (job->visible && job->display.fullscreen && !ToggleFullscreen(window, *job)) {
            job->failure.store(GetLastError() ? GetLastError() : ERROR_GEN_FAILURE);
            DestroyWindow(window);
            SetEvent(job->ready);
            if (previous_dpi) { SetThreadDpiAwarenessContext(previous_dpi); }
            return 0;
        }
        RECT client{};
        if (GetClientRect(window, &client)) {
            job->width.store(static_cast<unsigned>(client.right));
            job->height.store(static_cast<unsigned>(client.bottom));
        }
        if (job->visible) { ShowWindow(window, SW_SHOWNOACTIVATE); }
        SetEvent(job->ready);
        MSG message{};
        BOOL result{};
        while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (result == -1) {
            // Do not destroy an HWND still backing a live Vulkan surface when
            // its message pump fails. Report the host failure instead.
            UnsupportedApi("native_video_message_pump_failure", GetLastError(), nullptr);
        }
    }
    if (previous_dpi) { SetThreadDpiAwarenessContext(previous_dpi); }
    return 0;
}

#endif

bool WaitForWindowClose(WindowJob& job, unsigned milliseconds) {
#ifdef _WIN32
    const auto result = WaitForSingleObject(job.quit, milliseconds);
    if (result == WAIT_OBJECT_0) return true;
    if (result != WAIT_TIMEOUT) throw std::runtime_error("Window close wait failed");
    return false;
#else
    return job.WaitForClose(milliseconds);
#endif
}

int Open(int user, int bus, int index, const void* parameter, bool visible, const void* caller) {
    if (bus != 0 || index != 0 || (user != 0xff && (user != 0x1000 || !NativeUserInitialized()))) { return kValue; }
    if (parameter) { UnsupportedApi("sceVideoOutOpen_parameter", reinterpret_cast<std::uintptr_t>(parameter), caller); }
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (state.active || state.stopping_handle || state.next == (std::numeric_limits<int>::max)()) { return kBusy; }
#ifdef _WIN32
    static INIT_ONCE initialization = INIT_ONCE_STATIC_INIT;
    if (!InitOnceExecuteOnce(&initialization, RegisterWindow, nullptr, nullptr)) { return kFatal; }
#endif
    auto job = std::make_shared<WindowJob>();
    job->display = state.display;
    job->visible = visible;
    job->startup_visible.store(!state.startup_hidden);
#ifdef _WIN32
    job->ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    job->quit = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!job->ready || !job->quit) { return kMemory; }
#endif
    job->clock = std::make_shared<NativeDisplayClock>(static_cast<unsigned>(state.next),
        kNativeProfile.vblank_numerator, kNativeProfile.vblank_denominator);
#ifdef _WIN32
    auto argument = std::make_unique<std::shared_ptr<WindowJob>>(job);
    state.active = job;
    job->thread = CreateThread(nullptr, 0, WindowThread, argument.get(), 0, nullptr);
    if (!job->thread) { state.active.reset(); return kMemory; }
    argument.release();
    const auto ready = WaitForSingleObject(job->ready, 5000);
    if (ready != WAIT_OBJECT_0) { UnsupportedApi("native_video_window_start_timeout", ready, caller); }
    if (!job->window.load()) {
        const auto stopped = WaitForSingleObject(job->thread, 5000);
        if (stopped != WAIT_OBJECT_0) { UnsupportedApi("native_video_window_start_failure", stopped, caller); }
        std::printf("{\"event\":\"native_video_host_error\",\"win32_error\":%lu}\n", job->failure.load());
        state.active.reset();
        return kFatal;
    }
    const auto dpi = GetDpiForWindow(job->window.load());
#else
    if (!job->OpenSdl(state.display, visible, [raw = job.get()](unsigned key, bool down, unsigned buttons) {
            if (raw->death_label_keys_active) raw->QueueKey(key, down, static_cast<std::uint16_t>(buttons));
        }, RecordTimelineMarker)) return kFatal;
    state.active = job;
#endif
    state.handle = state.next++;
    if (auto* resident = CurrentNativeResidentGpu()) {
        resident->SetWindow(job->ResidentSurface());
    }
#ifdef _WIN32
    std::printf("{\"event\":\"native_video_open\",\"handle\":%d,\"user\":%d,\"width\":%u,\"height\":%u,\"dpi\":%u,\"renderer\":false}\n",
                state.handle, user, job->width.load(), job->height.load(), dpi);
#else
    std::printf("{\"event\":\"native_video_open\",\"handle\":%d,\"user\":%d,\"width\":%u,\"height\":%u,\"host\":\"SDL\",\"renderer\":false}\n",
                state.handle, user, job->width.load(), job->height.load());
#endif
    TraceNativeApi("sceVideoOutOpen", static_cast<unsigned>(state.handle), caller);
    return state.handle;
}

int CloseLocked(VideoState& state, int handle, [[maybe_unused]] const void* caller) {
    if (!state.active || handle != state.handle) { return kHandle; }
    if (state.window_borrowed) { return kBusy; }
    const auto job = state.active;
    if (job->clock) { job->clock->Stop(); } // cancel waits/remove subscriptions before GPU and HWND teardown
    if (auto* resident = CurrentNativeResidentGpu()) { resident->SetWindow(nullptr); }
    if (state.graphics) {
        state.graphics->WaitIdle();
    }
    for (auto& group : state.groups) { group.buffers.clear(); }
    state.surface_cache.clear();
    state.graphics.reset(); // surface/device gone before HWND destruction
#ifdef _WIN32
    const auto window = job->window.load();
    if (window && !PostMessageW(window, kFinish, 0, 0)) { return kFatal; }
    const auto stopped = WaitForSingleObject(job->thread, 5000);
    if (stopped != WAIT_OBJECT_0) { UnsupportedApi("native_video_window_close_timeout", stopped, caller); }
    if (job->window.load()) { return kFatal; }
    for (auto* owned : {&job->ready, &job->quit, &job->thread}) {
        if (*owned && !CloseHandle(*owned)) { return kFatal; }
        *owned = nullptr;
    }
#else
    if (!job->CloseSdl()) return kFatal;
#endif
    job->clock.reset();
    std::printf("{\"event\":\"native_video_close\",\"handle\":%d,\"quit_requested\":%s,\"fullscreen_toggles\":%u}\n",
                handle, job->quit_requested.load() ? "true" : "false", job->toggles.load());
    state.closed = job; state.closed_handle = handle;
    state.active.reset(); state.handle = 0;
    return 0;
}
int Close(int handle, const void* caller) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    return CloseLocked(state, handle, caller);
}

int ResolutionStatus(int handle, Resolution* output) {
    if (!output) { return kAddress; }
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (!state.active || handle != state.handle) { return kHandle; }
    const auto& profile=GetNativeProfile();
    *output = {static_cast<int>(profile.output_width), static_cast<int>(profile.output_height),
        static_cast<int>(profile.output_width), static_cast<int>(profile.output_height), 0, 0.0f, 0, 0, {0, 0, 0}, 0};
    return 0;
}

std::shared_ptr<NativeDisplayClock> PortClock(int handle) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (!state.active || state.handle != handle) { return nullptr; }
    return state.active->clock;
}

int LayoutError(kt::gfx::LayoutError error, const void* caller) {
    switch (error) {
    case kt::gfx::LayoutError::None: return 0;
    case kt::gfx::LayoutError::Value: return kValue;
    case kt::gfx::LayoutError::Format: return static_cast<int>(0x80290003u);
    case kt::gfx::LayoutError::Pitch: return static_cast<int>(0x80290004u);
    case kt::gfx::LayoutError::Resolution: return static_cast<int>(0x80290005u);
    case kt::gfx::LayoutError::Tiling: return static_cast<int>(0x80290007u);
    case kt::gfx::LayoutError::Aspect: return static_cast<int>(0x80290008u);
    case kt::gfx::LayoutError::Unsupported: UnsupportedApi("native_video_display_layout", 0, caller);
    }
    return kValue;
}

int RegisterBuffers(int handle, int first, void* const* addresses, int count, const BufferAttribute* attribute, const void* caller,
                    int test_failure_after = -1) {
    if (!addresses || !attribute) { return kAddress; }
    if (first < 0 || count <= 0 || count > 16 || first > 16 - count) { return kValue; }
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (!state.active || handle != state.handle || state.stopping_handle) { return kHandle; }
    const auto described = kt::gfx::DescribeDisplay(*attribute, GetNativeProfile().neo);
    if (const auto error = LayoutError(described.error, caller)) { return error; }
    const auto& layout = described.layout;
    int available = -1;
    for (unsigned index = 0; index < state.groups.size(); ++index) {
        const auto& group = state.groups[index];
        if (group.buffers.empty()) { if (available < 0) { available = static_cast<int>(index); } continue; }
        if (first < group.first + static_cast<int>(group.buffers.size()) && group.first < first + count) { return static_cast<int>(0x80290010u); }
    }
    if (available < 0) { return static_cast<int>(0x8029000fu); }
    std::erase_if(state.surface_cache, [](const auto& entry) { return entry.second.expired(); });
    DisplayGroup pending;
    pending.first = first;
    pending.buffers.reserve(static_cast<std::size_t>(count));
    // Validate/pin every padded range before creating a device or image. This
    // also preserves GPU permission bits through later Mprotect calls.
    for (int index = 0; index < count; ++index) {
        if (reinterpret_cast<std::uintptr_t>(addresses[index]) % layout.alignment) { return static_cast<int>(0x80290015u); }
        DisplayBuffer buffer;
        if (!buffer.memory.Retain(addresses[index], layout.bytes)) { return static_cast<int>(0x80290013u); }
        pending.buffers.push_back(std::move(buffer));
    }
    if (!state.graphics && !CurrentNativeResidentGpu()) { state.graphics = std::make_unique<kt::gfx::VulkanDevice>(state.active->window.load(), state.display.vsync); }
    int created{};
    for (auto& buffer : pending.buffers) {
        const auto physical = buffer.memory.physical;
        for (const auto& [existing, weak] : state.surface_cache) {
            const auto image = weak.lock();
            if (image && physical < existing + image->layout.bytes && existing < physical + layout.bytes &&
                (physical != existing || image->layout != layout)) {
                UnsupportedApi("native_video_surface_alias_layout", physical, caller);
            }
        }
        auto& cached = state.surface_cache[physical];
        buffer.surface = cached.lock();
        if (!buffer.surface) {
            // Deterministic rollback test, only passed by GraphicsSelfTest.
            // The game-facing SysV wrapper never supplies this argument.
            if (test_failure_after >= 0 && created == test_failure_after) { throw std::bad_alloc(); }
            buffer.surface = std::make_shared<DisplaySurface>(state.graphics.get(), layout);
            ++created;
            cached = buffer.surface;
        }
    }
    auto& published = state.groups[static_cast<std::size_t>(available)];
    published = std::move(pending);
    for (std::size_t index = 0; index < published.buffers.size(); ++index) {
        const auto& buffer = published.buffers[index];
        std::printf("{\"event\":\"native_video_register_buffer\",\"slot\":%d,\"group\":%d,\"address\":\"0x%" PRIx64 "\",\"physical\":\"0x%" PRIx64 "\",\"bytes\":%" PRIu64 ",\"image\":%" PRIu64 "}\n",
                    first + static_cast<int>(index), available, reinterpret_cast<std::uintptr_t>(buffer.memory.address), buffer.memory.physical, layout.bytes, buffer.surface->id);
    }
    TraceNativeApi("sceVideoOutRegisterBuffers", static_cast<unsigned>(count), caller);
    return available;
}

int UnregisterBuffers(int handle, int group_id) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (!state.active || state.handle != handle) { return kHandle; }
    if (group_id < 0 || group_id >= static_cast<int>(state.groups.size()) || state.groups[static_cast<std::size_t>(group_id)].buffers.empty()) { return kValue; }
    if (auto* resident = CurrentNativeResidentGpu()) { resident->Drain(); }
    else { state.graphics->WaitIdle(); }
    state.groups[static_cast<std::size_t>(group_id)].buffers.clear();
    std::erase_if(state.surface_cache, [](const auto& entry) { return entry.second.expired(); });
    return 0;
}

template <typename Function>
int Api(const void* caller, Function function) {
    try { return function(); }
    catch (const std::bad_alloc&) { return kMemory; }
    catch (const std::exception& error) {
        std::fprintf(stderr, "Native video error: %s\n", error.what());
        UnsupportedApi("native_video_host", 0, caller);
    }
}
int KT_SYSV VideoOpen(int user, int bus, int index, const void* parameter) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] { return Open(user, bus, index, parameter, true, caller); });
}
int KT_SYSV VideoClose(int handle) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] { return Close(handle, caller); });
}
int KT_SYSV VideoResolution(int handle, Resolution* output) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] { return ResolutionStatus(handle, output); });
}
void KT_SYSV SetBufferAttribute(BufferAttribute* output, std::uint32_t format, std::uint32_t tiling,
                               std::uint32_t aspect, std::uint32_t width, std::uint32_t height, std::uint32_t pitch) {
    if (!output) { UnsupportedApi("sceVideoOutSetBufferAttribute_null", 0, __builtin_return_address(0)); }
    // This helper initializes an ABI descriptor. Registration, layout and
    // presentation must validate/support that descriptor separately.
    *output = {format, tiling, aspect, width, height, pitch, 0, 0, 0};
    std::printf("{\"event\":\"native_video_buffer_attribute\",\"format\":\"0x%x\",\"tiling\":%u,\"aspect\":%u,\"width\":%u,\"height\":%u,\"pitch\":%u}\n",
                format, tiling, aspect, width, height, pitch);
    TraceNativeApi("sceVideoOutSetBufferAttribute", width, __builtin_return_address(0));
}
int KT_SYSV VideoRegister(int handle, int first, void* const* addresses, int count, const BufferAttribute* attribute) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] { return RegisterBuffers(handle, first, addresses, count, attribute, caller); });
}
int KT_SYSV VideoUnregister(int handle, int group) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] { return UnregisterBuffers(handle, group); });
}
int KT_SYSV SetFlipRate(int handle, int rate) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] {
        const auto clock = PortClock(handle);
        if (!clock) { return kHandle; }
        if (rate < 0) { return kValue; }
        if (rate > 2) { UnsupportedApi("sceVideoOutSetFlipRate_rate", static_cast<unsigned>(rate), caller); }
        if (!clock->SetFlipRate(rate)) { return kHandle; }
        TraceNativeApi("sceVideoOutSetFlipRate", static_cast<unsigned>(rate), caller);
        return 0;
    });
}
int KT_SYSV WaitVblank(int handle) {
    const auto caller = __builtin_return_address(0);
    NativeHostOperationScope timing("sceVideoOutWaitVblank", "synchronization", static_cast<std::uint64_t>(handle), caller);
    return Api(caller, [&] { const auto clock = PortClock(handle); return clock && clock->WaitVblank() ? 0 : kHandle; });
}
int KT_SYSV VblankStatus(int handle, NativeVblankStatus* output) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] {
        if (!output) { return kAddress; }
        const auto clock = PortClock(handle);
        if (!clock) { return kHandle; }
        *output = clock->Snapshot();
        return 0;
    });
}
int UpdateVideoEvent(std::uint64_t queue, int handle, void* user_data, bool flip, bool add) {
    const auto clock = PortClock(handle);
    if (!clock) { return kHandle; }
    return add ? clock->Subscribe(queue, flip, user_data) : clock->Unsubscribe(queue, flip);
}
int KT_SYSV AddFlipEvent(std::uint64_t queue, int handle, void* user_data) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] {
        const auto result = UpdateVideoEvent(queue, handle, user_data, true, true);
        if (!result) { TraceNativeApi("sceVideoOutAddFlipEvent", queue, caller); }
        return result;
    });
}
int KT_SYSV AddVblankEvent(std::uint64_t queue, int handle, void* user_data) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] {
        const auto result = UpdateVideoEvent(queue, handle, user_data, false, true);
        if (!result) { TraceNativeApi("sceVideoOutAddVblankEvent", queue, caller); }
        return result;
    });
}
int KT_SYSV DeleteFlipEvent(std::uint64_t queue, int handle) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] { return UpdateVideoEvent(queue, handle, nullptr, true, false); });
}
int KT_SYSV DeleteVblankEvent(std::uint64_t queue, int handle) {
    const auto caller = __builtin_return_address(0);
    return Api(caller, [&] { return UpdateVideoEvent(queue, handle, nullptr, false, false); });
}
int KT_SYSV GetVideoEventId(const NativeKernelEvent* event) {
    if (!event) { return kAddress; }
    if (event->filter != -13) { return static_cast<int>(0x8029000du); }
    switch (event->ident) {
    case 6: return 0;
    case 7: case 0x63: return 1;
    case 0x59: return 2;
    case 0x51: return 8;
    case 0x58: return 12;
    default: return static_cast<int>(0x8029000du);
    }
}
int KT_SYSV GetVideoEventData(const NativeKernelEvent* event, std::int64_t* output) {
    if (!event || !output) { return kAddress; }
    if (event->filter != -13) { return static_cast<int>(0x8029000du); }
    auto value = event->data >> 16;
    if (event->ident == 6 && (value & 0x800000000000ull)) { value |= 0xffff000000000000ull; }
    *output = static_cast<std::int64_t>(value);
    return 0;
}
int KT_SYSV GetVideoEventCount(const NativeKernelEvent* event) {
    if (!event) { return kAddress; }
    if (event->filter != -13) { return static_cast<int>(0x8029000du); }
    return static_cast<int>((event->data >> 12) & 15);
}
int KT_SYSV HideStartup() {
    const auto caller = __builtin_return_address(0);
    auto& state = State(); std::lock_guard lock(state.mutex);
    state.startup_hidden = true;
    if (state.active) {
        state.active->startup_visible.store(false);
#ifdef _WIN32
        const auto window = state.active->window.load();
        if (window && !InvalidateRect(window, nullptr, TRUE)) { UnsupportedApi("native_startup_invalidate", GetLastError(), caller); }
#endif
    }
    TraceNativeApi("sceSystemServiceHideSplashScreen", 0, caller);
    return 0;
}
} // namespace

NativeVideoLabelReference AcquireNativeVideoBufferLabel(int handle, unsigned index) {
    static_assert(sizeof(std::atomic<std::uint64_t>) == 8 && std::atomic<std::uint64_t>::is_always_lock_free);
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (!state.active || state.stopping_handle || handle != state.handle || index >= state.active->buffer_labels.size()) { return {}; }
    return {reinterpret_cast<std::uint64_t>(&state.active->buffer_labels[index]), state.active};
}
bool CompleteNativePresentationShutdown(int handle) {
    auto& state = State(); std::unique_lock lock(state.mutex);
    if (state.active && handle == state.handle && state.active->quit_requested.load())
        state.window_returned.wait(lock,[&] { return !state.window_borrowed; });
    if (!state.active) {
        if (!handle && !state.closed) { return true; } // terminal-log fixture: no output ever existed
        if (!state.closed || state.closed_handle != handle || !state.closed->quit_requested.load()) { return false; }
        state.stopping_handle = handle;
#ifdef _WIN32
        if (state.closed->ready || state.closed->quit || state.closed->thread) return false;
#endif
        return !state.closed->window.load() && !state.closed->clock;
    }
    if (handle != state.handle || !state.active->quit_requested.load()) { return false; }
    state.stopping_handle = handle; // deny reopening/registration throughout teardown
    const bool legacy_device = state.graphics != nullptr;
    std::printf("{\"event\":\"native_presentation_shutdown_begin\",\"handle\":%d}\n", handle);
    const auto result = CloseLocked(state, handle, nullptr);
    if (result) { return false; }
    std::printf("{\"event\":\"native_presentation_shutdown_completed\",\"handle\":%d,\"display_clock_stopped\":true,"
                "\"render_fences_drained\":true,\"presentation_detached\":true,\"window_destroyed\":true,"
                "\"window_thread_joined\":true,\"window_handles_closed\":true,\"label_metadata_retained\":true,"
                "\"resident_gpu_context_destroyed\":false,\"legacy_device_destroyed\":%s}\n", handle, legacy_device ? "true" : "false");
    return true;
}
cave::DeathLabelResult RunNativeVideoDeathLabel(cave::DeathLabelHost request, cave::RunDeathLabel run) {
    using cave::DeathLabelResult;
    auto& state = State();
    std::shared_ptr<WindowJob> job;
    {
        std::lock_guard lock(state.mutex);
        auto* resident = CurrentNativeResidentGpu();
        if (!run || !resident || !state.active || state.window_borrowed || state.stopping_handle)
            return DeathLabelResult::Failed;
        job = state.active;
        if (job->quit_requested.load()) return DeathLabelResult::Closed;
#ifdef _WIN32
        request.closeEvent = job->quit;
#else
        request.closeEvent = &job->quit_requested;
#endif
        request.keyContext = job.get();
        request.readKeys = WindowJob::ReadKeys;
        request.vsync = job->display.vsync;
        request.reflex = job->display.reflex;
        request.amdAntiLag = job->display.amd_anti_lag;
        if (!request.readPad) request.readPad = ReadNativePadForPs2;
        resident->SetWindow(nullptr); // drains and releases the existing swapchain
        job->renderer_active.store(true);
        state.window_borrowed = true;
        SilenceNativeAudio(true);
    }
#ifdef _WIN32
    const HWND parent = job->window.load();
    request.window = reinterpret_cast<HWND>(SendMessageW(parent, kDeathLabelView, TRUE, 0));
    auto result = request.window ? run(&request) : DeathLabelResult::Failed;
    if (request.window) SendMessageW(parent, kDeathLabelView, FALSE, 0);
#else
    job->QueueKey(0, false);
    job->death_label_keys_active = true;
    request.window = job->window.load();
    auto result = run(&request);
    job->death_label_keys_active = false;
#endif
    {
        std::lock_guard lock(state.mutex);
        SilenceNativeAudio(false);
        state.window_borrowed = false;
        state.window_returned.notify_all();
        if (job->quit_requested.load()) {
            result = DeathLabelResult::Closed;
        } else {
            CurrentNativeResidentGpu()->SetWindow(job->ResidentSurface());
        }
    }
    return result;
}

NativeVideoResult WithNativeVideoGpu(int handle, unsigned index, const std::function<void(NativeVideoGpuContext&)>& execute) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    auto* resident = CurrentNativeResidentGpu();
    const auto unavailable = [&](const char* reason, NativeVideoResult result = NativeVideoResult::Unavailable) {
        std::printf("{\"event\":\"native_video_execute_unavailable\",\"reason\":\"%s\",\"handle\":%d,\"buffer\":%u}\n", reason, handle, index);
        return result;
    };
    if (index >= 16) { return unavailable("invalid_port_or_buffer"); }
    if (handle > 0 && handle == state.stopping_handle) { return unavailable("window_shutdown_in_progress", NativeVideoResult::CloseRequested); }
    if (!state.active || handle != state.handle) { return unavailable("invalid_port_or_buffer"); }
    if (state.active->quit_requested.load()) { return unavailable("window_close_requested", NativeVideoResult::CloseRequested); }
    if (!state.graphics && !resident) { return unavailable("gpu_backend_not_created"); }
    for (auto& group : state.groups) {
        if (index < static_cast<unsigned>(group.first) || index - static_cast<unsigned>(group.first) >= group.buffers.size()) { continue; }
        auto& buffer = group.buffers[index - static_cast<unsigned>(group.first)];
        const auto& layout = buffer.surface->layout;
        NativeVideoGpuContext context{state.graphics.get(), layout,
            {static_cast<std::uint8_t*>(buffer.memory.address), static_cast<std::size_t>(layout.bytes)},
            reinterpret_cast<std::uint64_t>(buffer.memory.address), state.active->buffer_labels, resident};
        if (resident) { resident->Run([&] { execute(context); }); }
        else { execute(context); }
        return NativeVideoResult::Completed;
    }
    return unavailable("unregistered_buffer");
}
NativeVideoResult PresentNativeVideoGpu(int handle, unsigned index, unsigned mode, std::int64_t argument,
    NativeVideoPresentTiming* timing) {
    if (timing) { *timing = {}; }
    if (mode != 1) { throw std::runtime_error("Only VSync flip mode is implemented"); }
    const auto present_began=kt::diagnostics::MonotonicMicroseconds();
    auto& state = State(); std::lock_guard lock(state.mutex);
    const auto locked_at=kt::diagnostics::MonotonicMicroseconds();
    const auto unavailable = [&](const char* reason, NativeVideoResult result = NativeVideoResult::Unavailable) {
        std::printf("{\"event\":\"native_video_present_unavailable\",\"reason\":\"%s\",\"handle\":%d,\"buffer\":%u}\n", reason, handle, index); return result;
    };
    auto* resident = CurrentNativeResidentGpu();
    if (index >= 16) { return unavailable("invalid_port_or_buffer"); }
    if (handle > 0 && handle == state.stopping_handle) { return unavailable("window_shutdown_in_progress", NativeVideoResult::CloseRequested); }
    if (!state.active || state.handle != handle) { return unavailable("invalid_port_or_buffer"); }
    if (state.active->quit_requested.load()) { return unavailable("window_close_requested", NativeVideoResult::CloseRequested); }
    if (!state.graphics && !resident) { return unavailable("gpu_backend_not_created"); }
    for (auto& group : state.groups) {
        if (index < static_cast<unsigned>(group.first) || index - static_cast<unsigned>(group.first) >= group.buffers.size()) { continue; }
        auto& buffer = group.buffers[index - static_cast<unsigned>(group.first)];
        const auto& layout = buffer.surface->layout;
        const auto pixels = resident ? std::vector<std::uint8_t>{} : kt::gfx::ReadDisplayPixels(layout, {static_cast<const std::uint8_t*>(buffer.memory.address), static_cast<std::size_t>(layout.bytes)});
        auto& label = state.active->buffer_labels[index];
        label.store(1);
        const auto display_wait_began=kt::diagnostics::MonotonicMicroseconds();
        // Reserve before GPU preparation, at the old wait call's position. If
        // preparation crosses this boundary, do not accidentally wait an extra
        // whole refresh period by requesting a new boundary afterwards.
        struct PacingContext {
            WindowJob* job; bool unpaced; NativeDisplayClock::FlipOpportunity opportunity; std::uint64_t wait_us{};
        } pacing_context{state.active.get(),state.diagnostic_unpaced,state.active->clock->ReserveFlipOpportunity()};
        const kt::diagnostics::PresentationPacing pacing{&pacing_context, [](void* opaque) {
            auto& context = *static_cast<PacingContext*>(opaque);
            const auto began = kt::diagnostics::MonotonicMicroseconds();
            const bool ready = !context.job->quit_requested.load() &&
                (context.unpaced || context.job->clock->WaitFlipOpportunity(context.opportunity));
            context.wait_us += kt::diagnostics::MonotonicMicroseconds()-began;
            return ready && !context.job->quit_requested.load();
        }};
        if (!resident && !pacing.wait(pacing.context)) { return unavailable("display_clock_stopped"); }
        state.active->renderer_active.store(true);
        unsigned retries{}, zero_extent_polls{};
        kt::diagnostics::BackendPresentTiming backend_timing;
        const auto began = (kt::diagnostics::MonotonicMicroseconds() / 1000);
        std::uint64_t stable_since{};
        std::pair<unsigned, unsigned> retry_extent{};
        for (;;) {
            if (state.active->quit_requested.load()) { return unavailable("window_close_requested_during_present", NativeVideoResult::CloseRequested); }
            const auto extent = std::pair{state.active->width.load(), state.active->height.load()};
            auto result = kt::gfx::PresentStatus::ZeroExtent;
            if (state.window_borrowed) {
                // Finish guest work and its flip event while PS2 owns scanout.
                resident->Drain();
                result = pacing.wait(pacing.context) ? kt::gfx::PresentStatus::Completed : kt::gfx::PresentStatus::Cancelled;
            } else if (extent.first && extent.second) {
                result = resident ? resident->Present(reinterpret_cast<std::uint64_t>(buffer.memory.address), layout, &backend_timing, &pacing)
                                  : state.graphics->Present(buffer.surface->id, pixels);
            }
            if (result == kt::gfx::PresentStatus::Completed) { break; }
            if (result == kt::gfx::PresentStatus::Cancelled) {
                return unavailable("pacing_cancelled", state.active->quit_requested.load() ? NativeVideoResult::CloseRequested : NativeVideoResult::Unavailable);
            }
            if (result == kt::gfx::PresentStatus::OutOfDate) {
                ++retries;
                const auto now = (kt::diagnostics::MonotonicMicroseconds() / 1000);
                if (!stable_since || extent != retry_extent) {
                    stable_since = now;
                    retry_extent = extent;
                }
                if (now - stable_since >= 2000) {
                    throw std::runtime_error("Swapchain remained out of date at an unchanged window size");
                }
                if (WaitForWindowClose(*state.active, 16)) return unavailable("window_close_requested_during_resize", NativeVideoResult::CloseRequested);
            } else {
                stable_since = 0;
                if (!zero_extent_polls++) { std::puts("{\"event\":\"native_video_present_wait\",\"reason\":\"zero_surface_extent\",\"buffer_label_held\":true}"); }
                // The UI thread remains live; restore or close wakes this wait.
                // No label release, flip event, or game-frame success is issued.
                state.active->zero_extent_waiting.store(true, std::memory_order_release);
                const bool closed = WaitForWindowClose(*state.active, 25);
                state.active->zero_extent_waiting.store(false, std::memory_order_release);
                if (closed) return unavailable("window_close_requested_while_minimized", NativeVideoResult::CloseRequested);
            }
        }
        if (retries || zero_extent_polls) {
            std::printf("{\"event\":\"native_video_present_recovered\",\"swapchain_retries\":%u,\"zero_extent_polls\":%u,\"elapsed_ms\":%" PRIu64 ",\"fence_completed\":true}\n", retries, zero_extent_polls, (kt::diagnostics::MonotonicMicroseconds() / 1000) - began);
        }
        const auto backend_completed=kt::diagnostics::MonotonicMicroseconds();
        // The resident callback overlaps GPU work. Report that intentional wait
        // once, outside backend work, rather than double-counting it as GPU cost.
        const auto display_clock_wait_us = pacing_context.wait_us;
        const auto backend_work_us = backend_completed-display_wait_began-display_clock_wait_us;
        label.store(0);
        state.active->clock->NotifyFlipCompleted(argument);
        const auto completed_at=kt::diagnostics::MonotonicMicroseconds();
        if (timing) {
            *timing = {true, completed_at-present_began, locked_at-present_began,
                display_wait_began-locked_at, display_clock_wait_us,
                backend_work_us, completed_at-backend_completed, {}};
            // A successful final retry does not describe the earlier waits.
            if (!retries && !zero_extent_polls) { timing->backend = backend_timing; }
        }
        if(completed_at-present_began>=20000) {
            // Wall times for a completed slow present, not GPU timestamps or
            // physical scanout. The backend interval also includes its worker
            // handoff and any resize/minimize recovery; never silently remove
            // synchronization based on this combined interval alone.
            NativeLogf("{\"event\":\"native_video_present_timing\",\"began_clock_us\":%" PRIu64 ",\"clock_us\":%" PRIu64 ",\"duration_us\":%" PRIu64 ",\"thread\":%u,\"handle\":%d,\"buffer\":%u,\"lock_wait_us\":%" PRIu64 ",\"prepare_us\":%" PRIu64 ",\"display_clock_wait_us\":%" PRIu64 ",\"backend_present_us\":%" PRIu64 ",\"completion_us\":%" PRIu64 ",\"swapchain_retries\":%u,\"zero_extent_polls\":%u}\n",
                present_began,completed_at,completed_at-present_began,kt::diagnostics::HostThreadId(),handle,index,
                locked_at-present_began,display_wait_began-locked_at,display_clock_wait_us,
                backend_work_us,completed_at-backend_completed,retries,zero_extent_polls);
        }
        return NativeVideoResult::Completed;
    }
    return unavailable("unregistered_buffer");
}
std::uint64_t ResolveVideoImport(std::string_view identifier, std::string_view library, std::string_view module) {
    const auto hash = identifier.substr(0, identifier.find('#'));
    if (library == "libSceSystemService" && module == "libSceSystemService" && hash == "Vo5V8KAwCmk") {
        return reinterpret_cast<std::uint64_t>(&HideStartup);
    }
    if (library != "libSceVideoOut" || module != "libSceVideoOut") { return 0; }
    if (hash == "Up36PTk687E") { return reinterpret_cast<std::uint64_t>(&VideoOpen); }
    if (hash == "uquVH4-Du78") { return reinterpret_cast<std::uint64_t>(&VideoClose); }
    if (hash == "6kPnj51T62Y") { return reinterpret_cast<std::uint64_t>(&VideoResolution); }
    if (hash == "i6-sR91Wt-4") { return reinterpret_cast<std::uint64_t>(&SetBufferAttribute); }
    if (hash == "w3BY+tAEiQY") { return reinterpret_cast<std::uint64_t>(&VideoRegister); }
    if (hash == "N5KDtkIjjJ4") { return reinterpret_cast<std::uint64_t>(&VideoUnregister); }
    if (hash == "CBiu4mCE1DA") { return reinterpret_cast<std::uint64_t>(&SetFlipRate); }
    if (hash == "1FZBKy8HeNU") { return reinterpret_cast<std::uint64_t>(&VblankStatus); }
    if (hash == "j6RaAUlaLv0") { return reinterpret_cast<std::uint64_t>(&WaitVblank); }
    if (hash == "HXzjK9yI30k") { return reinterpret_cast<std::uint64_t>(&AddFlipEvent); }
    if (hash == "Xru92wHJRmg") { return reinterpret_cast<std::uint64_t>(&AddVblankEvent); }
    if (hash == "-Ozn0F1AFRg") { return reinterpret_cast<std::uint64_t>(&DeleteFlipEvent); }
    if (hash == "oNOQn3knW6s") { return reinterpret_cast<std::uint64_t>(&DeleteVblankEvent); }
    if (hash == "U2JJtSqNKZI") { return reinterpret_cast<std::uint64_t>(&GetVideoEventId); }
    if (hash == "rWUTcKdkUzQ") { return reinterpret_cast<std::uint64_t>(&GetVideoEventData); }
    if (hash == "Mt4QHHkxkOc") { return reinterpret_cast<std::uint64_t>(&GetVideoEventCount); }
    return 0;
}

void ConfigureNativeDisplay(NativeDisplaySettings settings) {
    if(settings.window_width<320 || settings.window_width>7680 || settings.window_height<180 || settings.window_height>4320)
        throw std::runtime_error("Invalid game window dimensions");
    if (settings.title.empty() || settings.title.size() > 256 || settings.title.find(L'\0') != settings.title.npos)
        throw std::runtime_error("Invalid game window title");
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (state.active || state.graphics || state.stopping_handle) throw std::runtime_error("Display configuration requires a restart");
    state.display = std::move(settings);
}
NativeDisplaySettings GetNativeDisplaySettings() {
    auto& state = State(); std::lock_guard lock(state.mutex);
    return state.display;
}
void ConfigureNativeUnpacedPresentation(bool enabled) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (state.active || state.graphics || state.stopping_handle) throw std::runtime_error("Pacing diagnostics require a restart");
    if (enabled && state.display.vsync) throw std::runtime_error("Unpaced presentation requires host vsync=false");
    state.diagnostic_unpaced = enabled;
    std::printf("{\"event\":\"native_presentation_pacing\",\"diagnostic_unpaced\":%s,\"software_flip_wait\":%s,\"guest_vblank_clock_preserved\":true,\"gpu_fences_preserved\":true}\n",
        enabled ? "true" : "false", enabled ? "false" : "true");
}
#ifndef _WIN32
void CloseNativeVideoSessionWindow() {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (state.active && CloseLocked(state, state.handle, nullptr)) throw std::runtime_error("Cannot close the SDL video port");
}
#else
bool VideoSelfTest() {
    bool passed = true;
    auto check = [&](const char* name, bool result) {
        passed &= result;
        std::printf("{\"event\":\"video_self_test_case\",\"name\":\"%s\",\"passed\":%s}\n", name, result ? "true" : "false");
    };
    check("timeline_marker_only_on_first_f8_keydown", IsTimelineMarkerKey(WM_KEYDOWN, VK_F8, 0) &&
        !IsTimelineMarkerKey(WM_KEYDOWN, VK_F8, 1ll << 30) && !IsTimelineMarkerKey(WM_KEYUP, VK_F8, 0) &&
        !IsTimelineMarkerKey(WM_SYSKEYDOWN, VK_F8, 0) && !IsTimelineMarkerKey(WM_KEYDOWN, 'X', 0));
    RecordTimelineMarker();
    RecordTimelineMarker();
    Resolution resolution{31, 32, 33, 34, 35, 36.0f, 37, 38, {39, 40, 41}, 42};
    check("invalid_handles_preserve_output", Close(1, nullptr) == kHandle && ResolutionStatus(1, &resolution) == kHandle && resolution.full_width == 31);
    check("parameters_and_null_output", Open(0xff, 1, 0, nullptr, false, nullptr) == kValue && Open(0xff, 0, 1, nullptr, false, nullptr) == kValue &&
        Open(-1, 0, 0, nullptr, false, nullptr) == kValue && ResolutionStatus(1, nullptr) == kAddress);
    const auto handle = Open(0xff, 0, 0, nullptr, false, nullptr);
    check("opens_real_owned_window", handle > 0 && State().active && State().active->window.load() && IsWindow(State().active->window.load()));
    if (handle <= 0) { return false; }
    check("startup_overlay_hide_is_idempotent", State().active->startup_visible.load() && HideStartup() == 0 &&
          HideStartup() == 0 && State().startup_hidden && !State().active->startup_visible.load());
    check("one_port_and_resolution_layout", Open(0xff, 0, 0, nullptr, false, nullptr) == kBusy && ResolutionStatus(handle, &resolution) == 0 &&
        resolution.full_width == 1280 && resolution.full_height == 720 && resolution.pane_width == 1280 && resolution.refresh == 0 && resolution.reserved1[2] == 0);
    const auto old_window = State().active->window.load();
    const auto child = reinterpret_cast<HWND>(SendMessageW(old_window, kDeathLabelView, TRUE, 0));
    RECT parent_rect{}, child_rect{};
    check("death_label_view_fills_host_and_leaves_input_with_parent",
        child && GetParent(child) == old_window && !IsWindowEnabled(child) &&
        GetClientRect(old_window, &parent_rect) && GetClientRect(child, &child_rect) &&
        EqualRect(&parent_rect, &child_rect) && (GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE));
    // Both transitions can reach the PS4 window between two PS2 input polls.
    SendMessageW(old_window,WM_KEYDOWN,VK_F5,0);
    SendMessageW(old_window,WM_KEYUP,VK_F5,0);
    std::array<cave::DeathLabelKeyEvent,4> keys{};
    const auto received=WindowJob::ReadKeys(State().active.get(),keys.data(),keys.size());
    check("death_label_receives_short_key_press_in_order",
        received==3 && !keys[0].code && keys[1].code==VK_F5 && keys[1].down &&
        keys[2].code==VK_F5 && !keys[2].down);
    SendMessageW(old_window,WM_SETFOCUS,0,0);
    SendMessageW(old_window,WM_KEYDOWN,'X',0);
    SendMessageW(old_window,WM_KEYUP,'X',0);
    check("death_label_receives_mapped_circle_on_short_tap",
        WindowJob::ReadKeys(State().active.get(),keys.data(),keys.size())==2 &&
        keys[0].down && keys[0].buttons==0x2000 && !keys[1].down && keys[1].buttons==0x2000);
    SendMessageW(old_window, kDeathLabelView, FALSE, 0);
    check("death_label_view_reused_on_next_entry", child && !(GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) &&
        reinterpret_cast<HWND>(SendMessageW(old_window, kDeathLabelView, TRUE, 0)) == child);
    SendMessageW(old_window,WM_CLOSE,0,0);
    bool executed=false;
    check("window_close_keeps_resources_alive_and_rejects_new_execution",State().active->quit_requested.load() &&
        IsWindow(old_window) && WithNativeVideoGpu(handle,0,[&](auto&){executed=true;}) == NativeVideoResult::CloseRequested && !executed);
    check("requested_close_is_distinct_from_invalid_handle_or_buffer",
        WithNativeVideoGpu(handle+1,0,[&](auto&){executed=true;}) == NativeVideoResult::Unavailable &&
        WithNativeVideoGpu(handle,16,[&](auto&){executed=true;}) == NativeVideoResult::Unavailable && !executed);
    State().active->buffer_labels[0].store(7);
    check("cancelled_present_preserves_busy_buffer_label",
        PresentNativeVideoGpu(handle,0,1,73) == NativeVideoResult::CloseRequested &&
        State().active->buffer_labels[0].load() == 7);
    check("invalid_present_is_not_reclassified_as_user_close",
        PresentNativeVideoGpu(handle+1,0,1,73) == NativeVideoResult::Unavailable &&
        PresentNativeVideoGpu(handle,16,1,73) == NativeVideoResult::Unavailable &&
        State().active->buffer_labels[0].load() == 7);
    check("gnm_cancel_releases_submission_scopes_without_completing_frame", GnmCloseSelfTest(handle));
    check("close_joins_and_destroys_window", Close(handle, nullptr) == 0 && !IsWindow(old_window) && !State().active && Close(handle, nullptr) == kHandle);
    check("closing_host_destroys_death_label_view", child && !IsWindow(child));
    const auto reopened = Open(0xff, 0, 0, nullptr, false, nullptr);
    check("reopen_has_new_handle", reopened > handle && ResolutionStatus(handle, &resolution) == kHandle && ResolutionStatus(reopened, &resolution) == 0 && Close(reopened, nullptr) == 0);
    const auto closing = Open(0xff, 0, 0, nullptr, false, nullptr);
    check("process_shutdown_requires_the_matching_requested_close", closing > reopened &&
        !CompleteNativePresentationShutdown(closing) && !CompleteNativePresentationShutdown(closing + 1) && State().active);
    if (closing > 0 && State().active) {
        const auto closing_window = State().active->window.load();
        const auto clock = State().active->clock;
        const std::weak_ptr<WindowJob> metadata = State().active;
        State().active->buffer_labels[0].store(7);
        SendMessageW(closing_window, WM_CLOSE, 0, 0);
        std::array<bool, 2> results{};
        std::thread first([&] { results[0] = CompleteNativePresentationShutdown(closing); });
        std::thread second([&] { results[1] = CompleteNativePresentationShutdown(closing); });
        first.join(); second.join();
        const auto retired = metadata.lock();
        check("concurrent_process_shutdown_joins_once_and_releases_window_resources",
            results[0] && results[1] && !State().active && !IsWindow(closing_window) &&
            !clock->WaitVblank() && retired && !retired->clock && !retired->window.load() &&
            !retired->thread && !retired->ready && !retired->quit);
        check("retired_labels_stay_valid_without_faking_flip_completion", retired &&
            retired->buffer_labels[0].load() == 7 &&
            WithNativeVideoGpu(closing,0,[&](auto&){executed=true;}) == NativeVideoResult::CloseRequested &&
            PresentNativeVideoGpu(closing,0,1,73) == NativeVideoResult::CloseRequested && !executed &&
            !AcquireNativeVideoBufferLabel(closing,0).owner);
        check("process_shutdown_is_idempotent_and_prevents_reopening", CompleteNativePresentationShutdown(closing) &&
            Open(0xff,0,0,nullptr,false,nullptr) == kBusy && !CompleteNativePresentationShutdown(closing + 1));
    }
    std::printf("{\"event\":\"video_self_test\",\"passed\":%s}\n", passed ? "true" : "false");
    return passed;
}

bool GraphicsSelfTest(bool interactive) {
    using Allocate = int(KT_SYSV*)(std::int64_t, std::int64_t, std::uint64_t, std::uint64_t, int, std::int64_t*);
    using Map = int(KT_SYSV*)(void**, std::uint64_t, int, int, std::int64_t, std::uint64_t);
    using Release = int(KT_SYSV*)(std::uint64_t, std::uint64_t);
    const auto allocate = reinterpret_cast<Allocate>(ResolveMemoryImport("rTXw65xmLIA"));
    const auto map = reinterpret_cast<Map>(ResolveMemoryImport("L-Q3LEjIbgA"));
    const auto release = reinterpret_cast<Release>(ResolveMemoryImport("MBuItvba6z8"));
    const auto handle = Open(0xff, 0, 0, nullptr, interactive, nullptr);
    if (handle <= 0) { return false; }
    std::int64_t physical = -1;
    bool allocated = false;
    bool passed = true;
    auto check = [&](const char* name, bool result) {
        passed &= result;
        std::printf("{\"event\":\"graphics_self_test_case\",\"name\":\"%s\",\"passed\":%s}\n", name, result ? "true" : "false");
    };
    try {
        allocated = allocate(0, static_cast<std::int64_t>(kNativeProfile.direct_bytes), 0x20000, 0x200000, 3, &physical) == 0;
        void* memory{};
        if (!allocated || map(&memory, 0x20000, 0x33, 0, physical, 0x200000)) { throw std::runtime_error("Graphics fixture memory allocation failed"); }
        auto* bytes = static_cast<unsigned char*>(memory);
        std::array<void*, 2> addresses{bytes, bytes + 32768};
        BufferAttribute attribute{0x80000000u, 0, 0, 128, 64, 128, 0, 0, 0};
        check("invalid_parameters_do_not_create_gpu_resources", RegisterBuffers(handle, -1, addresses.data(), 2, &attribute, nullptr) == kValue &&
            RegisterBuffers(handle, 0, nullptr, 2, &attribute, nullptr) == kAddress && !State().graphics);
        auto bad_attribute = attribute;
        bad_attribute.height = 128;
        void* short_range = bytes + 0x18000;
        check("padded_range_validated_before_gpu_allocation", RegisterBuffers(handle, 0, &short_range, 1, &bad_attribute, nullptr) == static_cast<int>(0x80290013u) && !State().graphics);
        const auto group = RegisterBuffers(handle, 0, addresses.data(), 2, &attribute, nullptr);
        check("real_vulkan_images_registered", group == 0 && State().graphics && State().graphics->ImageCount() == 2);
        if (group < 0) { throw std::runtime_error("Could not register graphics fixture"); }
        passed &= kt::gfx::RasterSelfTest(*State().graphics);
        passed &= kt::gfx::AttachmentSelfTest(*State().graphics);
        passed &= GpuAdapterSelfTest(*State().graphics);
        std::fill(bytes, bytes + 32768, static_cast<unsigned char>(0));
        check("real_presentation_completes_before_buffer_label_is_released", PresentNativeVideoGpu(handle, 0, 1, 73) == NativeVideoResult::Completed &&
            State().active->buffer_labels[0].load() == 0 && State().active->renderer_active.load());
        if (interactive) {
            const auto began = GetTickCount64(); unsigned frames{};
            const auto layout = State().groups[static_cast<unsigned>(group)].buffers[0].surface->layout;
            std::vector<std::uint8_t> pixels(128 * 64 * 4);
            std::puts("{\"event\":\"native_present_demo\",\"content\":\"synthetic_checkerboard\",\"duration_seconds\":60,\"controls\":\"F11/fullscreen; minimize/restore; close to finish\"}");
            while (GetTickCount64() - began < 60000 && !State().active->quit_requested.load()) {
                for (unsigned y = 0; y < 64; ++y) { for (unsigned x = 0; x < 128; ++x) {
                    const auto pixel = (y * 128 + x) * 4; const bool light = ((x / 8) ^ (y / 8)) & 1;
                    pixels[pixel] = light ? 224 : 32; pixels[pixel + 1] = static_cast<std::uint8_t>(frames); pixels[pixel + 2] = light ? 32 : 224; pixels[pixel + 3] = 255;
                } }
                kt::gfx::WriteDisplayPixels(layout, pixels, {bytes, static_cast<std::size_t>(layout.bytes)});
                const auto result = PresentNativeVideoGpu(handle, 0, 1, frames);
                if (result == NativeVideoResult::CloseRequested) { break; }
                if (result != NativeVideoResult::Completed) { throw std::runtime_error("Present demo lost its live video output"); }
                ++frames; Sleep(16);
            }
            std::printf("{\"event\":\"native_present_demo_completed\",\"frames\":%u,\"quit_requested\":%s}\n", frames, State().active->quit_requested.load() ? "true" : "false");
        }
        check("occupied_slots_preserve_registry", RegisterBuffers(handle, 1, addresses.data(), 1, &attribute, nullptr) == static_cast<int>(0x80290010u) && State().graphics->ImageCount() == 2);
        bool injected = false;
        std::array<void*, 2> fresh{bytes + 65536, bytes + 98304};
        try { (void)RegisterBuffers(handle, 4, fresh.data(), 2, &attribute, nullptr, 1); }
        catch (const std::bad_alloc&) { injected = true; }
        check("partial_image_creation_rolls_back", injected && State().graphics->ImageCount() == 2 && State().groups[1].buffers.empty());
        const auto alias = RegisterBuffers(handle, 2, addresses.data(), 2, &attribute, nullptr);
        check("exact_aliases_share_gpu_image", alias == 1 && State().graphics->ImageCount() == 2);
        check("unregister_retains_other_group_aliases", UnregisterBuffers(handle, group) == 0 && State().graphics->ImageCount() == 2 &&
            UnregisterBuffers(handle, alias) == 0 && State().graphics->ImageCount() == 0 && State().surface_cache.empty());
        const auto last = RegisterBuffers(handle, 14, fresh.data(), 2, &attribute, nullptr);
        if (!interactive && last == 0) {
            const auto job = State().active;
            const auto window = job->window.load();
            SendMessageW(window, WM_SYSCOMMAND, SC_MINIMIZE, 0);
            const bool minimized = IsIconic(window) != 0;
            bool close_while_waiting{};
            std::jthread closer([&] {
                const auto deadline = GetTickCount64() + 3000;
                while (!job->zero_extent_waiting.load(std::memory_order_acquire) && GetTickCount64() < deadline) { Sleep(0); }
                close_while_waiting = job->zero_extent_waiting.load(std::memory_order_acquire);
                SendMessageW(window, WM_CLOSE, 0, 0);
            });
            const auto result = PresentNativeVideoGpu(handle, 14, 1, 74);
            closer.join();
            check("minimized_close_wakes_actual_present_wait_without_completing_flip", minimized && close_while_waiting &&
                result == NativeVideoResult::CloseRequested && job->buffer_labels[14].load() == 1);
        }
        const bool closed = interactive ? Close(handle, nullptr) == 0 : CompleteNativePresentationShutdown(handle);
        check("close_drains_images_before_destroying_window", last == 0 && closed && !State().graphics &&
            release(static_cast<std::uint64_t>(physical), 0x20000) == 0);
        allocated = false;
    } catch (...) {
        if (State().active) { (void)Close(handle, nullptr); }
        if (allocated) { (void)release(static_cast<std::uint64_t>(physical), 0x20000); }
        throw;
    }
    std::printf("{\"event\":\"graphics_self_test\",\"passed\":%s}\n", passed ? "true" : "false");
    return passed;
}

int DeathLabelWindowCheck(const wchar_t* gpu, const wchar_t* library, cave::DeathLabelHost request, bool fullscreen) {
    const auto path = std::filesystem::absolute(library);
    const auto module = LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!module) throw std::runtime_error("Cannot load the PS2 test runtime DLL");
    const std::unique_ptr<std::remove_pointer_t<HMODULE>,decltype(&FreeLibrary)> lifetime(module,FreeLibrary);
    const auto entry = reinterpret_cast<cave::RunDeathLabel>(GetProcAddress(module,cave::DeathLabelEntry));
    if (!entry) throw std::runtime_error("Cannot find the Death Label runtime entry");
    NativeDisplaySettings display;
    display.title = L"EVAC PC LABEL | DaiOuJou Death Label window check";
    display.fullscreen = fullscreen;
    display.vsync = false;
    ConfigureNativeDisplay(std::move(display));
    NativeResidentGpu resident(gpu,false);
    const auto handle = VideoOpen(0xff,0,0,nullptr);
    if (handle <= 0) return 1;
    HWND window{};
    {
        auto& state=State(); std::lock_guard lock(state.mutex);
        window=state.active->window.load();
    }
    std::printf("{\"event\":\"death_label_window_check_before\",\"window\":%llu,\"fullscreen\":%s}\n",
        static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(window)),fullscreen ? "true" : "false");
    std::fflush(stdout);
    cave::DeathLabelResult result;
    try {
        result=RunNativeVideoDeathLabel(request,entry);
    } catch (...) {
        VideoClose(handle);
        throw;
    }
    std::printf("{\"event\":\"death_label_window_check_after\",\"result\":%d,\"window_alive\":%s}\n",
        static_cast<int>(result),IsWindow(window) ? "true" : "false");
    if (VideoClose(handle) != 0) return 1;
    return result == cave::DeathLabelResult::Failed ? 2 : 0;
}

#endif

int VideoDemo() {
    const auto handle = VideoOpen(0xff, 0, 0, nullptr);
    if (handle <= 0) { return 1; }
    std::shared_ptr<WindowJob> job;
    { auto& state = State(); std::lock_guard lock(state.mutex); job = state.active; }
    std::puts("{\"event\":\"native_video_demo\",\"renderer\":false,\"controls\":\"Alt+Enter or F11; close window to finish\"}");
    std::fflush(stdout);
    const bool quit = WaitForWindowClose(*job, 120000);
    const auto closed = VideoClose(handle);
    return quit && closed == 0 ? 0 : 1;
}
