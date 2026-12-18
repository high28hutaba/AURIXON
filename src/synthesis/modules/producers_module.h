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
#include "oscillator_module.h"
#include "sample_module.h"
#include "soundfont_module.h"

namespace vital {
  class ProducersModule : public SynthModule {
    public:
      enum {
        kReset,
        kRetrigger,
        kMidi,
        kActiveVoices,
        kNoteCount,
        kKey,
        kVelocity,
        kNumInputs
      };

      enum {
        kToFilter1,
        kToFilter2,
        kRawOut,
        kDirectOut,
        kToFilter3,
        kToFilter4,
        kNumOutputs
      };

      static force_inline int getFirstModulationIndex(int index) {
        return index == 0 ? 1 : 0;
      }

      static force_inline int getSecondModulationIndex(int index) {
        return index == 1 ? 2 : (getFirstModulationIndex(index) + 1);
      }

      ProducersModule();
      virtual ~ProducersModule() { }

      void process(int num_samples) override;
      void init() override;
      virtual Processor* clone() const override { return new ProducersModule(*this); }

      Wavetable* getWavetable(int index) {
        return oscillators_[index]->getWavetable();
      }

      Sample* getSample(int index = 0) { return samplers_[index]->getSample(); }
      SoundFontModule* getSoundFont(int index) { return soundfonts_[index]; }
      Output* samplePhaseOutput(int index = 0) { return samplers_[index]->getPhaseOutput(); }
      void setFilterOn(int index, const Value* on) { filter_on_[index] = on; }

    protected:
      OscillatorModule* oscillators_[kNumOscillators];
      Value* oscillator_destinations_[kNumOscillators];
      Value* modulation_sources_[kNumOscillators] {};
      Value* soundfont_sources_[kNumOscillators] {};
      Value* sample_destinations_[kNumSamplers] {};
      SampleModule* samplers_[kNumSamplers] {};
      SoundFontModule* soundfonts_[kNumSoundFonts] {};
      Value* soundfont_destinations_[kNumSoundFonts] {};
      Value* extended_modulation_sources_[kNumOscillators] {};
      const Value* filter_on_[kNumFilters] {};

      JUCE_LEAK_DETECTOR(ProducersModule)
  };
} // namespace vital

