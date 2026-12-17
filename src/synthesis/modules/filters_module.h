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
#include "filter_module.h"

namespace vital {

  class FiltersModule : public SynthModule {
    public:
      enum {
        kFilter1Input,
        kFilter2Input,
        kKeytrack,
        kMidi,
        kReset,
        kFilter3Input,
        kFilter4Input,
        kNumInputs
      };

      FiltersModule();
      virtual ~FiltersModule() { }

      void process(int num_samples) override;
      void init() override;
      Processor* clone() const override { return new FiltersModule(*this); }

      const Value* getFilterOnValue(int index) const { return filters_[index]->getOnValue(); }

      void setOversampleAmount(int oversample) override {
        SynthModule::setOversampleAmount(oversample);
        for (const auto& filter_input : filter_audio_inputs_)
          filter_input->ensureBufferSize(oversample * kMaxBufferSize);
      }

    protected:
      FilterModule* filters_[kNumFilters] {};
      Value* serial_inputs_[kNumFilters][kNumFilters] {};
      std::shared_ptr<Output> filter_audio_inputs_[kNumFilters];

      JUCE_LEAK_DETECTOR(FiltersModule)
  };
} // namespace vital

