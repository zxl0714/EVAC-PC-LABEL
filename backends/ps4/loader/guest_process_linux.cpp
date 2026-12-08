#include "guest_process_linux.h"
#include "../daioujou_death_label.h"
#include "import_bindings_linux.h"
#include "module_symbols.h"
#include "native_services.h"
#include "../guest_heap.h"
#include "../native_async_log.h"
#include "../native_community_rounds.h"
#include "../native_host_timing.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

using namespace cave::ps4;
namespace fs = std::filesystem;
namespace {
[[noreturn]] void Fatal(const char *reason) noexcept {
    std::fprintf(stderr, "PS4 guest: %s\n", reason);
    std::fflush(stderr);
    _exit(1);
}
struct Image {
    Reader reader;
    std::string name;
    Header header;
    ModuleMetadata module{};
    ImageReservation memory;
    std::array<uint8_t, 32> contract{};
    std::unique_ptr<ImportBindings> bindings;
    std::vector<Relocation> import_slots;
    std::atomic<int> handle{};
    int start_result{};
    bool started{};
    unsigned load_count{};
    ModuleRestartData restart_data;
    bool previously_started{};
    std::vector<Segment> segments;
    std::vector<Import> imports;
    std::vector<Export> exports;
    Image(fs::path path, bool prx)
        : reader(path), name(path.filename()), header(ReadImageHeader(reader, prx)) {
        if (prx)
            module = ReadModuleMetadata(reader, header);
        memory = ReserveImageMemory(header.image_size);
        if (!memory.address)
            throw std::runtime_error("No address for " + name);
        try {
            segments = LoadImageSegments(reader, header, memory.address);
            ReadImageSymbols(reader, header, module, segments, imports, exports);
            if (!ContainsImageRange(segments, prx ? module.init : header.entry, 1, true))
                throw std::runtime_error("Invalid entry in " + name);
            if ((header.procparam && !ContainsImageRange(segments, header.procparam, 8)) ||
                (prx && (module.flags & 2) && !ContainsImageRange(segments, module.fini, 1, true)))
                throw std::runtime_error("Invalid process parameters or module finalizer in " + name);
        } catch (...) {
            munmap(memory.address, memory.bytes);
            throw;
        }
    }
    ~Image() {
        if (memory.address)
            munmap(memory.address, memory.bytes);
    }
};
std::vector<std::unique_ptr<Image>> images;
std::recursive_mutex module_gate;
int next_module = 0x100;
} // namespace
bool NativeExecutableAddress(std::uintptr_t address) {
    for (auto &im : images) {
        auto base = (std::uintptr_t)im->memory.address;
        if (im.get() != images.front().get() && !im->handle)
            continue;
        if (address >= base && ContainsImageRange(im->segments, address - base, 1, true))
            return true;
    }
    return false;
}
namespace {
void BindPublished(Image &provider) {
    for (const auto &im : images) {
        for (std::size_t i = 0; i < im->imports.size(); ++i) {
            auto &imp = im->imports[i];
            if (!imp.pending)
                continue;
            const auto id = imp.nid.substr(0, imp.nid.find('#'));
            for (const auto &e : provider.exports) {
                if (e.symbol.type != imp.type || e.symbol.module != imp.module ||
                    e.symbol.library != imp.library || e.symbol.nid.substr(0, e.symbol.nid.find('#')) != id)
                    continue;
                auto target = (uintptr_t)(provider.memory.address + e.offset);
                im->bindings->Bind(i, imp, target, im->memory.address, im->segments, im->import_slots);
                if (imp.type == 1) imp.address = target;
                imp.pending = false;
                break;
            }
        }
    }
}
int LoadModule(const char *path, uint64_t bytes, const void *argument, unsigned flags, const void *options,
               int *result) noexcept try {
    std::string name;
    if (!ModulePath(path, name) || flags || options || (bytes && !argument) || bytes > 1024 * 1024)
        return static_cast<int>(0x80020016u);
    if (result && !NativeMemoryWritable(result, sizeof(*result)))
        return static_cast<int>(0x8002000eu);
    std::lock_guard lock(module_gate);
    for (auto &im : images) {
        if (strcasecmp(im->name.c_str(), (name + ".ktmodule").c_str()))
            continue;
        if (!im->handle) {
            auto file = OpenNativeContentFile("/app0/" + name);
            if (!file)
                throw std::runtime_error("missing original module");
            VerifyModuleDigest(*file, im->header.source_sha256);
            if (im->previously_started)
                im->restart_data.Restore(im->memory.address, im->imports);
            else
                im->restart_data.Capture(im->memory.address, im->segments);
            im->handle = next_module++;
            BindPublished(*im);
            im->start_result = reinterpret_cast<int (*)(uint64_t, const void *, void *)>(
                im->memory.address + im->module.init)(bytes, argument, nullptr);
            im->started = true;
            im->previously_started = true;
            std::cout << "original module " << name << " started, result=" << im->start_result << std::endl;
        }
        if (!im->started) return static_cast<int>(0x80020010u);
        ++im->load_count;
        if (result && !CopyToNativeMemory(result, &im->start_result, sizeof(*result)))
            return static_cast<int>(0x8002000eu);
        return im->handle;
    }
    return static_cast<int>(0x80020002u);
} catch (const std::exception &e) {
    Fatal(e.what());
}
int StopModule(int handle, uint64_t bytes, const void *argument, unsigned flags, const void *options,
               int *result) noexcept {
    if (!handle || flags || options || (bytes && !argument)) return static_cast<int>(0x80020016u);
    if (result && !NativeMemoryWritable(result, sizeof(*result))) return static_cast<int>(0x8002000eu);
    std::unique_lock lock(module_gate);
    for (const auto &im : images) {
        if (im->handle != handle) continue;
        if (!im->started) return static_cast<int>(0x80020010u);
        if (--im->load_count) return 0;
        im->started = false;
        lock.unlock();
        int stopped = 0;
        if (im->module.flags & 2)
            stopped = reinterpret_cast<int (*)(uint64_t, const void *, void *)>(
                im->memory.address + im->module.fini)(bytes, argument, nullptr);
        lock.lock();
        im->handle = 0;
        return !result || CopyToNativeMemory(result, &stopped, sizeof(stopped)) ? 0 : static_cast<int>(0x8002000eu);
    }
    return static_cast<int>(0x80020003u);
}
int ModuleSym(int handle, const char *symbol, void **out) noexcept try {
    if (!out || !NativeMemoryWritable(out, sizeof(*out)))
        return static_cast<int>(0x8002000eu);
    if (!symbol || !*symbol || strnlen(symbol, 4097) > 4096)
        return static_cast<int>(0x80020016u);
    std::lock_guard lock(module_gate);
    for (auto &im : images)
        if (im->handle && im->handle == handle) {
            auto nid = SymbolNid(symbol);
            void *found = nullptr;
            for (const auto &entry : im->exports) {
                auto id = entry.symbol.nid.substr(0, entry.symbol.nid.find('#'));
                if (id == symbol || id == nid) {
                    void *addr = im->memory.address + entry.offset;
                    if (found && found != addr)
                        throw std::runtime_error("ambiguous export");
                    found = addr;
                }
            }
            if (!CopyToNativeMemory(out, &found, sizeof(found)))
                return static_cast<int>(0x8002000eu);
            return found ? 0 : static_cast<int>(0x80020003u);
        }
    return static_cast<int>(0x80020003u);
} catch (const std::exception &e) {
    Fatal(e.what());
}

unsigned char *missing_base;
std::vector<std::string> names;
void OnFault(int sig, siginfo_t *info, void *raw) {
    auto offset = (uintptr_t)info->si_addr - (uintptr_t)missing_base;
    if (missing_base && offset / 4096 < names.size()) {
        const auto &s = names[offset / 4096];
        write(2, s.data(), s.size());
        const auto &ctx = *static_cast<ucontext_t *>(raw);
        char hex[] = "arg0=0x0000000000000000\n";
        auto v = (uint64_t)ctx.uc_mcontext.gregs[REG_RDI];
        for (int i = 22; i >= 7; --i) {
            hex[i] = "0123456789abcdef"[v & 15];
            v >>= 4;
        }
        write(2, hex, sizeof(hex) - 1);
        _exit(77);
    }
    auto addr = [](const char *label, size_t n, uintptr_t v) {
        char hex[] = "0000000000000000\n";
        for (int i = 15; i >= 0; --i) {
            hex[i] = "0123456789abcdef"[v & 15];
            v >>= 4;
        }
        write(2, label, n);
        write(2, hex, 17);
    };
    addr("guest/host RIP ", 15, static_cast<ucontext_t *>(raw)->uc_mcontext.gregs[REG_RIP]);
    addr("fault-address ", 14, (uintptr_t)info->si_addr);
    addr("stack ", 6, static_cast<ucontext_t *>(raw)->uc_mcontext.gregs[REG_RSP]);
    _exit(128 + sig);
}
void InstallFaultDiagnostics() {
    struct sigaction action {};
    action.sa_sigaction = OnFault;
    action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    for (int signal : {SIGSEGV, SIGBUS, SIGILL})
        if (sigaction(signal, &action, nullptr))
            throw std::system_error(errno, std::generic_category(), "Cannot install guest fault handler");
}
} // namespace

namespace {
thread_local int guest_errno{};
}
void SetNativeErrno(int e) { guest_errno = e; }
int *GuestErrno() { return &guest_errno; }
bool EmitNativeSemaphoreWait(std::uint64_t handle, int requested, int result, const void *caller,
                             const NativeSemaphoreWaitTiming &timing) noexcept {
    return NativeLogf("{\"event\":\"native_semaphore_wait\",\"handle\":%llu,\"requested\":%d,\"result\":%d,"
                      "\"caller\":\"%p\",\"queued_us\":%llu,\"resume_us\":%llu}\n",
                      static_cast<unsigned long long>(handle), requested, result, caller,
                      static_cast<unsigned long long>(timing.queued_clock_us),
                      static_cast<unsigned long long>(timing.resumed_clock_us)) >= 0;
}
bool EmitNativeHostOperation(const char *name, const char *category, uint64_t detail, const void *caller,
                             uint64_t began, uint64_t completed, uint64_t suppressed) noexcept {
    return NativeLogf("{\"event\":\"native_host_operation\",\"name\":\"%s\",\"category\":\"%s\",\"detail\":%"
                      "llu,\"caller\":\"%p\",\"begin\":%llu,\"end\":%llu,\"suppressed\":%llu}\n",
                      name, category, static_cast<unsigned long long>(detail), caller,
                      static_cast<unsigned long long>(began), static_cast<unsigned long long>(completed),
                      static_cast<unsigned long long>(suppressed)) >= 0;
}
void TraceNativeApi(const char *name, uint64_t value, const void *caller) {
    NativeLogf("{\"event\":\"native_api\",\"name\":\"%s\",\"value\":%llu,\"caller\":\"%p\"}\n", name,
               static_cast<unsigned long long>(value), caller);
}
[[noreturn]] void UnsupportedApi(const char *name, uint64_t, const void *) { Fatal(name); }
[[noreturn]] void StopForNativeWindowClose(const char *, unsigned video, unsigned, const void *) {
    const bool complete = CompleteNativePresentationShutdown(static_cast<int>(video));
    StopNativeAsyncLog();
    std::fflush(nullptr);
    _exit(complete ? 0 : 1);
}

namespace {
GuestHeap heap;
void *GuestNew(size_t bytes) {
    auto p = heap.Allocate(bytes);
    if (!p)
        Fatal("Invalid guest heap operation");
    return p;
}
void *GuestMalloc(size_t bytes) { return heap.Allocate(bytes); }
void *GuestCalloc(size_t count, size_t n) { return heap.AllocateZeroed(count, n); }
void *GuestAligned(size_t alignment, size_t bytes) {
    if (!alignment || alignment > (std::size_t{1} << 30)) {
        SetNativeErrno(12);
        return nullptr;
    }
    auto *p = heap.AllocateAligned(bytes, std::max<std::size_t>(32, std::bit_ceil(alignment)));
    if (!p)
        SetNativeErrno(12);
    return p;
}
void GuestFree(void *p) {
    if (!heap.Release(p))
        Fatal("Invalid guest heap operation");
}
void *GuestNewNothrow(size_t bytes, const void *) { return heap.Allocate(bytes); }
void VerifiedInitEnv() { /* The verified original implementation returns immediately. */
}

struct ExitEntry {
    void (*simple)();
    void (*object)(void *);
    void *arg;
    void *dso;
};
std::vector<ExitEntry> exits;
std::mutex exit_mutex;
void ProgramExit() { NativeLogf("{\"event\":\"game_exit_callback\"}\n"); }
int AddExit(ExitEntry entry) noexcept try {
    std::lock_guard lock(exit_mutex);
    if (exits.size() >= 4096)
        return -1;
    exits.push_back(entry);
    return 0;
} catch (...) {
    return -1;
}
int RegisterExit(void (*fn)()) {
    if (fn != ProgramExit && !NativeExecutableAddress(reinterpret_cast<std::uintptr_t>(fn)))
        return -1;
    return AddExit({fn, nullptr, nullptr, nullptr});
}
int RegisterObjectExit(void (*fn)(void *), void *arg, void *dso) {
    if (!NativeExecutableAddress(reinterpret_cast<std::uintptr_t>(fn)))
        return -1;
    return AddExit({nullptr, fn, arg, dso});
}
void Finalize(void *dso) {
    for (;;) {
        ExitEntry entry{};
        {
            std::lock_guard lock(exit_mutex);
            auto it = std::find_if(exits.rbegin(), exits.rend(),
                                   [&](const auto &x) { return !dso || x.dso == dso; });
            if (it == exits.rend())
                return;
            entry = *it;
            exits.erase(std::next(it).base());
        }
        if (entry.object)
            entry.object(entry.arg);
        else
            entry.simple();
    }
}
const unsigned char no_throw_tag{};
[[noreturn]] void StackCheckFailure() { Fatal("Guest stack canary failed"); }
std::uint64_t ResolveProcessImport(const Image &image, const Import &symbol, std::uint64_t *guard) {
    const std::string_view nid(symbol.nid.data(), symbol.nid.find('#') == std::string::npos
                                                      ? symbol.nid.size()
                                                      : symbol.nid.find('#'));
    if (symbol.library == "libkernel" && symbol.module == "libkernel") {
        if (symbol.type == 1 && nid == "f7uOxY9mM1U")
            return reinterpret_cast<uintptr_t>(guard);
        if (symbol.type != 2)
            return 0;
        if (nid == "wzvqT4UqKX8")
            return reinterpret_cast<uintptr_t>(&LoadModule);
        if (nid == "QKd0qM58Qes")
            return reinterpret_cast<uintptr_t>(&StopModule);
        if (nid == "LwG8g3niqwA")
            return reinterpret_cast<uintptr_t>(&ModuleSym);
        if (nid == "9BcDykPmo1I")
            return reinterpret_cast<uintptr_t>(&GuestErrno);
        if (nid == "Ou3iL1abvng")
            return reinterpret_cast<uintptr_t>(&StackCheckFailure);
    }
    if (symbol.library != "libc" || symbol.module != "libc")
        return 0;
    if (symbol.type == 1 && nid == "NLwJ3q+64bY")
        return reinterpret_cast<uintptr_t>(&no_throw_tag);
    if (symbol.type != 2)
        return 0;
    if ((image.header.capabilities & 1) && nid == "bzQExy189ZI")
        return (uintptr_t)VerifiedInitEnv;
    if (nid == "fJnpuVVBbKk" || nid == "hdm0YfMa7TQ")
        return (uintptr_t)GuestNew;
    if (nid == "ryUxD-60bKM" || nid == "Jh5qUcwiSEk")
        return (uintptr_t)GuestNewNothrow;
    if (nid == "z+P+xCnWLBk" || nid == "MLWl90SFWNE" || nid == "tIhsqj0qsFE")
        return (uintptr_t)GuestFree;
    if (nid == "gQX+4GDQjpM")
        return (uintptr_t)GuestMalloc;
    if (nid == "2X5agFjKxMc")
        return (uintptr_t)GuestCalloc;
    if (nid == "Ujf3KzMvRmI")
        return (uintptr_t)GuestAligned;
    if (nid == "8G2LB+A3rzg")
        return (uintptr_t)RegisterExit;
    if (nid == "tsvEmnenz48")
        return (uintptr_t)RegisterObjectExit;
    if (nid == "H2e8t5ScQGc")
        return (uintptr_t)Finalize;
    return 0;
}
} // namespace

namespace cave::ps4 {
void InstallGuestFaultDiagnostics() { InstallFaultDiagnostics(); }
int RunGuestProcess(const PreparedGame &prepared) {
    images.emplace_back(std::make_unique<Image>(prepared.executable, false));
    for (const auto &f : fs::directory_iterator(prepared.modules))
        if (f.path().extension() == ".ktmodule")
            images.emplace_back(std::make_unique<Image>(f.path(), true));
    std::unique_ptr<uint64_t, decltype(&ReleaseGuestStackGuard)> guard(CreateGuestStackGuard(),
                                                                       ReleaseGuestStackGuard);
    size_t total = 0;
    for (const auto &im : images)
        total += im->imports.size();
    names.reserve(total);
    missing_base = static_cast<unsigned char *>(
        mmap(nullptr, total * 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (missing_base == MAP_FAILED)
        throw std::runtime_error("Cannot reserve unresolved import diagnostics");
    size_t relocated = 0;
    for (const auto &im : images) {
        im->bindings = std::make_unique<ImportBindings>(im->imports.size());
        for (auto &sym : im->imports) {
            sym.address = ResolveNativeService(sym);
            if (!sym.address)
                sym.address = ResolveProcessImport(*im, sym, guard.get());
            if (!sym.address) {
                sym.address = (uintptr_t)(missing_base + names.size() * 4096);
                sym.pending = true;
                if (sym.type == 2)
                    sym.address = im->bindings->Function(&sym - im->imports.data(), sym.address);
                names.push_back("Unresolved import: " + im->name + " " + sym.library + " " + sym.name + " " +
                                sym.nid + "\n");
            }
        }
        auto slots =
            ApplyImageRelocations(im->reader, im->header, im->memory.address, im->segments, im->imports,
                                  im == images.front() ? nullptr : &im->restart_data);
        im->bindings->Seal();
        im->import_slots = slots;
        for (const auto &slot : slots) {
            uint64_t actual{};
            memcpy(&actual, im->memory.address + slot.address, 8);
            if (actual != im->imports.at(slot.value).address + (uint64_t)slot.addend)
                throw std::runtime_error("Import relocation mismatch");
        }
        relocated += im->header.relocations;
        if (im->header.capabilities & 2) {
            im->reader.Value<uint64_t>();
            im->reader.Value<uint64_t>();
        }
        im->contract = im->header.capabilities & 4 ? im->reader.Value<std::array<uint8_t, 32>>()
                                                   : im->header.source_sha256;
        im->reader.End();
        if (im == images.front()) {
            InstallNativeCommunityRounds(im->memory.address, im->header.image_size, im->contract);
            DaioujouDeathLabel::InstallBinding({im->memory.address, size_t(im->header.image_size)}, im->contract);
        }
        ProtectImageSegments(im->memory.address, im->segments);
    }

    NativeLogf("{\"event\":\"guest_images_loaded\",\"images\":%zu,\"relocations\":%zu}\n", images.size(),
               relocated);
    const auto &main = *images.front();
    for (const auto *name : LinkedOriginalModules(main.contract)) {
        int result{};
        if (LoadModule((std::string("/app0/") + name).c_str(), 0, nullptr, 0, nullptr, &result) < 0 ||
            result < 0)
            throw std::runtime_error("Cannot initialize linked module " + std::string(name));
    }
    struct Parameters {
        std::uint64_t argc;
        const char *argv[33];
    } parameters{1, {"eboot.bin"}};
    using Entry = void (*)(Parameters *, void (*)());
    reinterpret_cast<Entry>(main.memory.address + main.header.entry)(&parameters, ProgramExit);
    return 0;
}
} // namespace cave::ps4
