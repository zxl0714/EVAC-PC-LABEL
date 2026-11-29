#include "cache_memory.h"
#ifdef _WIN32
#include <Windows.h>
#else
#include "host_services.h"
#include <ucontext.h>
#endif
#include <atomic>
#include <stdexcept>

namespace Ketsui::GpuCore {
namespace {
std::atomic<CacheMemoryBackend *> backend{};
std::atomic<CacheFaultHandler> fault_handler{};
#ifdef _WIN32
LONG CALLBACK CacheException(EXCEPTION_POINTERS *exception) {
  if (exception->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
      exception->ExceptionRecord->NumberParameters < 2 ||
      exception->ExceptionRecord->ExceptionInformation[0] > 1) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  auto *memory = backend.load(std::memory_order_acquire);
  const auto address = exception->ExceptionRecord->ExceptionInformation[1];
  const auto handler = fault_handler.load(std::memory_order_acquire);
  if (!memory || !handler || !memory->IsMapped(address, 1)) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  try {
    return handler(exception, reinterpret_cast<void *>(address))
               ? EXCEPTION_CONTINUE_EXECUTION
               : EXCEPTION_CONTINUE_SEARCH;
  } catch (...) {
    constexpr char message[] =
        "gpu_core: protected memory synchronization failed\n";
    DWORD written{};
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, sizeof(message) - 1,
              &written, nullptr);
    return EXCEPTION_CONTINUE_SEARCH;
  }
}
#else
bool CacheException(void* context, void* address) noexcept {
  auto* memory = backend.load(std::memory_order_acquire);
  const auto handler = fault_handler.load(std::memory_order_acquire);
  if (!handler || !memory || !memory->IsMapped(reinterpret_cast<std::uintptr_t>(address), 1)) return false;
  try { return handler(context, address); } catch (...) { return false; }
}
#endif
} // namespace

CacheMemoryBackend &CacheMemory() {
  auto *memory = backend.load(std::memory_order_acquire);
  if (!memory) {
    throw std::logic_error("GPU cache memory backend is not configured");
  }
  return *memory;
}

CacheMemoryScope::CacheMemoryScope(CacheMemoryBackend &supplied)
    : backend{&supplied} {
  CacheMemoryBackend *expected{};
  if (!GpuCore::backend.compare_exchange_strong(expected, backend)) {
    throw std::logic_error("A GPU cache memory backend is already active");
  }
}

CacheMemoryScope::~CacheMemoryScope() {
  if (fault_handler.load()) {
    std::terminate();
  }
  GpuCore::backend.store(nullptr, std::memory_order_release);
}

void *InstallCacheFaultHandler(CacheFaultHandler handler) {
  CacheFaultHandler expected{};
  if (!handler || !fault_handler.compare_exchange_strong(expected, handler)) {
    throw std::logic_error("A GPU cache fault handler is already active");
  }
#ifdef _WIN32
  auto *registration = AddVectoredExceptionHandler(1, CacheException);
  if (!registration) {
    fault_handler.store(nullptr);
    throw std::runtime_error("Could not install GPU cache fault handler");
  }
  return registration;
#else
  try { SetCacheSignalCallback(CacheException); }
  catch (...) { fault_handler.store(nullptr); throw; }
  return &fault_handler;
#endif
}

void RemoveCacheFaultHandler(void *registration) {
#ifdef _WIN32
  if (!RemoveVectoredExceptionHandler(registration)) {
    std::terminate();
  }
#else
  if (registration != &fault_handler) std::terminate();
  SetCacheSignalCallback(nullptr);
#endif
  fault_handler.store(nullptr, std::memory_order_release);
}

bool CacheFaultIsWrite(void *context) {
#ifdef _WIN32
  return static_cast<EXCEPTION_POINTERS *>(context)
             ->ExceptionRecord->ExceptionInformation[0] == 1;
#else
  return (static_cast<ucontext_t*>(context)->uc_mcontext.gregs[REG_ERR] & 2) != 0;
#endif
}
} // namespace Ketsui::GpuCore
