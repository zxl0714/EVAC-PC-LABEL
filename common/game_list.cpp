#include "common/catalogue.h"
#include "catalogue_generated.h"
#include <stdexcept>

namespace cave {
std::string_view Name(DataState state) {
  switch (state) {
    case DataState::Missing: return "missing_data";
    case DataState::Incomplete: return "incomplete_data";
    case DataState::Unsupported: return "unsupported_version";
    case DataState::Unverified: return "needs_verification";
    case DataState::Verified: return "verified";
    case DataState::Unknown: return "unknown_layout";
    case DataState::Invalid: return "invalid_path";
    case DataState::Nested: return "nested_data";
    case DataState::RawDisc: return "raw_disc_image";
  }
  return "unknown";
}

std::span<const Game> Catalogue() { return detail::kCatalogue; }
const Game& FindGame(std::string_view id) {
  for (const auto& game : Catalogue()) if (game.id == id) return game;
  throw std::runtime_error("Unknown game ID: " + std::string(id));
}
}
