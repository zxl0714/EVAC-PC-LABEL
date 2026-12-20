#pragma once
#include "external_program.h"
#include "provider_data.h"
#include "provider_registry.h"
#include <stdexcept>
#ifdef __linux__
#include <unistd.h>
#endif

namespace cave::launcher {
struct NativeLaunch {
    fs::path program, data;
    std::string argument;
    bool extractIso{};
};

inline NativeLaunch LocateNativeData(const Provider& provider,const fs::path& root,const fs::path& program,
                                     const fs::path& source,bool explicitData,const Ini* config) {
    const auto target=program.parent_path()/provider.data;
    const auto* edition=nativeRegistry.Find(provider.edition);
    const auto marker=edition?edition->marker:"default.xex";
    const auto custom=config && !explicitData?ProviderDataOverride(provider,root,*config):fs::path{};
    if(!explicitData && custom.empty()) {
        if(fs::is_regular_file(target/marker))return {program,target,{}};
        if(!edition) {
            if(fs::is_directory(target)) {
                for(const auto& file:fs::directory_iterator(target))
                    if(file.is_directory() && fs::is_regular_file(file.path()/marker))return {program,file.path(),{}};
            }
            if(fs::is_directory(program.parent_path()))for(const auto& file:fs::directory_iterator(program.parent_path()))
                if(file.is_regular_file() && (file.path().extension()==".iso" || file.path().extension()==".ISO"))
                    return {program,target,{},true}; // Upstream handles first-run extraction.
        }
    }
    if(!provider.acceptsDataRoot)return {program,target,{}};
    auto data=custom;
    if(data.empty() && config && !explicitData)data=OtherCollectionData(provider,root,*config);
    if(data.empty())data=Resolve(root,source);
    return {program,data,"--game_data_root="+Utf8(data)};
}

// Match the standalone layout first. Pass the shared data directory only to
// providers that explicitly support it. No writes, copies or symlinks.
inline NativeLaunch InspectNative(const Provider& provider,const fs::path& root,
                                  const fs::path& source,bool explicitData=false,const Ini* config=nullptr) {
    const auto directory=DataChild(root,provider.directory);
    if(directory!=root/provider.directory)throw std::runtime_error("Redirected provider directory");
    const auto program=ExternalProgram(root,provider.Program(kProviderTarget));
    if(!Within(program,directory) || !fs::is_regular_file(program))
        throw std::runtime_error("Install "+provider.repository+" in "+Utf8(directory));
#ifdef __linux__
    if(access(program.c_str(),X_OK)!=0)throw std::runtime_error("Not executable: "+Utf8(program));
#endif
    if(explicitData && !provider.acceptsDataRoot)
        throw std::runtime_error("This provider does not support --data-dir");
    const auto result=LocateNativeData(provider,root,program,source,explicitData,config);
    const auto* edition=nativeRegistry.Find(provider.edition);
    const auto marker=edition?edition->marker:"default.xex";
    if(!result.extractIso && !fs::is_regular_file(result.data/marker))
        throw std::runtime_error("Expected "+marker+" in "+Utf8(result.data));
    return result;
}
}
