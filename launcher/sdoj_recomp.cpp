#include "launcher/sdoj_recomp.h"
#include "third_party/rexglue/thirdparty/tomlplusplus/toml.hpp"
#include <cstdlib>
#include <fstream>

namespace cave::launcher {
bool SdojRecompHasInputBackend(const fs::path& directory) {
  if(const auto* backend=std::getenv("REX_INPUT_BACKEND");backend && *backend)return true;
  std::ifstream file(directory/"saidaioujou_recomp_tu1.toml",std::ios::binary);
  if(!file)return false;
  try {
    const auto config=toml::parse(file);
    // REX flattens tables using underscores, so these name the same cvar.
    return config["input_backend"].is_string() || config["input"]["backend"].is_string();
  } catch(const toml::parse_error&) {
    return false;
  }
}
}
