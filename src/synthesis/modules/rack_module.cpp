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

#include "rack_module.h"

#include <algorithm>
#include <cmath>

namespace vital {

  namespace {
    mono_float floorValue(mono_float value) { return floorf(value); }
    mono_float cosValue(mono_float value) { return cosf(value); }

    force_inline poly_float absolute(poly_float value) {
      poly_mask positive = poly_float::greaterThanOrEqual(value, 0.0f);
      return utils::maskLoad(value, -value, positive);
    }

    force_inline poly_float wrapUnit(poly_float phase) {
      return phase - utils::map<floorValue>(phase);
    }

    force_inline poly_float softClip(poly_float value) {
      return value / (poly_float(1.0f) + absolute(value));
    }

    // Two-pole style one pole coefficient for a given cutoff.
    force_inline mono_float onePoleCoefficient(mono_float cutoff, mono_float sample_rate) {
      mono_float clamped = utils::clamp(cutoff, 1.0f, sample_rate * 0.49f);
      return 1.0f - expf(-2.0f * kPi * clamped / sample_rate);
    }
  } // namespace

  RackModule::RackModule() : SynthModule(kNumInputs, 1) {
    for (int i = 0; i < kNumSlots; ++i) {
      on_[i] = nullptr;
      type_[i] = nullptr;
      a_[i] = nullptr;
      b_[i] = nullptr;
      c_[i] = nullptr;
      d_[i] = nullptr;

      phase_[i] = 0.0f;
      lowpass_[i] = 0.0f;
      tone_state_[i] = 0.0f;
      dc_x_[i] = 0.0f;
      dc_y_[i] = 0.0f;
      hilbert_write_[i] = 0;
      last_type_[i] = kOff;
      slot_level_[i].store(0.0f, std::memory_order_relaxed);
      for (int p = 0; p < kNumSmoothingParams; ++p)
        smoothed_[i][p] = 0.5f;

      for (int k = 0; k < kHilbertTaps; ++k)
        hilbert_[i][k] = 0.0f;
    }

    // Windowed Hilbert transformer. h[n] = 2 / (pi * (n - center)) for odd
    // offsets, zero for even. Blackman window keeps the passband ripple down.
    constexpr int center = (kHilbertTaps - 1) / 2;
    for (int n = 0; n < kHilbertTaps; ++n) {
      int offset = n - center;
      mono_float value = 0.0f;
      if (offset != 0 && (offset & 1))
        value = 2.0f / (kPi * offset);

      mono_float window = 0.42f - 0.5f * cosf(2.0f * kPi * n / (kHilbertTaps - 1)) +
                          0.08f * cosf(4.0f * kPi * n / (kHilbertTaps - 1));
      hilbert_coefficients_[n] = value * window;
    }

    // Normalise to unity passband gain. Summing the taps instead would scale the
    // quadrature down to about 0.39 and leave the shifter sounding like a bypass.
    mono_float peak = 0.0f;
    static constexpr int kProbeCount = 96;
    for (int probe = 0; probe < kProbeCount; ++probe) {
      mono_float omega = kPi * (0.05f + 0.9f * probe / (kProbeCount - 1.0f));
      mono_float real = 0.0f;
      mono_float imaginary = 0.0f;
      for (int n = 0; n < kHilbertTaps; ++n) {
        real += hilbert_coefficients_[n] * cosf(omega * n);
        imaginary -= hilbert_coefficients_[n] * sinf(omega * n);
      }
      peak = std::max(peak, sqrtf(real * real + imaginary * imaginary));
    }

    if (peak > 0.0001f) {
      for (int n = 0; n < kHilbertTaps; ++n)
        hilbert_coefficients_[n] /= peak;
    }
  }

  void RackModule::init() {
    for (int i = 0; i < kNumSlots; ++i) {
      std::string slot = std::to_string(i + 1);
      on_[i] = createMonoModControl("rack_" + slot + "_on");
      type_[i] = createMonoModControl("rack_" + slot + "_type");
      a_[i] = createMonoModControl("rack_" + slot + "_a");
      b_[i] = createMonoModControl("rack_" + slot + "_b");
      c_[i] = createMonoModControl("rack_" + slot + "_c");
      d_[i] = createMonoModControl("rack_" + slot + "_d");
    }

    SynthModule::init();
  }

  void RackModule::setOversampleAmount(int oversampling) {
    SynthModule::setOversampleAmount(oversampling);
  }

  void RackModule::process(int num_samples) {
    const poly_float* audio_in = input(kAudio)->source->buffer;
    processWithInput(audio_in, num_samples);
  }

  void RackModule::processWithInput(const poly_float* audio_in, int num_samples) {
    poly_float* audio_out = output()->buffer;
    utils::copyBuffer(audio_out, audio_in, num_samples);

    for (int i = 0; i < kNumSlots; ++i) {
      int type = static_cast<int>(std::round(type_[i]->buffer[0][0]));
      bool enabled = on_[i]->buffer[0][0] >= 0.5f;
      if (!enabled || type == kOff) {
        last_type_[i] = kOff;
        slot_level_[i].store(0.0f, std::memory_order_relaxed);
        continue;
      }

      if (type != last_type_[i]) {
        phase_[i] = 0.0f;
        lowpass_[i] = 0.0f;
        tone_state_[i] = 0.0f;
        hilbert_write_[i] = 0;
        for (int k = 0; k < kHilbertTaps; ++k)
          hilbert_[i][k] = 0.0f;
        last_type_[i] = type;
        // Snap the smoothed knobs so the new effect does not sweep in from the
        // last effect's values.
        smoothed_[i][0] = utils::clamp(a_[i]->buffer[0][0], 0.0f, 1.0f);
        smoothed_[i][1] = utils::clamp(b_[i]->buffer[0][0], 0.0f, 1.0f);
        smoothed_[i][2] = utils::clamp(c_[i]->buffer[0][0], 0.0f, 1.0f);
        smoothed_[i][3] = utils::clamp(d_[i]->buffer[0][0], 0.0f, 1.0f);
      }

      processSlot(i, type, audio_out, num_samples);

      float peak = 0.0f;
      for (int s = 0; s < num_samples; s += 2) {
        for (int v = 0; v < poly_float::kSize; ++v)
          peak = std::max(peak, fabsf(audio_out[s][v]));
      }
      slot_level_[i].store(peak, std::memory_order_relaxed);
    }
  }

  mono_float RackModule::smoothParameter(int slot, int index, Output* control) {
    static constexpr mono_float kBlockSmoothing = 0.25f;

    mono_float target = utils::clamp(control->buffer[0][0], 0.0f, 1.0f);
    mono_float& state = smoothed_[slot][index];
    state += (target - state) * kBlockSmoothing;
    return state;
  }

  void RackModule::processSlot(int slot, int type, poly_float* audio, int num_samples) {
    mono_float a = smoothParameter(slot, 0, a_[slot]);
    mono_float b = smoothParameter(slot, 1, b_[slot]);
    mono_float c = smoothParameter(slot, 2, c_[slot]);
    mono_float d = smoothParameter(slot, 3, d_[slot]);

    switch (type) {
      case kRingMod:
        processRingMod(slot, audio, num_samples, a, b, c, d);
        break;
      case kFreqShift:
        processFreqShift(slot, audio, num_samples, a, b, c, d);
        break;
      case kStereoImage:
        processStereoImage(slot, audio, num_samples, a, b, c, d);
        break;
      case kWaveshaper:
        processWaveshaper(slot, audio, num_samples, a, b, c, d);
        break;
      default:
        break;
    }
  }

  void RackModule::processRingMod(int slot, poly_float* audio, int num_samples,
                                  mono_float a, mono_float b, mono_float c, mono_float d) {
    mono_float sample_rate = getSampleRate();
    mono_float frequency = 0.1f * powf(80000.0f, a);
    mono_float increment = frequency / sample_rate;
    mono_float stereo_offset = d * 0.5f;

    poly_float increment_poly(increment, increment + stereo_offset,
                              increment, increment + stereo_offset);
    poly_float phase = phase_[slot];

    for (int i = 0; i < num_samples; ++i) {
      phase = wrapUnit(phase + increment_poly);
      poly_float carrier = utils::sin(phase * (2.0f * kPi));

      // Shape blends the sine carrier into a square wave.
      poly_mask positive = poly_float::greaterThanOrEqual(carrier, 0.0f);
      poly_float square = utils::maskLoad(poly_float(-1.0f), poly_float(1.0f), positive);
      poly_float shaped = carrier + (square - carrier) * c;

      poly_float dry = audio[i];
      poly_float wet = dry * shaped;
      audio[i] = dry + (wet - dry) * b;
    }

    phase_[slot] = phase;
  }

  void RackModule::processFreqShift(int slot, poly_float* audio, int num_samples,
                                    mono_float a, mono_float b, mono_float c, mono_float d) {
    mono_float sample_rate = getSampleRate();
    // Bipolar shift with no dead centre: half way up is 1200 Hz, not silence.
    mono_float shift = a * 4000.0f - 800.0f;
    mono_float spread = c * 500.0f;

    poly_float increment(shift / sample_rate, (shift + spread) / sample_rate,
                         shift / sample_rate, (shift + spread) / sample_rate);
    poly_float phase = phase_[slot];
    mono_float tone = onePoleCoefficient(200.0f * powf(100.0f, d), sample_rate);
    poly_float tone_state = tone_state_[slot];
    int write = hilbert_write_[slot];

    constexpr int center = (kHilbertTaps - 1) / 2;

    for (int i = 0; i < num_samples; ++i) {
      poly_float input = audio[i];
      hilbert_[slot][write] = input;

      // Quadrature component from the Hilbert FIR.
      poly_float quadrature = 0.0f;
      int index = write;
      for (int k = 0; k < kHilbertTaps; ++k) {
        quadrature += hilbert_[slot][index] * hilbert_coefficients_[k];
        index -= 1;
        if (index < 0)
          index += kHilbertTaps;
      }

      // In phase component, delayed to match the FIR group delay.
      int delay_index = write - center;
      if (delay_index < 0)
        delay_index += kHilbertTaps;
      poly_float in_phase = hilbert_[slot][delay_index];

      write += 1;
      if (write >= kHilbertTaps)
        write = 0;

      phase = wrapUnit(phase + increment);
      poly_float cosine = utils::map<cosValue>(phase * (2.0f * kPi));
      poly_float sine = utils::sin(phase * (2.0f * kPi));

      poly_float wet = in_phase * cosine - quadrature * sine;
      tone_state += (wet - tone_state) * tone;
      wet = tone_state;

      audio[i] = input + (wet - input) * b;
    }

    phase_[slot] = phase;
    tone_state_[slot] = tone_state;
    hilbert_write_[slot] = write;
  }

  void RackModule::processStereoImage(int slot, poly_float* audio, int num_samples,
                                      mono_float a, mono_float b, mono_float c, mono_float d) {
    mono_float sample_rate = getSampleRate();
    mono_float width = a * 2.0f;
    mono_float bass_coefficient = onePoleCoefficient(20.0f * powf(40.0f, b), sample_rate);
    // Rotation is bipolar around the centre so the default setting is neutral.
    mono_float angle = (d - 0.5f) * kPi * 0.5f;
    mono_float cosine = cosf(angle);
    mono_float sine = sinf(angle);

    poly_float lowpass = lowpass_[slot];

    for (int i = 0; i < num_samples; ++i) {
      poly_float input = audio[i];
      poly_float swapped = utils::swapStereo(input);
      poly_float mid = (input + swapped) * 0.5f;
      poly_float side = (input - swapped) * 0.5f;

      // Mono the low end by stripping the low frequency side content.
      lowpass += (side - lowpass) * bass_coefficient;
      poly_float mono_side = side - lowpass * b;
      mono_side *= width;

      poly_float rotated_mid = mid * cosine - mono_side * sine;
      poly_float rotated_side = mid * sine + mono_side * cosine;
      poly_float wet = rotated_mid + rotated_side;

      audio[i] = input + (wet - input) * c;
    }

    lowpass_[slot] = lowpass;
  }

  void RackModule::processWaveshaper(int slot, poly_float* audio, int num_samples,
                                     mono_float a, mono_float b, mono_float c, mono_float d) {
    poly_float drive = utils::dbToMagnitude(a * 36.0f);
    poly_float bend = b * 0.5f;
    poly_float fold_scale = 0.5f + c * 6.0f;
    poly_float compensation = 1.0f / (1.0f + a * 0.5f);
    poly_float dc_x = dc_x_[slot];
    poly_float dc_y = dc_y_[slot];

    for (int i = 0; i < num_samples; ++i) {
      poly_float input = audio[i];
      poly_float driven = input * drive;

      // Asymmetric cubic adds even harmonics; the user bends the curve here.
      poly_float bent = driven + bend * driven * driven;
      poly_float soft = softClip(bent);
      poly_float folded = utils::sin(bent * fold_scale);
      poly_float wet = (soft + (folded - soft) * c) * compensation;

      // The squared term is unipolar, so block the DC it injects.
      poly_float blocked = wet - dc_x + dc_y * 0.995f;
      dc_x = wet;
      dc_y = blocked;

      audio[i] = input + (blocked - input) * d;
    }

    dc_x_[slot] = dc_x;
    dc_y_[slot] = dc_y;
  }

  void RackModule::hardReset() {
    for (int i = 0; i < kNumSlots; ++i) {
      phase_[i] = 0.0f;
      lowpass_[i] = 0.0f;
      tone_state_[i] = 0.0f;
      dc_x_[i] = 0.0f;
      dc_y_[i] = 0.0f;
      hilbert_write_[i] = 0;
      for (int k = 0; k < kHilbertTaps; ++k)
        hilbert_[i][k] = 0.0f;
      for (int p = 0; p < kNumSmoothingParams; ++p)
        smoothed_[i][p] = 0.5f;
    }
  }
} // namespace vital
