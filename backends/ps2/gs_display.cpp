#include <atomic>
#ifdef _WIN32
#define VK_USE_PLATFORM_WIN32_KHR 1
#include <Windows.h>
#include "../../common/windows_fullscreen_cursor.h"
#else
#include "sdl_vulkan_window.h"
#endif
#include "gs_display.h"
#include "native_host.h"
#include "startup_trace.h"
#include "gs_crash_trace.h"
#include "hosted_present_trace.h"
#include "hosted_graphics_info.h"
#include "frame_trace.h"
#include "gs_device_private.h"
#include "wsi.hpp"
#include "fence.hpp"
#include "thread_id.hpp"
#include "timer.hpp"
#include "gs_pixel_trace.h"
#include "state_archive.h"
#include "reflex.h"
#include "../../common/deadline_wait.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace cave::ps2 {
using gs_crash::Stage;
Vulkan::Program* CreateGsPresentProgram(Vulkan::Device& device,bool rotate);
namespace {
#ifdef _WIN32
// RTSS recorded an overlay barrier on the first game present after the
// PS4-to-PS2 handoff. Exclude its implicit layer for creation of this
// instance. The dispatch chain of the existing PS4 instance is independent.
class HostedRtssScope {
    static constexpr auto variable = L"DISABLE_RTSS_LAYER";
    bool installed = false;
    bool wasEmpty = false;
public:
    explicit HostedRtssScope(bool borrowed) {
        if (!borrowed) return;
        wchar_t value{};
        SetLastError(ERROR_SUCCESS);
        if (GetEnvironmentVariableW(variable, &value, 1)) return; // Already disabled.
        const auto error = GetLastError();
        if (error != ERROR_SUCCESS && error != ERROR_ENVVAR_NOT_FOUND) return;
        wasEmpty = error == ERROR_SUCCESS;
        installed = SetEnvironmentVariableW(variable, L"1") != FALSE;
        if (installed)
            std::fputs("[ps2-dl-wsi] requested RTSS Vulkan layer exclusion for hosted instance\n", stderr);
        else
            std::fprintf(stderr, "[ps2-dl-wsi] RTSS layer exclusion unavailable (win32=%lu)\n", GetLastError());
    }
    ~HostedRtssScope() {
        if (installed && !SetEnvironmentVariableW(variable, wasEmpty ? L"" : nullptr))
            std::fprintf(stderr, "[ps2-dl-wsi] RTSS environment restoration failed (win32=%lu)\n", GetLastError());
    }
    HostedRtssScope(const HostedRtssScope&) = delete;
    HostedRtssScope& operator=(const HostedRtssScope&) = delete;
};
bool HasRtssVulkanLayer() {
    // Check before excluding the layer on the PS2 instance. The PS4 host may
    // have already loaded it, or RTSS may attach after the PS2 device is created.
    if (GetModuleHandleW(L"RTSSHooks64.dll")) return true;
    uint32_t count{};
    if (vkEnumerateInstanceLayerProperties(&count,nullptr)!=VK_SUCCESS || !count) return false;
    std::vector<VkLayerProperties> layers(count);
    const auto result=vkEnumerateInstanceLayerProperties(&count,layers.data());
    if (result!=VK_SUCCESS && result!=VK_INCOMPLETE) return false;
    return std::any_of(layers.begin(),layers.begin()+count,[](const VkLayerProperties& layer) {
        return std::strcmp(layer.layerName,"VK_LAYER_RTSS")==0;
    });
}
#endif
class NativeWindow final : public Vulkan::WSIPlatform {
public:
#ifdef _WIN32
    HWND handle{};
    HANDLE closeEvent{};
    SIZE lastExtent{};
    cave::FullscreenCursor cursor;
    WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
#else
    SdlVulkanWindow window;
    const std::atomic<bool>* borrowedClose{};
    std::pair<unsigned, unsigned> borrowedExtent{};
#endif
    bool borrowed=false;
    bool closed=false;
    bool fullscreen=false;
    bool swapchainReady=false;
    bool dxgiPresent=false;
    bool preferDxgi=false;
    unsigned swapchainGeneration{};
    std::function<void(unsigned,bool)> keyHandler;
    std::exception_ptr inputFailure;
    std::chrono::steady_clock::time_point nextMessagePoll{};
    Reflex reflex;
    const bool amdRequested;
    PFN_vkAntiLagUpdateAMD amdUpdate{};
    VkDevice amdDevice{};
    std::atomic<uint64_t> amdField{};
    NativeWindow(unsigned width,unsigned height,const std::wstring& title,bool enable,bool amd,void* existing,void* quit)
#ifdef _WIN32
        :handle(static_cast<HWND>(existing)),closeEvent(static_cast<HANDLE>(quit)),borrowed(existing != nullptr),reflex(enable),amdRequested(amd) {
        if(borrowed) {
            DWORD process{};
            if(!closeEvent || !GetWindowThreadProcessId(handle,&process) || process!=GetCurrentProcessId())
                throw std::invalid_argument("Cannot borrow PS2 game window");
            lastExtent={LONG(get_surface_width()),LONG(get_surface_height())};
            return;
        }
        WNDCLASSW info{};
        info.lpfnWndProc=Procedure;info.hInstance=GetModuleHandleW(nullptr);
        info.lpszClassName=L"EVAC.PS2.Vulkan";info.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
        if(!RegisterClassW(&info) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Cannot register PS2 window class");
        RECT rectangle{0,0,LONG(width),LONG(height)};
        AdjustWindowRect(&rectangle,WS_OVERLAPPEDWINDOW,FALSE);
        handle=CreateWindowExW(0,info.lpszClassName,title.c_str(),WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,CW_USEDEFAULT,rectangle.right-rectangle.left,rectangle.bottom-rectangle.top,
            nullptr,nullptr,info.hInstance,this);
        if(!handle)throw std::runtime_error("Cannot create PS2 Vulkan window");
    }
    ~NativeWindow() override{if(handle && !borrowed)DestroyWindow(handle);}
    bool Minimized() const { return IsIconic(handle); }
    bool Focused() const { return GetForegroundWindow()==GetAncestor(handle,GA_ROOT); }
    void Show() { if (!borrowed) ShowWindow(handle,SW_SHOWNORMAL); }
#else
        :window(width,height,title,static_cast<SDL_Window*>(existing)),borrowedClose(static_cast<const std::atomic<bool>*>(quit)),borrowed(existing!=nullptr),reflex(enable),amdRequested(amd) {}
    bool Minimized() const { return window.Minimized(); }
    bool Focused() const { return window.Focused(); }
    void Show() { if (!borrowed) SDL_ShowWindow(window.Get()); }
#endif
    void event_device_created(Vulkan::Device* gpu) override {
        if (!amdRequested) return;
        if (gpu->get_gpu_properties().vendorID==0x1002 && gpu->get_device_features().anti_lag_features.antiLag) {
            amdDevice=gpu->get_device();
            amdUpdate=gpu->get_device_table().vkAntiLagUpdateAMD;
        }
        std::fprintf(stderr,"AMD_ANTI_LAG backend=ps2-vulkan requested=true active=%s\n",amdUpdate?"true":"false");
    }
    void BeforeRead(uint64_t field,unsigned budgetUs) {
        if (!amdUpdate) { reflex.BeforeRead(field,budgetUs); return; }
        if (field && amdField.compare_exchange_strong(field,0)) {
            VkAntiLagDataAMD input{VK_STRUCTURE_TYPE_ANTI_LAG_DATA_AMD};
            input.mode=VK_ANTI_LAG_MODE_ON_AMD;
            amdUpdate(amdDevice,&input);
        }
    }
    void event_swapchain_created(Vulkan::Device* gpu,VkSwapchainKHR swapchain,unsigned,unsigned,float,size_t,
                                 VkFormat,VkColorSpaceKHR,VkSurfaceTransformFlagBitsKHR) override {
        // Granite's DXGI swapchain has no VkSwapchainKHR.
        dxgiPresent=borrowed && !swapchain;
        swapchainReady=swapchain!=VK_NULL_HANDLE || dxgiPresent;
        if (swapchainReady) ++swapchainGeneration;
        if(gpu)reflex.Connect(gpu->get_device(),gpu->get_device_table(),swapchain,
            gpu->get_gpu_properties().vendorID==0x10de && gpu->get_device_features().supports_low_latency2_nv);
    }
    void event_swapchain_destroyed() override {swapchainReady=false;dxgiPresent=false;amdField=0;reflex.Disconnect();}
    void event_device_destroyed() override {amdUpdate=nullptr;amdDevice=VK_NULL_HANDLE;reflex.ReleaseDevice();}
#ifdef _WIN32
    VkSurfaceKHR create_surface(VkInstance instance,VkPhysicalDevice) override {
        VkWin32SurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        info.hinstance=reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(handle,GWLP_HINSTANCE));info.hwnd=handle;
        VkSurfaceKHR surface{};
        if(vkCreateWin32SurfaceKHR(instance,&info,nullptr,&surface)!=VK_SUCCESS)
            throw std::runtime_error("Cannot create Vulkan window surface");
        return surface;
    }
    std::vector<const char*> get_instance_extensions() override {
        return {VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    }
    uint32_t get_surface_width() override{RECT size{};GetClientRect(handle,&size);return uint32_t(size.right);}
    uint32_t get_surface_height() override{RECT size{};GetClientRect(handle,&size);return uint32_t(size.bottom);}
#else
    VkSurfaceKHR create_surface(VkInstance instance,VkPhysicalDevice) override { return window.CreateSurface(instance); }
    std::vector<const char*> get_instance_extensions() override { return window.Extensions(); }
    uint32_t get_surface_width() override { return window.Extent().first; }
    uint32_t get_surface_height() override { return window.Extent().second; }
#endif
    VkFormat get_preferred_format() override{return VK_FORMAT_B8G8R8A8_UNORM;}
    bool alive(Vulkan::WSI&) override{return !closed;}
    void block_until_wsi_forward_progress(Vulkan::WSI& wsi) override {
        const auto start = frame_trace::Stamp();
        Vulkan::WSIPlatform::block_until_wsi_forward_progress(wsi);
        const auto end = frame_trace::Stamp();
        if (end - start >= 50000)
            std::fprintf(stderr, "[ps2-wsi-wait] reason=no_surface begin_qpc_us=%lld end_qpc_us=%lld\n",
                         static_cast<long long>(start), static_cast<long long>(end));
    }
    void poll_input() override {
        // Command bursts can request thousands of polls between two fields.
        // Bound native message polling to 500 us; SDL retains its own cadence.
        const auto now=std::chrono::steady_clock::now();
        if(now<nextMessagePoll)return;
        nextMessagePoll=now+std::chrono::microseconds(500);
#ifdef _WIN32
        if(borrowed) {
            RECT area{};
            if(WaitForSingleObject(closeEvent,0)!=WAIT_TIMEOUT || !GetClientRect(handle,&area)) {
                closed=true;
            } else if(lastExtent.cx!=area.right || lastExtent.cy!=area.bottom) {
                lastExtent={area.right,area.bottom};
                resize=true;
            }
            return;
        }
        MSG message{};
        while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {
            if(message.message==WM_QUIT){closed=true;continue;}
            TranslateMessage(&message);DispatchMessageW(&message);
        }
#else
        if (borrowed) {
            if (borrowedClose && borrowedClose->load()) { closed = true; return; }
            const auto extent = window.Extent();
            if (extent != borrowedExtent) { borrowedExtent = extent; resize = true; }
            return;
        }
        window.Poll(closed,resize,[this](unsigned key,bool down,bool repeat) {
            if (down && !repeat && key == cave::key::F1+8) pixel_trace::Arm();
            if (key == cave::key::F1+10) { if (down && !repeat) ToggleFullscreen(); }
            else if (keyHandler) keyHandler(key,down);
        });
#endif
    }
    void poll_input_async(Granite::InputTrackerHandler*) override{}
#ifdef _WIN32
    uintptr_t get_native_window() override{return reinterpret_cast<uintptr_t>(handle);}
    bool prefer_dxgi_swapchain() const override {return preferDxgi;}
    static LRESULT CALLBACK Procedure(HWND handle,UINT message,WPARAM wparam,LPARAM lparam) {
        auto* self=reinterpret_cast<NativeWindow*>(GetWindowLongPtrW(handle,GWLP_USERDATA));
        if(message==WM_NCCREATE) {
            self=static_cast<NativeWindow*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            SetWindowLongPtrW(handle,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(self) {
            if(self->cursor.Handle(handle,message,wparam,lparam,self->fullscreen))
                return message==WM_SETCURSOR?TRUE:0;
            if(message==WM_CLOSE){self->closed=true;return 0;}
            if(message==WM_SIZE)self->resize=true;
            if(message==WM_ERASEBKGND)return 1;
            if(message==WM_KEYDOWN || message==WM_KEYUP || message==WM_SYSKEYDOWN || message==WM_SYSKEYUP) {
                try {
                    const bool down=message==WM_KEYDOWN || message==WM_SYSKEYDOWN;
                    if(wparam==VK_F9 && down && !(lparam&(1ll<<30)))pixel_trace::Arm();
                    if(wparam==VK_F11 && down && !(lparam&(1ll<<30)))self->ToggleFullscreen();
                    else if(self->keyHandler)self->keyHandler(unsigned(wparam),down);
                }catch(...){self->inputFailure=std::current_exception();self->closed=true;}
            }
        }
        return DefWindowProcW(handle,message,wparam,lparam);
    }
    void ToggleFullscreen() {
        if(!fullscreen) {
            MONITORINFO monitor{sizeof(MONITORINFO)};
            if(!GetWindowPlacement(handle,&placement) ||
               !GetMonitorInfoW(MonitorFromWindow(handle,MONITOR_DEFAULTTONEAREST),&monitor))
                throw std::runtime_error("Cannot select fullscreen monitor");
            SetWindowLongPtrW(handle,GWL_STYLE,GetWindowLongPtrW(handle,GWL_STYLE)&~WS_OVERLAPPEDWINDOW);
            SetWindowPos(handle,HWND_TOP,monitor.rcMonitor.left,monitor.rcMonitor.top,
                monitor.rcMonitor.right-monitor.rcMonitor.left,monitor.rcMonitor.bottom-monitor.rcMonitor.top,
                SWP_NOOWNERZORDER|SWP_FRAMECHANGED);
        }else {
            SetWindowLongPtrW(handle,GWL_STYLE,GetWindowLongPtrW(handle,GWL_STYLE)|WS_OVERLAPPEDWINDOW);
            SetWindowPlacement(handle,&placement);
            SetWindowPos(handle,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_FRAMECHANGED);
        }
        fullscreen=!fullscreen;
        cursor.FullscreenChanged(handle,fullscreen);
    }
#else
    void ToggleFullscreen() { window.ToggleFullscreen(); }
#endif
};
}
class GsDisplay::Impl {
public:
    NativeWindow window;
    Vulkan::WSI wsi;
    std::unique_ptr<GsDevice> gs;
    Vulkan::Fence pending;
    ParallelGS::ScanoutResult lastReadyImage{};
    Vulkan::ImageHandle displayedImage, pausedPicture, menuPanel;
    unsigned displayedWidth{}, displayedHeight{};
    bool displayedSmooth{};
    bool displayedWidescreen{};
    cave::DeadlineWait presentTimer;
    std::mutex presentMutex;
    std::condition_variable presentWake;
    uint64_t frames=0;
    struct SlowFrame {
        uint64_t field{};
        int64_t elapsed{}, gap{}, beforeRender{}, render{}, present{};
    };
    std::array<SlowFrame,8> slowest{};
    int64_t firstPresent{}, lastPresent{};
    uint64_t slowFrames{};
    void RecordPresent(uint64_t field, int64_t start, int64_t submit, int64_t end) {
        if (!firstPresent) firstPresent = end;
        const auto gap = end - lastPresent;
        if (lastPresent && gap >= 50000) {
            ++slowFrames;
            auto shortest = std::min_element(slowest.begin(), slowest.end(),
                [](const SlowFrame& a, const SlowFrame& b) { return a.gap < b.gap; });
            if (gap > shortest->gap)
                *shortest = {field, end - firstPresent, gap, start - lastPresent, submit - start, end - submit};
        }
        lastPresent = end;
    }
    int64_t tracedGpuWait=0;
    Vulkan::Program* rotatedProgram=nullptr;
    Vulkan::Program* unrotatedProgram=nullptr;
    uint64_t pendingFrame=0;
    unsigned tracedGameGeneration{};
    void Mark(Stage stage) const {gs_crash::Mark(stage,frames);}
    uint64_t lastFeedback=0;
    pixel_trace::Capture pixels;
    const GsPresentation presentation;
    ScanoutMapper mapScanout{};
    std::shared_ptr<GsOverlay> overlay;
    std::vector<Vulkan::ImageHandle> overlayImages;
    std::vector<GsOverlay::Quad> overlayQuads;
    Impl(unsigned width,unsigned height,const std::wstring& title,bool vsync,bool reflex,bool amd,void* existing,void* quit,
         const GsPresentation& layout,std::shared_ptr<GsOverlay> art)
        :window(width,height,title,reflex,amd,existing,quit),presentation(layout),overlay(std::move(art)) {
        gs_crash::Start();
        Mark(Stage::Init);
        if(!Vulkan::Context::init_loader(nullptr))throw std::runtime_error("Vulkan loader unavailable");
        if(window.borrowed) {
            LogHostedGraphicsImages();
#ifdef _WIN32
            window.preferDxgi=HasRtssVulkanLayer();
            if(window.preferDxgi)std::fputs("[ps2-dl-wsi] detected RTSS; requesting DXGI presentation\n",stderr);
#endif
        }
        Util::register_thread_index(0);
        wsi.set_platform(&window);
        wsi.set_backbuffer_format(Vulkan::BackbufferFormat::UNORM);
        if(window.borrowed) {
            // Keep the host window on a conventional 8-bit SDR swapchain.
            // Granite falls back to the advertised UNORM formats if needed.
            wsi.set_custom_backbuffer_format({VK_FORMAT_B8G8R8A8_UNORM,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR});
        }
        const bool hostedVsync=window.borrowed && vsync;
        if (vsync) {
            // Standalone windows can present the latest completed image at
            // vblank without the queue wait of FIFO. Granite falls back to FIFO.
            wsi.set_present_mode(hostedVsync ? Vulkan::PresentMode::SyncToVBlank
                                            : Vulkan::PresentMode::UnlockedNoTearing);
        } else {
            wsi.set_present_mode(Vulkan::PresentMode::UnlockedForceTearing);
        }
        wsi.set_present_low_latency_mode(!vsync);
        const auto* timingFeedback=std::getenv("EVAC_PS2_PRESENT_FEEDBACK");
        if(input_trace::Enabled() && timingFeedback && std::strcmp(timingFeedback,"1")==0)
            wsi.set_enable_timing_feedback(true);
        Vulkan::ContextCreationFlags disable=0;
        if(window.borrowed) {
            disable|=Vulkan::CONTEXT_CREATION_ENABLE_DESCRIPTOR_HEAP_BIT;
        }
        const Vulkan::ContextCreationFlags extra=window.borrowed
            ? Vulkan::CONTEXT_CREATION_DISABLE_FULL_SCREEN_EXCLUSIVE_BIT : 0;
        if(hostedVsync) {
            // Keep the PS4 window handoff on FIFO. Skip the extra swapchain
            // extensions and the large descriptor-buffer allocation during it.
            disable|=Vulkan::CONTEXT_CREATION_ENABLE_ADVANCED_WSI_BIT |
                     Vulkan::CONTEXT_CREATION_ENABLE_DESCRIPTOR_BUFFER_BIT;
            std::fputs("[ps2-wsi] hosted VSync uses FIFO and descriptor sets\n",stderr);
        }
        {
#ifdef _WIN32
            HostedRtssScope rtss(window.borrowed);
#endif
            if(!wsi.init_context_from_platform(1,{},extra,disable))
                throw std::runtime_error("Cannot initialize Vulkan context");
        }
        {
            HostedSwapchainTrace trace(window.borrowed,"start");
            if(!wsi.init_device() || !wsi.init_surface_swapchain())
                throw std::runtime_error("Cannot initialize Vulkan WSI");
        }
        // PGS can flush several times in one game field. Allocation contexts
        // are independent of the one outstanding game-frame fence below.
        auto& device=wsi.get_device();
        device.init_frame_contexts(GsDevice::AllocationContexts);
        if(overlay) {
            for(const auto& sprite:overlay->images) {
                const auto info=Vulkan::ImageCreateInfo::immutable_2d_image(
                    sprite.width,sprite.height,VK_FORMAT_B8G8R8A8_UNORM);
                Vulkan::ImageInitialData initial{};
                initial.data=sprite.pixels.data();
                auto texture=device.create_image(info,&initial);
                if(!texture)throw std::runtime_error("Cannot upload a PS2 overlay image");
                overlayImages.push_back(std::move(texture));
            }
            overlay->images.clear();
            overlayQuads.reserve(96);
        }
    }
    void DrawScene(Vulkan::CommandBuffer& command, const Vulkan::ImageHandle& image, bool smooth, bool widescreen,
                   unsigned width, unsigned height, bool updateGadgets) {
        auto& device=wsi.get_device();
        if(image) {
            Mark(Stage::BindProgram);
            const auto& layout=presentation;
            const auto fit = FitScanout(width, height, widescreen);
            GsViewport viewport{float(fit.x),float(fit.y),float(fit.width),float(fit.height),layout.quarterTurns};
            float canvasX=0,canvasY=0,canvasWidth=float(width),canvasHeight=float(height);
            if(layout.canvasAspect>0) {
                canvasWidth=std::min(float(width),float(height)*layout.canvasAspect);
                canvasHeight=canvasWidth/layout.canvasAspect;
                canvasX=(float(width)-canvasWidth)*0.5f;
                canvasY=(float(height)-canvasHeight)*0.5f;
                viewport={canvasX+layout.x*canvasWidth,canvasY+layout.y*canvasHeight,
                          layout.width*canvasWidth,layout.height*canvasHeight,layout.quarterTurns};
                const auto left=std::clamp(int32_t(std::round(viewport.x)),int32_t(canvasX),int32_t(canvasX+canvasWidth));
                const auto top=std::clamp(int32_t(std::round(viewport.y)),int32_t(canvasY),int32_t(canvasY+canvasHeight));
                const auto right=std::clamp(int32_t(std::round(viewport.x+viewport.width)),left,int32_t(canvasX+canvasWidth));
                const auto bottom=std::clamp(int32_t(std::round(viewport.y+viewport.height)),top,int32_t(canvasY+canvasHeight));
                command.set_scissor({{left,top},{uint32_t(right-left),uint32_t(bottom-top)}});
            }
            if (mapScanout) viewport=mapScanout(viewport,image->get_width(),image->get_height());
            auto& program=viewport.quarterTurns ? rotatedProgram : unrotatedProgram;
            if (!program) program=CreateGsPresentProgram(device,viewport.quarterTurns!=0);
            command.set_program(program);
            command.set_texture(0,0,image->get_view(),
                                smooth?Vulkan::StockSampler::LinearClamp:Vulkan::StockSampler::NearestClamp);
            command.set_viewport({viewport.x,viewport.y,viewport.width,viewport.height,0,1});
            Mark(Stage::Draw);
            command.draw(3,1,viewport.quarterTurns*3);
            if(overlay && width>=height) {
                Mark(Stage::BeginOverlay);
                auto& quads=overlayQuads;
                if (updateGadgets) {
                    quads.clear();
                    overlay->quads(quads);
                }
                if(viewport.quarterTurns && !quads.empty()) {
                    if(!unrotatedProgram)unrotatedProgram=CreateGsPresentProgram(device,false);
                    command.set_program(unrotatedProgram);
                }
                command.set_transparent_sprite_state();
                for(const auto& quad:quads) {
                    const float x=canvasX+quad.x*canvasWidth,y=canvasY+quad.y*canvasHeight;
                    const float w=quad.width*canvasWidth,h=quad.height*canvasHeight;
                    const auto left = std::clamp(int32_t(x),0,int32_t(width));
                    const auto top = std::clamp(int32_t(y+h*(1-quad.verticalFill)),0,int32_t(height));
                    const auto right = std::clamp(int32_t(x+w*quad.fill+0.5f),left,int32_t(width));
                    const auto bottom = std::clamp(int32_t(y+h+0.5f),top,int32_t(height));
                    if (right == left || bottom == top) continue;
                    command.set_scissor({{left,top},{uint32_t(right-left),uint32_t(bottom-top)}});
                    command.set_viewport({x,y,w,h,0,1});
                    command.set_texture(0,0,overlayImages[quad.image]->get_view(),Vulkan::StockSampler::LinearClamp);
                    command.draw(3);
                }
            }
        }
    }
    ~Impl() {
        if(pending)pending->wait();
        try{pixels.Save(wsi.get_device());}
        catch(const std::exception& error){std::cerr<<"[ps2-pixel-trace] "<<error.what()<<'\n';}
        const auto readbacks=gs?gs->ReadbackRequests():0;
        lastReadyImage.image.reset();
        gs.reset(); // GS must die before WSI's device and the native surface.
        std::cerr<<"[ps2-gs-present] frames="<<frames<<" readbacks="<<readbacks<<'\n';
        if (slowFrames) {
            std::cerr << "[ps2-slow-frames] intervals_over_or_equal_50ms=" << slowFrames << '\n';
            for (const auto& frame : slowest) {
                if (frame.gap)
                    std::cerr << "[ps2-slow-frame] field=" << frame.field << " elapsed_us=" << frame.elapsed
                              << " interval_us=" << frame.gap << " before_render_us=" << frame.beforeRender
                              << " render_and_pace_us=" << frame.render << " present_us=" << frame.present << '\n';
            }
        }
    }
};
GsDisplay::GsDisplay(unsigned width,unsigned height,const std::wstring& title,bool vsync,bool reflex,bool amd,
                     void* existingWindow,void* closeEvent,const GsPresentation& presentation,std::shared_ptr<GsOverlay> overlay)
    :impl(std::make_unique<Impl>(width,height,title,vsync,reflex,amd,
         existingWindow,closeEvent,presentation,std::move(overlay))) {
    const auto& gpu=impl->wsi.get_device().get_gpu_properties();
    std::fprintf(stderr,"[ps2-gs-present] transfer=gpu-sampled gpu=%s device=%04x driver_raw=%u render_thread=%lu hosted=%s\n",
                 gpu.deviceName,gpu.deviceID,gpu.driverVersion,static_cast<unsigned long>(gs_crash::ThreadId()),impl->window.borrowed?"true":"false");
    impl->gs.reset(new GsDevice(impl->wsi.get_device()));
    impl->gs->SetWaitPump([this]{
        if(!Alive())throw GsWindowClosed();
    });
    impl->window.Show();
}
#ifndef _WIN32
void GsDisplay::SetCloseShortcut(std::function<bool(const SDL_Event*,bool)> handler) {
    impl->window.window.closeShortcut = std::move(handler);
}
#endif
GsDisplay::~GsDisplay()=default;
GsDevice& GsDisplay::Device(){return *impl->gs;}
void GsDisplay::BeforeInput(uint64_t field,unsigned budgetUs){impl->window.BeforeRead(field,budgetUs);}
void GsDisplay::SimulationReady(uint64_t field){impl->window.reflex.SimulationReady(field);}
bool GsDisplay::Alive(){
    impl->window.poll_input();
    if(impl->window.inputFailure)std::rethrow_exception(impl->window.inputFailure);
    return !impl->window.closed;
}
bool GsDisplay::Focused() const {
    // Hosted Death Label draws into a disabled child. Its PS4 parent owns input.
    return impl->window.Focused();
}
void GsDisplay::SetKeyHandler(std::function<void(unsigned,bool)> handler){impl->window.keyHandler=std::move(handler);}
void GsDisplay::ToggleFullscreen(){impl->window.ToggleFullscreen();}
void GsDisplay::SetScanoutMapper(ScanoutMapper mapper) { impl->mapScanout=mapper; }
void GsDisplay::ResetForProgram() {
    impl->lastPresent=0;
    WaitPreviousFrame();
    impl->displayedImage.reset();
    impl->pausedPicture.reset();
    impl->menuPanel.reset();
    impl->window.reflex.ResetForProgram();
    impl->window.amdField=0;
    impl->lastReadyImage.image.reset();
    impl->tracedGpuWait=0;
    impl->gs.reset();
    impl->gs.reset(new GsDevice(impl->wsi.get_device()));
}
void GsDisplay::ReleaseBorrowedSurface() {
    WaitPreviousFrame();
    impl->gs->Flush();
    impl->wsi.deinit_surface_and_swapchain();
    impl->lastReadyImage.image.reset();
    impl->lastFeedback=0;
}
void GsDisplay::RestoreBorrowedSurface() {
    impl->lastPresent=0;
    if(!Alive())throw GsWindowClosed();
    HostedSwapchainTrace trace(impl->window.borrowed,"resume");
    if(!impl->wsi.init_surface_swapchain())
        throw std::runtime_error("Cannot restore PS2 Vulkan presentation");
}
void GsDisplay::WaitPreviousFrame() {
    impl->gs->impl->CheckOwner();
    if(impl->pending){
        const auto start=frame_trace::rows?frame_trace::Stamp():0;
        gs_crash::Mark(Stage::WaitFence,impl->pendingFrame);
        impl->pending->wait();
        // wait() also returns on device errors. Only record a confirmed signal.
        gs_crash::Mark(impl->pending->wait_timeout(0)?Stage::FenceSignaled:Stage::FenceUnconfirmed,impl->pendingFrame);
        impl->pending.reset();
        if(start)impl->tracedGpuWait+=frame_trace::Stamp()-start;
    }
}
void GsDisplay::BeginWindowFrame() {
    if(!Alive())throw GsWindowClosed();
    const auto begin=[&] {
        if(impl->window.borrowed && !impl->window.swapchainReady) {
            HostedSwapchainTrace trace(true,"recreate");
            return impl->wsi.begin_frame();
        }
        return impl->wsi.begin_frame();
    };
    if(!begin()) {
        if(!Alive())throw GsWindowClosed();
        throw std::runtime_error("Cannot acquire a PS2 Vulkan frame");
    }
}
bool GsDisplay::EndWindowFrame(bool loading) {
    const auto generation = impl->window.swapchainGeneration;
    bool presented;
    if (impl->window.borrowed && (loading || generation != impl->tracedGameGeneration)) {
        char rtss[48]{};
        ReadRtssVersion(rtss);
        const char* phase=loading ? "loading" : "game";
        HostedPresentTrace sample(phase, generation, rtss);
        presented = impl->wsi.end_frame();
        if (impl->window.dxgiPresent)
            std::fprintf(stderr,"[ps2-dl-wsi] DXGI present phase=%s generation=%u success=%d rtss=%s\n",
                         phase,generation,int(presented),rtss);
        if (!loading && (sample.called || impl->window.dxgiPresent)) impl->tracedGameGeneration = generation;
    } else {
        presented = impl->wsi.end_frame();
    }
    if(!presented) {
        if(!Alive())throw GsWindowClosed();
        throw std::runtime_error("Cannot present a PS2 Vulkan frame");
    }
    return impl->window.swapchainReady;
}
void GsDisplay::PresentLoadingFrame() {
    if(impl->window.Minimized())return;
    BeginWindowFrame();
    auto& device=impl->wsi.get_device();
    auto pass=device.get_swapchain_render_pass(Vulkan::SwapchainRenderPass::ColorOnly);
    pass.clear_color[0].float32[3]=1.0f;
    auto command=device.request_command_buffer();
    command->begin_render_pass(pass);
    command->end_render_pass();
    device.submit(command);
    if(EndWindowFrame(true))StartupTrace("loading-frame-presented");
}
void GsDisplay::CapturePausedPicture() {
    WaitPreviousFrame();
    impl->gs->Flush();
    auto& device = impl->wsi.get_device();
    // The persistent preview also works on a different resolution or monitor.
    const unsigned w = std::max(1u, impl->displayedWidth), h = std::max(1u, impl->displayedHeight);
    const auto longest = std::max({w,h,1280u});
    const unsigned width = std::max(1u, w * 1280 / longest), height = std::max(1u, h * 1280 / longest);
    auto info = Vulkan::ImageCreateInfo::render_target(width, height, VK_FORMAT_R8G8B8A8_UNORM);
    info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    auto picture = device.create_image(info);
    if (!picture) throw std::runtime_error("Cannot create paused game picture");
    auto command = device.request_command_buffer();
    Vulkan::RenderPassInfo pass{};
    pass.num_color_attachments = pass.clear_attachments = pass.store_attachments = 1;
    pass.color_attachments[0] = &picture->get_view();
    pass.clear_color[0].float32[3] = 1;
    command->begin_render_pass(pass);
    command->set_opaque_sprite_state();
    impl->DrawScene(*command, impl->displayedImage, impl->displayedSmooth, impl->displayedWidescreen, width, height, false);
    command->end_render_pass();
    command->image_barrier(*picture, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    device.submit(command);
    impl->pausedPicture = std::move(picture);
}

std::vector<uint8_t> GsDisplay::SavePausedPicture() {
    if (!impl->pausedPicture) throw std::logic_error("No paused picture");
    auto& image = *impl->pausedPicture;
    const auto width = image.get_width(), height = image.get_height();
    auto& device = impl->wsi.get_device();
    Vulkan::BufferCreateInfo info{};
    info.domain = Vulkan::BufferDomain::CachedHost;
    info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    info.size = size_t(width) * height * 4;
    auto buffer = device.create_buffer(info);
    if (!buffer) throw std::runtime_error("Cannot allocate paused picture staging buffer");
    std::vector<uint8_t> bytes;
    bytes.reserve(8 + info.size);
    StateWriter out(bytes);
    out.Fields(width,height);
    auto command = device.request_command_buffer();
    command->image_barrier(image, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
        VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    copy.imageExtent = {width,height,1};
    command->copy_image_to_buffer(*buffer,image,1,&copy);
    command->image_barrier(image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    command->buffer_barrier(*buffer, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
    Vulkan::Fence fence;
    device.submit(command,&fence);
    fence->wait();
    auto* pixels = static_cast<const uint8_t*>(device.map_host_buffer(*buffer,Vulkan::MEMORY_ACCESS_READ_BIT));
    if (!pixels) throw std::runtime_error("Cannot read paused picture");
    out.Bytes({pixels,static_cast<size_t>(info.size)});
    device.unmap_host_buffer(*buffer,Vulkan::MEMORY_ACCESS_READ_BIT);
    return bytes;
}

std::function<void()> GsDisplay::PreparePausedPicture(std::span<const uint8_t> bytes) {
    StateReader reader(bytes);
    unsigned width{}, height{};
    reader.Fields(width,height);
    if (!width || !height || width > 1280 || height > 1280)
        throw std::invalid_argument("Invalid saved game picture dimensions");
    const auto pixels = reader.Take(size_t(width)*height*4);
    reader.Finish();
    auto info = Vulkan::ImageCreateInfo::immutable_2d_image(width,height,VK_FORMAT_R8G8B8A8_UNORM);
    info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    Vulkan::ImageInitialData initial{};
    initial.data = pixels.data();
    auto picture = impl->wsi.get_device().create_image(info,&initial);
    if (!picture) throw std::runtime_error("Cannot upload saved game picture");
    return [this,picture=std::move(picture)] { impl->pausedPicture = picture; };
}

void GsDisplay::SetMenuPanel(unsigned width,unsigned height,std::span<const uint8_t> bgra) {
    if (!width || !height || width>2048 || height>2048 || size_t(width)*height*4 != bgra.size())
        throw std::invalid_argument("Invalid pause menu panel");
    const auto info = Vulkan::ImageCreateInfo::immutable_2d_image(width,height,VK_FORMAT_B8G8R8A8_UNORM);
    Vulkan::ImageInitialData initial{};
    initial.data = bgra.data();
    auto panel = impl->wsi.get_device().create_image(info,&initial);
    if (!panel) throw std::runtime_error("Cannot upload pause menu panel");
    impl->menuPanel = std::move(panel);
}

void GsDisplay::PresentMenu() {
    if (impl->window.Minimized()) return;
    WaitPreviousFrame();
    impl->gs->Flush();
    BeginWindowFrame();
    auto& device = impl->wsi.get_device();
    const auto& surface = device.get_swapchain_view().get_image();
    const float w = float(surface.get_width()), h = float(surface.get_height());
    auto pass = device.get_swapchain_render_pass(Vulkan::SwapchainRenderPass::ColorOnly);
    pass.clear_color[0].float32[3] = 1;
    auto command = device.request_command_buffer();
    command->begin_render_pass(pass);
    command->set_opaque_sprite_state();
    const auto draw = [&](const Vulkan::ImageHandle& texture,float fitWidth,float fitHeight,unsigned turns) {
        if (!texture) return;
        auto& program = turns ? impl->rotatedProgram : impl->unrotatedProgram;
        if (!program) program=CreateGsPresentProgram(device,turns!=0);
        command->set_program(program);
        const float width = float((turns&1u) ? texture->get_height() : texture->get_width());
        const float height = float((turns&1u) ? texture->get_width() : texture->get_height());
        const float scale = std::min(fitWidth/width, fitHeight/height);
        const float tw = width*scale, th = height*scale;
        command->set_viewport({(w-tw)/2,(h-th)/2,tw,th,0,1});
        command->set_texture(0,0,texture->get_view(), Vulkan::StockSampler::LinearClamp);
        command->draw(3,1,turns*3);
    };
    // CapturePausedPicture already includes the game's rotation.
    draw(impl->pausedPicture,w,h,0);
    command->set_transparent_sprite_state();
    const auto& layout=impl->presentation;
    const float canvasWidth=layout.canvasAspect>0 ? std::min(w,h*layout.canvasAspect) : w;
    const float canvasHeight=layout.canvasAspect>0 ? canvasWidth/layout.canvasAspect : h;
    draw(impl->menuPanel,canvasWidth*0.83f,canvasHeight*0.83f,layout.quarterTurns);
    command->end_render_pass();
    device.submit(command,&impl->pending);
    EndWindowFrame(false);
}

void GsDisplay::CloseMenu() {
    impl->pausedPicture.reset();
    impl->menuPanel.reset();
    impl->lastPresent=0;
}

bool GsDisplay::Present(const GsFrame& request,bool repeatCompletedImage) {
    const auto renderStart=frame_trace::Stamp();
    impl->window.reflex.BeginOutput();
    auto& state=*impl->gs->impl;
    state.CheckOwner();
    input_trace::Record(input_trace::Kind::PresentStart,request.vsyncTick,request.dispfb1,request.dispfb2);
    auto* trace=frame_trace::Get(request.vsyncTick);
    if(trace){trace->presentStart=renderStart;trace->presentedReady=request.Prepared();trace->repeated=repeatCompletedImage;}
    WaitPreviousFrame();
    if(trace){trace->gpuWait=impl->tracedGpuWait;impl->tracedGpuWait=0;}
    // Texture uploads can retain Granite command buffers between GS packets.
    // WSI begins a new allocation context and waits for all recorded buffers
    // to be submitted. Drain PGS before that boundary, rather than waiting on
    // our own pending upload inside begin_frame(). No device-wide idle wait.
    impl->Mark(Stage::FlushGs);
    impl->gs->Flush();
    if(trace)trace->flushed=frame_trace::Stamp();
    impl->Mark(Stage::Acquire);
    BeginWindowFrame();
    if(input_trace::Enabled()) {
        Vulkan::PresentationStats stats{};
        if(impl->wsi.get_presentation_stats(stats) && stats.feedback_present_id!=impl->lastFeedback) {
            impl->lastFeedback=stats.feedback_present_id;
            input_trace::Record(input_trace::Kind::Feedback,request.vsyncTick,stats.feedback_present_id,
                                stats.gpu_done_ts,stats.present_done_ts);
        }
        if(impl->frames%120==0)input_trace::Record(input_trace::Kind::ClockLink,request.vsyncTick,
                                                 uint64_t(Util::get_current_time_nsecs()));
    }
    if(trace)trace->acquired=frame_trace::Stamp();
    auto& device=impl->wsi.get_device();
    const auto& destination=device.get_swapchain_view().get_image();
    const bool smooth=!request.fixedFieldDrawing && (request.smode2&3u)==3u;
    const bool currentField=request.fixedFieldDrawing && (request.smode2&3u)==3u;
    const bool reuse=repeatCompletedImage && impl->lastReadyImage.image;
    impl->Mark(reuse?Stage::ReuseImage:Stage::Scanout);
    auto source=reuse?impl->lastReadyImage:state.ScanoutFlushed(request,VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,currentField);
    impl->Mark(source.image?Stage::SourceImage:Stage::EmptyImage);
    // A held display page can span two CRT fields. Reuse its completed pixels
    // without running the deinterlacer twice on the same source field.
    if(state.trackFieldBlits && request.Prepared())impl->lastReadyImage=source;
    else impl->lastReadyImage.image.reset();
    if(trace)trace->scanned=frame_trace::Stamp();
    auto command=device.request_command_buffer();
    if(source.image)
        impl->pixels.Copy(device,*command,*source.image,request,source.interlace_phase);
    // Granite's swapchain render pass discards on clear, waits on acquire
    // at color output and transitions its attachment to PRESENT on exit.
    Vulkan::RenderPassInfo pass{};
    pass.num_color_attachments=1;pass.color_attachments[0]=&device.get_swapchain_view();
    pass.clear_attachments=1;pass.store_attachments=1;
    impl->Mark(Stage::BeginPass);
    command->begin_render_pass(pass);command->set_opaque_sprite_state();
    impl->DrawScene(*command,source.image,smooth,request.widescreen,destination.get_width(),destination.get_height(),true);
    impl->Mark(Stage::EndPass);
    command->end_render_pass();
    impl->Mark(Stage::Submit);
    device.submit(command,&impl->pending);
    impl->pendingFrame=impl->frames;
    impl->Mark(Stage::Submitted);
    impl->pixels.Submitted(request.vsyncTick);
    input_trace::Record(input_trace::Kind::Submit,request.vsyncTick);
    if(trace)trace->submitted=frame_trace::Stamp();
    if(request.Prepared()) {
        // Pace ready frames on the existing guest clock. If drawing ran late,
        // present immediately rather than slipping to another display slot.
        const auto now=std::chrono::steady_clock::now();
        if(request.presentAfter>now && request.presentAfter-now<std::chrono::milliseconds(17)) {
            std::unique_lock lock(impl->presentMutex);
            impl->presentTimer.Until(lock,request.presentAfter,[]{return false;},impl->presentWake);
        }
    }
    impl->Mark(Stage::Present);
    const auto presentStart=frame_trace::Stamp();
    if(!EndWindowFrame(false))return false;
    impl->displayedImage = source.image;
    impl->displayedSmooth = smooth;
    impl->displayedWidescreen = request.widescreen;
    impl->displayedWidth = destination.get_width();
    impl->displayedHeight = destination.get_height();
    const auto presentEnd=frame_trace::Stamp();
    impl->RecordPresent(request.vsyncTick,renderStart,presentStart,presentEnd);
    impl->Mark(Stage::Presented);
    if(impl->frames==0)StartupTrace("first-present-returned");
    if(input_trace::Enabled())input_trace::Record(input_trace::Kind::PresentEnd,request.vsyncTick,
                                                 impl->wsi.get_last_submitted_present_id());
    if(trace)trace->presented=presentEnd;
    if(impl->window.amdUpdate)impl->window.amdField.store(request.vsyncTick+1);
    impl->window.reflex.AfterPresent(impl->wsi.get_last_submitted_present_id(),request.vsyncTick);
    ++impl->frames;
    impl->Mark(Stage::BetweenFrames);
    return true;
}
}
