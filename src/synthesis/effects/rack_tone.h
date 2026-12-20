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

  struct ColorBands {
    static constexpr int kMaximum = 36;
    std::array<float, kMaximum> frequencies {};
    int count = 0;
  };

  inline ColorBands colorBands(int root, int scale, int octave, float sample_rate) {
    constexpr std::array<int, 6> masks = {
      0x001, // Single pitch class
      0xab5, // Major
      0x5ad, // Natural minor
      0x6ad, // Dorian
      0x295, // Major pentatonic
      0xfff, // Chromatic
    };
    ColorBands result;
    const int mask = masks[juce::jlimit(0, int(masks.size()) - 1, scale)];
    const int center = (octave + 1) * 12 + root;
    for (int offset = -12; offset < 24; ++offset) {
      if ((mask & (1 << ((offset + 12) % 12))) == 0)
        continue;
      const float frequency = 440.0f * std::exp2((center + offset - 69) / 12.0f);
      if (frequency >= 12.0f && frequency < sample_rate * 0.45f)
        result.frequencies[result.count++] = frequency;
    }
    return result;
  }

  struct ColorBandCoefficients {
    float b = 0.0f;
    float a1 = 0.0f;
    float a2 = 0.0f;
  };

  inline ColorBandCoefficients colorBandCoefficients(float frequency, float q, float sample_rate) {
    const auto angle = 2.0f * kPi * frequency / sample_rate;
    const auto alpha = std::sin(angle) * (0.5f / q);
    const auto inverse = 1.0f / (1.0f + alpha);
    return { alpha * inverse, -2.0f * std::cos(angle) * inverse, (1.0f - alpha) * inverse };
  }
}
