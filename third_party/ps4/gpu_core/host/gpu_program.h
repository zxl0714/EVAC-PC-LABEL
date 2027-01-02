#pragma once
#include "shader_recompiler/params.h"
#include <map>
#include <vector>
namespace Ketsui::GpuCore {
struct ProgramStore {
    std::map<u64, std::vector<u32>> programs;
    ProgramStore() = default;
    ProgramStore(const ProgramStore&) = delete;
    ProgramStore& operator=(const ProgramStore&) = delete;
    // The map owns immutable program vectors. Verify live bytes and metadata
    // on every lookup, including remaps, before reusing a content hash.
    struct ReadExtent {
        u32 code_bytes{}, read_bytes{};
        u64 signature{}, type{}, hash{};
        const std::vector<u32>* program{};
    };
    std::map<u64, ReadExtent> read_extents;
    std::vector<u32> read_scratch;
    bool scratch_leased{};
};
class ProgramScope {
    ProgramStore* previous;
public:
    explicit ProgramScope(ProgramStore&);
    ~ProgramScope();
    ProgramScope(const ProgramScope&) = delete;
};
Shader::ShaderParams ReadProgram(VAddr address, std::span<const u32, 16> user_data);
}
