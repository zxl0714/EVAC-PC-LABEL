#pragma once
#include "common/verification_cache.h"

namespace cave::verification {
using Digests = std::map<std::string,std::string>;
std::string DigestText(std::string_view bytes);
Digests Load(const fs::path& file);
// Caller holds the commit lock across the merge and atomic replacement.
std::string Merge(const fs::path& file,const Digests& pending);
}
