#pragma once
#include "synth_base.h"
#include <atomic>

namespace preset_randomizer {
  enum { kNumSections = 7 };
  struct Options {
    std::string style;
    std::vector<int> drums, scales;
    float bright, motion, dirt, space, complexity, variation;
    std::array<bool,kNumSections> locked {};
  };
  std::vector<std::string> styles();
  std::vector<std::string> drumsList();
  std::vector<std::pair<std::string, int>> scales();
  std::array<float,5> defaults(const std::string& style);
  json roll(const json& current, const Options& options, bool vary, uint32_t& seed,
            const std::atomic<bool>& cancelled, std::string& reason);
}
