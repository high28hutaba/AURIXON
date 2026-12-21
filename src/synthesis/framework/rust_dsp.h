// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

struct AurixonColorRetuner;
struct AurixonFrequencyShifter;
struct AurixonColorSettings {
  float rate;
  float low;
  float high;
  float fine;
  std::int32_t mask;
};

extern "C" {
  void aurixon_dsp_accumulate_voice(float* destination, const float* source, std::size_t length,
                                  bool first) noexcept;
  void aurixon_dsp_fold_voices(float* buffer, std::size_t length) noexcept;
  void aurixon_dsp_limit(const float* input, float* output, std::size_t frames, std::size_t lanes,
                        float drive, float ceiling, float release, float* gain_state) noexcept;
  AurixonColorRetuner* aurixon_dsp_color_create() noexcept;
  void aurixon_dsp_color_destroy(AurixonColorRetuner* effect) noexcept;
  void aurixon_dsp_color_reset(AurixonColorRetuner* effect) noexcept;
  void aurixon_dsp_color_process(AurixonColorRetuner* effect, const float* input, float* output,
                                 const float* amount, std::size_t frames, std::size_t lanes,
                                 AurixonColorSettings settings) noexcept;
  std::int32_t aurixon_dsp_color_pitch_classes(std::int32_t root, std::int32_t scale, std::int32_t custom) noexcept;
  float aurixon_dsp_color_target_frequency(float frequency, std::int32_t mask, float fine) noexcept;
  void aurixon_dsp_gain_pan(const float* input, float* output, const float* volume, const float* pan,
                            std::size_t frames, std::size_t lanes) noexcept;
  float aurixon_dsp_wave_drive_shape(std::int32_t mode, float input) noexcept;
  void aurixon_dsp_wave_drive(const float* input, float* output, const float* drive, const float* mix,
                              std::size_t frames, std::size_t lanes, std::int32_t mode, float rate, float* dc) noexcept;
  AurixonFrequencyShifter* aurixon_dsp_frequency_shift_create() noexcept;
  void aurixon_dsp_frequency_shift_destroy(AurixonFrequencyShifter* state) noexcept;
  void aurixon_dsp_frequency_shift_reset(AurixonFrequencyShifter* state) noexcept;
  void aurixon_dsp_frequency_shift(AurixonFrequencyShifter* state, const float* input, float* output,
                                    const float* shift, const float* mix, std::size_t frames,
                                    std::size_t lanes, float rate) noexcept;
}
