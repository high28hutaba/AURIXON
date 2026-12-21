// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>

extern "C" {
  void aurixon_dsp_accumulate_voice(float* destination, const float* source, std::size_t length,
                                  bool first) noexcept;
  void aurixon_dsp_fold_voices(float* buffer, std::size_t length) noexcept;
  void aurixon_dsp_limit(const float* input, float* output, std::size_t frames, std::size_t lanes,
                        float drive, float ceiling, float release, float* gain_state) noexcept;
}
