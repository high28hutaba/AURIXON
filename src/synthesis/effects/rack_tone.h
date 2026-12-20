#pragma once

#include "futils.h"
#include <array>

namespace vital {
  inline poly_float waveDriveShape(int mode, poly_float input) {
    const auto magnitude = poly_float::abs(input);
    switch (mode) {
      case 1: return input / (poly_float(1.0f) + magnitude);
      case 2: return futils::tanh(magnitude);
      case 3: return utils::clamp(input, -1.0f, 1.0f);
      case 4: {
        const auto phase = input * 0.25f + 0.25f;
        return poly_float(1.0f) - poly_float::abs(phase - utils::floor(phase) - 0.5f) * 4.0f;
      }
      case 5: {
        const auto gate = utils::clamp((magnitude - 0.14f) * 7.0f, 0.0f, 1.0f);
        return gate * utils::clamp(input * 8.0f, -1.0f, 1.0f);
      }
      case 6: {
        const auto phase = input * 0.36f;
        auto folded = futils::sin(phase - utils::floor(phase + 0.5f));
        return utils::clamp(folded * 2.5f + input * 0.1f, -1.0f, 1.0f);
      }
      default: {
        constexpr float bias = 0.36f;
        return futils::tanh(input + bias) - futils::tanh(poly_float(bias));
      }
    }
  }

  constexpr int kColorCustomScale = 17;

  inline int colorPitchClasses(int root, int scale, int custom) {
    constexpr std::array<int, kColorCustomScale> masks {{
      0xab5, 0x5ad, 0x9ad, 0x295, 0x4a9, 0x5ab, 0x555, 0x081, 0x001,
      0x2b5, 0x4ad, 0xaad, 0x4e9, 0x091, 0x089, 0x6ad, 0xfff
    }};
    constexpr int all = 0xfff;
    if (scale == kColorCustomScale)
      return (custom & all) ? custom & all : all;
    const int mask = masks[juce::jlimit(0, int(masks.size()) - 1, scale)];
    root = juce::jlimit(0, 11, root);
    return ((mask << root) | (mask >> (12 - root))) & all;
  }

  inline float colorTargetFrequency(float frequency, int mask, float fine_cents) {
    const float note = 69.0f + 12.0f * std::log2(frequency / 440.0f) - fine_cents * 0.01f;
    int below = int(std::floor(note));
    int above = below + 1;
    auto selected = [mask](int key) { return (mask & (1 << ((key % 12 + 12) % 12))) != 0; };
    while (!selected(below))
      --below;
    while (!selected(above))
      ++above;
    const int nearest = note - below <= above - note ? below : above;
    return 440.0f * std::exp2((nearest - 69.0f + fine_cents * 0.01f) / 12.0f);
  }
}
