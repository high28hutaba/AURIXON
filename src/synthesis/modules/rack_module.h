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

#pragma once

#include "synth_constants.h"
#include "synth_module.h"

#include <atomic>

namespace vital {

  // AURIXON effect rack. Eight serial slots, each running one of four
  // self-contained effects. Slots stack, so the same effect can be applied
  // any number of times in any order.
  //
  // Slot types:
  //   kOff         silent passthrough
  //   kRingMod     a = frequency, b = mix, c = shape, d = stereo offset
  //   kFreqShift   a = shift,     b = mix, c = spread, d = tone
  //   kStereoImage a = width,     b = bass mono, c = mix, d = rotation
  //   kWaveshaper  a = drive,     b = bend, c = fold, d = mix
  class RackModule : public SynthModule {
    public:
      static constexpr int kNumSlots = kNumRackSlots;
      static constexpr int kNumTypes = kNumRackTypes;
      static constexpr int kHilbertTaps = 31;

      enum {
        kAudio,
        kNumInputs
      };

      enum SlotType {
        kOff,
        kRingMod,
        kFreqShift,
        kStereoImage,
        kWaveshaper
      };

      RackModule();
      virtual ~RackModule() { }

      void init() override;
      void process(int num_samples) override;
      void processWithInput(const poly_float* audio_in, int num_samples) override;
      void hardReset() override;
      void setOversampleAmount(int oversampling) override;

      // RackModule holds atomics and DSP state, so a copy is not meaningful.
      // The rack is a single instance in the effect path and is never cloned.
      virtual Processor* clone() const override { return new RackModule(); }

      // Peak level of the slot's output for the last processed block. Read by
      // the editor's rack meters; the audio thread only ever stores.
      float getSlotLevel(int slot) const {
        return slot_level_[slot].load(std::memory_order_relaxed);
      }

    protected:
      void processSlot(int slot, int type, poly_float* audio, int num_samples);
      void processRingMod(int slot, poly_float* audio, int num_samples,
                          mono_float a, mono_float b, mono_float c, mono_float d);
      void processFreqShift(int slot, poly_float* audio, int num_samples,
                            mono_float a, mono_float b, mono_float c, mono_float d);
      void processStereoImage(int slot, poly_float* audio, int num_samples,
                              mono_float a, mono_float b, mono_float c, mono_float d);
      void processWaveshaper(int slot, poly_float* audio, int num_samples,
                             mono_float a, mono_float b, mono_float c, mono_float d);

      Output* on_[kNumSlots];
      Output* type_[kNumSlots];
      Output* a_[kNumSlots];
      Output* b_[kNumSlots];
      Output* c_[kNumSlots];
      Output* d_[kNumSlots];

      // Smoothed knob values. A raw parameter jump clicks on ring mod and the
      // wave shaper, so each block walks a quarter of the way to the target.
      static constexpr int kNumSmoothingParams = 4;
      mono_float smoothed_[kNumSlots][kNumSmoothingParams];
      mono_float smoothParameter(int slot, int index, Output* control);

      // Per slot state. The effect chain runs in compact stereo, so every
      // poly_float lane is an independent sample.
      poly_float phase_[kNumSlots];
      poly_float lowpass_[kNumSlots];
      poly_float tone_state_[kNumSlots];
      poly_float dc_x_[kNumSlots];
      poly_float dc_y_[kNumSlots];
      poly_float hilbert_[kNumSlots][kHilbertTaps];
      int hilbert_write_[kNumSlots];
      int last_type_[kNumSlots];

      std::atomic<float> slot_level_[kNumSlots];

      mono_float hilbert_coefficients_[kHilbertTaps];

      JUCE_LEAK_DETECTOR(RackModule)
  };
} // namespace vital
