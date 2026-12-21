// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

struct AurixonColorPartial {
  float source_phase[2] { 1.0f }, target_phase[2] { 1.0f };
  float source_step[2] { 1.0f }, target_step[2] { 1.0f };
  float i1[8] {}, q1[8] {}, i2[8] {}, q2[8] {};
  float coefficient = 0.0f;
  float level = 0.0f;
  float goal = 0.0f;
  float frequency = 0.0f;
  std::uint8_t active = 0, assigned = 0;
};

static_assert(offsetof(AurixonColorPartial, i1) == 32 &&
              offsetof(AurixonColorPartial, coefficient) == 160 &&
              offsetof(AurixonColorPartial, active) == 176 &&
              sizeof(AurixonColorPartial) == 180, "Rust COLOR state layout");

extern "C" {
  void aurixon_dsp_accumulate_voice(float* destination, const float* source, std::size_t length,
                                  bool first) noexcept;
  void aurixon_dsp_fold_voices(float* buffer, std::size_t length) noexcept;
  void aurixon_dsp_limit(const float* input, float* output, std::size_t frames, std::size_t lanes,
                        float drive, float ceiling, float release, float* gain_state) noexcept;
  void aurixon_dsp_render_color(const float* input, float* output, const float* amount,
                                std::size_t frames, std::size_t lanes, AurixonColorPartial* partials,
                                std::size_t partial_count, float fade) noexcept;
}
