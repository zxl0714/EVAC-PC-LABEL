#pragma once
#ifdef _WIN32
#include <windows.h>
#define CAVE_MODULE_EXPORT __declspec(dllexport)
#else
#include <dlfcn.h>
#define CAVE_MODULE_EXPORT __attribute__((visibility("default")))
#endif

namespace cave::xbox360 {
template<class Function> Function HostFunction(const char* name) {
#ifdef _WIN32
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(nullptr),name));
#else
    return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT,name));
#endif
}
}  // namespace cave::xbox360
