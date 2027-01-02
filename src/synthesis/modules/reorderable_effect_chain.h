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

#include "synth_module.h"

#include "synth_constants.h"

namespace vital {

  class StereoMemory;
  class SpatialBuffers;

  // Holds every effect instance the rack can use. The chain itself is an ordered
  // list of slots stored in the effect_slot_N controls; a slot holds one instance
  // of one effect type, and each instance has its own parameter set, so any
  // number of copies of the same effect can run side by side.
  class ReorderableEffectChain : public SynthModule {
    public:
      enum {
        kAudio,
        kOrder,
        kNumInputs
      };

      ReorderableEffectChain(const Output* beats_per_second, const Output* keytrack);

      void prepareSpatialBuffers();
      virtual void process(int num_samples) override;
      virtual void hardReset() override;
      virtual void processWithInput(const poly_float* audio_in, int num_samples) override;
      virtual Processor* clone() const override { return new ReorderableEffectChain(*this); }

      virtual void correctToTime(double seconds) override;

      SynthModule* getEffect(constants::Effect effect, int instance = 0) {
        return effects_[constants::effectSlotId(effect, instance) - 1];
      }
      const StereoMemory* getEqualizerMemory(int instance = 0) {
        return equalizer_memory_[instance];
      }

      static std::string effectName(int index);
      static std::string effectOnControl(int index, int instance);

    protected:
      SynthModule* createEffectModule(int index, int instance);

      const StereoMemory* equalizer_memory_[constants::kMaxEffectInstances];
      const Output* beats_per_second_;
      const Output* keytrack_;
      SynthModule* effects_[constants::kMaxEffectSlots];
      Value* effects_on_[constants::kMaxEffectSlots];
      Value* chain_slots_[constants::kMaxEffectSlots];
      Value* chain_mix_;
      Value* chain_bypass_;
      std::shared_ptr<SpatialBuffers> spatial_buffers_;
      double transport_seconds_ = 0.0;

      JUCE_LEAK_DETECTOR(ReorderableEffectChain)
  };
} // namespace vital
