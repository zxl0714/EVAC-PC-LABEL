#pragma once
#include "external_program.h"
#include "provider_registry.h"
#include <stdexcept>
#ifdef __linux__
#include <unistd.h>
#endif

namespace cave::launcher {
struct NativeLaunch {
    fs::path program, data;
    std::string argument;
};

// Match the standalone layout first. Pass the shared data directory only to
// providers that explicitly support it. No writes, copies or symlinks.
inline NativeLaunch InspectNative(const Provider& provider,const fs::path& root,
                                  const fs::path& source,bool explicitData=false) {
    const auto directory=DataChild(root,provider.directory);
    if(directory!=root/provider.directory)throw std::runtime_error("Redirected provider directory");
    const auto program=ExternalProgram(root,provider.Program(kLinuxTarget));
    if(!Within(program,directory) || !fs::is_regular_file(program))
        throw std::runtime_error("Install "+provider.repository+" in "+Utf8(directory));
#ifdef __linux__
    if(access(program.c_str(),X_OK)!=0)throw std::runtime_error("Not executable: "+Utf8(program));
#endif
    const auto target=program.parent_path()/provider.data;
    const auto* edition=nativeRegistry.Find(provider.edition);
    const auto marker=edition?edition->marker:"default.xex";
    if(!explicitData) {
        if(fs::is_regular_file(target/marker))return {program,target,{}};
        if(!edition) {
            if(fs::is_directory(target)) {
                for(const auto& file:fs::directory_iterator(target))
                    if(file.is_directory() && fs::is_regular_file(file.path()/marker))return {program,file.path(),{}};
            }
            for(const auto& file:fs::directory_iterator(program.parent_path()))
                if(file.is_regular_file() && (file.path().extension()==".iso" || file.path().extension()==".ISO"))
                    return {program,target,{}}; // Upstream handles first-run extraction.
        }
    }
    if(!provider.acceptsDataRoot) {
        if(explicitData)throw std::runtime_error("This provider does not support --data-dir");
        throw std::runtime_error("Expected "+marker+" in "+Utf8(target));
    }
    const auto data=Resolve(root,source);
    if(!fs::is_regular_file(data/marker))
        throw std::runtime_error("Expected "+marker+" in "+Utf8(target)+" or "+Utf8(data));
    return {program,data,"--game_data_root="+Utf8(data)};
}
}
