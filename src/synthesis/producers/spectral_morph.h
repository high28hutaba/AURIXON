/* Copyright 2013-2019 Matt Tytel
 *
 * vital is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * vital is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with vital.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "synth_constants.h"
#include "fourier_transform.h"
#include "futils.h"
#include "rust_dsp.h"
#include "wavetable.h"

namespace vital {
  static constexpr mono_float kMaxFormantShift = 1.0f;
  static constexpr mono_float kMaxEvenOddFormantShift = 2.0f;
  static constexpr mono_float kMaxHarmonicScale = 4.0f;
  static constexpr mono_float kMaxInharmonicScale = 12.0f;
  static constexpr int kRandomAmplitudeStages = 16;
  static constexpr mono_float kPhaseDisperseScale = 0.05f;
  static constexpr mono_float kSkewScale = 16.0f;

  static void renderSpectralMorph(const Wavetable::WavetableData* data, int frame, poly_float* dest,
                                  FourierTransform* transform, float amount, int last_harmonic,
                                  const poly_float* random, int shape) {
    constexpr auto kWidth = poly_float::kSize;
    static_assert(kWidth == 4 || kWidth == 8, "Packed spectral lanes required");
    static_assert(Wavetable::kWaveformSize == 2048 && kNumOscillatorWaveFrames == 257, "Rust spectral layout");
    constexpr auto kWaveformFloats = 2 * Wavetable::kWaveformSize + kWidth * (kWidth - 1);
    auto* spectrum = reinterpret_cast<mono_float*>(dest + 1);
    const AurixonSpectralJob job {
      reinterpret_cast<const float*>(data->frequency_amplitudes.get()),
      reinterpret_cast<const float*>(data->normalized_frequencies.get()),
      reinterpret_cast<const float*>(data->phases.get()), reinterpret_cast<const float*>(random),
      size_t(data->num_frames), kWidth * Wavetable::kPolyFrequencySize, size_t(frame), kWidth,
      size_t(last_harmonic), shape, amount,
    };
    aurixon_osc_spectral_bins(&job, spectrum, kWaveformFloats);
    transform->transformRealInverse(spectrum);

    auto* buffer = reinterpret_cast<mono_float*>(dest);
    for (size_t i = 0; i < kWidth; ++i) {
      buffer[i] = buffer[i + Wavetable::kWaveformSize];
      buffer[i + Wavetable::kWaveformSize + kWidth] = buffer[i + kWidth];
    }

#if DEBUG
    for (size_t i = 0; i < Wavetable::kWaveformSize + 2 * kWidth; ++i)
      VITAL_ASSERT(utils::isFinite(buffer[i]));
#endif
  }

  template<int Shape>
  static void rustSpectralMorph(const Wavetable::WavetableData* data, int frame, poly_float* dest,
                                FourierTransform* transform, float amount, int last_harmonic,
                                const poly_float* random) {
    renderSpectralMorph(data, frame, dest, transform, amount, last_harmonic, random, Shape);
  }
} // namespace vital
