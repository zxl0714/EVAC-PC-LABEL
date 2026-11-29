#pragma once
#include "gs_device.h"
#include "gs_scanout.h"
#include "gs_viewport.h"
#include <memory>
#include <string>
#include <stdexcept>

#ifndef _WIN32
union SDL_Event;
#endif
namespace cave::ps2 {
struct GsOverlay;
class GsWindowClosed : public std::runtime_error {
public: GsWindowClosed():std::runtime_error("PS2 graphics window closed"){}
};
// The window thread owns WSI and the GS device. The game sends ordered commands
// through the queue; it never drives this object from the EE thread.
class GsDisplay {
public:
    GsDisplay(unsigned width,unsigned height,const std::wstring& title,bool vsync,
              bool reflex,bool amdAntiLag,void* existingWindow,void* closeEvent,
              const GsPresentation& presentation,std::shared_ptr<GsOverlay> overlay);
    ~GsDisplay();
    GsDisplay(const GsDisplay&)=delete;
    GsDisplay& operator=(const GsDisplay&)=delete;
    GsDevice& Device();
    bool Alive();
    bool Focused() const;
#ifndef _WIN32
    void SetCloseShortcut(std::function<bool(const SDL_Event*,bool)> handler);
#endif
    void SetKeyHandler(std::function<void(unsigned,bool)> handler);
    void ToggleFullscreen();
    void ResetForProgram();
    void SetScanoutMapper(ScanoutMapper mapper);
    void ReleaseBorrowedSurface();
    void RestoreBorrowedSurface();
    // Gate commands for the next game frame, rather than waiting only after
    // those commands have already been sent to the GPU.
    void WaitPreviousFrame();
    void BeforeInput(uint64_t responseField,unsigned budgetUs);
    void SimulationReady(uint64_t responseField);
    void PresentLoadingFrame();
    // The pause menu redraws a retained picture without advancing the GS.
    void CapturePausedPicture();
    std::vector<uint8_t> SavePausedPicture();
    std::function<void()> PreparePausedPicture(std::span<const uint8_t> bytes);
    void SetMenuPanel(unsigned width, unsigned height, std::span<const uint8_t> bgra);
    void PresentMenu();
    void CloseMenu();
    // False means a resize discarded this frame. Closing the window raises GsWindowClosed.
    bool Present(const GsFrame& request,bool repeatCompletedImage=false);
private:
    void BeginWindowFrame();
    bool EndWindowFrame(bool loading);
    class Impl;
    std::unique_ptr<Impl> impl;
};
}
