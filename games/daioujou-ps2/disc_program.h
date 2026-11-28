#pragma once
#include "death_label_gadget_state.h"
#include "death_label_session.h"
#include "input_timing.h"
#include "programs.h"
#include <functional>
#include <iostream>
#include <optional>

namespace cave::daioujou_ps2 {
struct DiscProgramResult {
    std::string_view next;
    bool completed{};
};

inline DiscProgramResult RunDiscProgram(const PS2Runtime::IoPaths& paths, cave::ps2::NativeHost& host,
                                        bool hosted, bool inputTiming,
                                        const std::function<void(PS2Runtime&)>& configure = {},
                                        const DeathLabelActions* actions = nullptr,
                                        DeathLabelSession::ObserveFrame observe = {},
                                        DeathLabelGadgetFeed* feed = nullptr,
                                        std::atomic_uint64_t* firstVisibleField = nullptr) {
    PS2Runtime::setIoPaths(paths);
    const auto name = paths.elfPath.filename().string();
    PS2Runtime runtime(ProgramTable(name),host,ResolveDiscExecutable);
    runtime.setMissingFunctionPolicy(PS2Runtime::MissingFunctionPolicy::Stop);
    if (configure) configure(runtime);
    if (!runtime.initialize() || !runtime.loadELF(paths.elfPath.string()))
        throw std::runtime_error("Cannot load DaiOuJou PS2 program: " + name);
    if (!hosted) {
        // SYSTEM OPTION / MONITOR TYPE after the game applies it (SLPS-25233).
        auto* ram = runtime.memory().getRDRAM();
        if (name == "boot.elf") runtime.gs().setWidescreenFlag(ram + 0x28e2dc);
        if (name == "death.elf") runtime.gs().setWidescreenFlag(ram + 0x2908b4);
    }
    if (inputTiming) BindInputTiming(runtime,name);
    std::optional<DeathLabelGadgetFeed::Binding> gadgetBinding;
    if (feed) gadgetBinding.emplace(*feed, runtime);
    std::optional<DeathLabelSession> session;
    if (hosted) session.emplace(runtime,actions,std::move(observe),firstVisibleField,feed);
    std::cerr<<"[ps2-disc-program] active="<<name<<'\n';
    runtime.run();
    return {runtime.requestedExecutable(),session && session->Completed()};
}
}
