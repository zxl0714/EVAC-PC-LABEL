#include "native_threads.h"
#include "native_diagnostics.h"
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <latch>

namespace {
using Token = std::uint64_t;
using Entry = void*(*)(void*);
using Create = int(*)(Token*, const Token*, Entry, void*, const char*);
using Join = int(*)(Token, void**);
template<class F> F Import(const char* nid) { return reinterpret_cast<F>(ResolveThreadImport(nid)); }
const auto create = Import<Create>("6UgtwV+0zb4");
const auto join = Import<Join>("onNY9Byn-W8");
struct Run {
    pid_t parent = gettid();
    Token token{};
    std::latch entered{1}, resume{1};
    cpu_set_t affinity{};
    bool valid{};
};

void* Child(void* context) {
    return NativeGuestThreadPriority() == 699 ? context : nullptr;
}

void* Worker(void* context) {
    auto& state = *static_cast<Run*>(context);
    pthread_attr_t attrs;
    const bool queried = pthread_getattr_np(pthread_self(), &attrs) == 0;
    std::size_t stack{};
    if (queried) {
        pthread_attr_getstacksize(&attrs, &stack);
        pthread_attr_destroy(&attrs);
    }
    cpu_set_t actual{};
    char name[16]{};
    const bool host = gettid() != state.parent && stack >= 256 * 1024 &&
        !pthread_getaffinity_np(pthread_self(), sizeof(actual), &actual) && CPU_EQUAL(&actual, &state.affinity) &&
        !pthread_getname_np(pthread_self(), name, sizeof(name)) && std::strcmp(name, "PS4 guest worke") == 0;
    Token nested{};
    void* result{};
    state.valid = host && NativeGuestThreadPriority() == 699 && join(state.token, nullptr) != 0 &&
        create(&nested, nullptr, Child, context, nullptr) == 0 && join(nested, &result) == 0 && result == context;
    state.entered.count_down();
    state.resume.wait();
    return context;
}
}

bool NativeExecutableAddress(std::uintptr_t value) {
    return value == reinterpret_cast<std::uintptr_t>(&Worker) || value == reinterpret_cast<std::uintptr_t>(&Child);
}
void TraceNativeApi(const char*, std::uint64_t, const void*) {}
[[noreturn]] void UnsupportedApi(const char* name, std::uint64_t detail, const void*) {
    std::fprintf(stderr, "%s (%zu)\n", name, static_cast<std::size_t>(detail));
    std::abort();
}

int main() {
    auto init = Import<int(*)(Token*)>("nsYoNRywwNg");
    auto destroy = Import<int(*)(Token*)>("62KCwEMmzcM");
    auto stack = Import<int(*)(Token*, std::size_t)>("UTXzJbWhhTE");
    auto inherit = Import<int(*)(Token*, int)>("eXbUSpEaTsA");
    auto priority = Import<int(*)(Token*, const int*)>("DzES9hQF4f4");
    auto affinity = Import<int(*)(Token*, Token)>("3qxgM4ezETA");
    Run state;
    if (pthread_getaffinity_np(pthread_self(), sizeof(state.affinity), &state.affinity)) return 1;
    Token attr{};
    int selected = 699;
    if (init(&attr) || stack(&attr, 256 * 1024) || inherit(&attr, 0) || priority(&attr, &selected) ||
        !affinity(&attr, 0x40) || affinity(&attr, 2) || !create(&state.token, &attr, nullptr, nullptr, nullptr) ||
        create(&state.token, &attr, Worker, &state, "PS4 guest worker thread")) return 1;
    state.entered.wait();
    const bool retired = destroy(&attr) == 0 && !attr;
    state.resume.count_down();
    void* result{};
    return join(state.token, &result) == 0 && result == &state && state.valid && retired &&
           join(state.token, nullptr) != 0 && NativeGuestThreadPriority() == 700 ? 0 : 1;
}
