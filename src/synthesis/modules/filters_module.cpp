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

#include "filters_module.h"
#include "filter_module.h"

namespace vital {

  FiltersModule::FiltersModule() : SynthModule(kNumInputs, 1) {
    for (auto& filter_input : filter_audio_inputs_)
      filter_input = std::make_shared<Output>();
  }

  void FiltersModule::init() {
    for (int destination = 0; destination < kNumFilters; ++destination) {
      auto* filter = new FilterModule("filter_" + std::to_string(destination + 1));
      filters_[destination] = filter;
      addSubmodule(filter);
      addProcessor(filter);
      filter->plug(filter_audio_inputs_[destination].get(), FilterModule::kAudio);
      filter->useInput(input(kReset), FilterModule::kReset);
      filter->useInput(input(kKeytrack), FilterModule::kKeytrack);
      filter->useInput(input(kMidi), FilterModule::kMidi);

      for (int source = 0; source < kNumFilters; ++source) {
        if (source != destination)
          serial_inputs_[destination][source] = createBaseControl(voiceFilterInputControl(destination, source));
      }
    }
    SynthModule::init();
  }

  void FiltersModule::process(int num_samples) {
    constexpr int direct_inputs[] = { kFilter1Input, kFilter2Input, kFilter3Input, kFilter4Input };
    VoiceFilterRouting routing;
    bool active[kNumFilters];
    for (int destination = 0; destination < kNumFilters; ++destination) {
      active[destination] = filters_[destination]->getOnValue()->value() > 0.5f;
      if (!active[destination])
        continue;

      for (int source = 0; source < kNumFilters; ++source) {
        const auto* route = serial_inputs_[destination][source];
        if (route && route->value() > 0.5f)
          routing.connect(destination, source);
      }
    }

    unsigned int processed = 0;
    unsigned int used_as_input = 0;
    for (int pass = 0; pass < kNumFilters && processed != (1u << kNumFilters) - 1; ++pass) {
      for (int index = 0; index < kNumFilters; ++index) {
        const unsigned int direct_bit = 1u << index;
        const unsigned int dependencies = routing.inputs[index];
        if ((processed & direct_bit) || (dependencies & ~processed))
          continue;

        const auto* direct = input(direct_inputs[index])->source;
        auto* audio = filter_audio_inputs_[index].get();
        audio->buffer = direct->buffer;
        if (dependencies) {
          audio->buffer = audio->owned_buffer.get();
          utils::copyBuffer(audio->buffer, direct->buffer, num_samples);
          for (int source = 0; source < kNumFilters; ++source) {
            if (dependencies & (1u << source))
              utils::addBuffers(audio->buffer, audio->buffer, filters_[source]->output()->buffer, num_samples);
          }
        }

        getLocalProcessor(filters_[index])->process(num_samples);
        processed |= direct_bit;
        used_as_input |= dependencies;
      }
    }

    auto* out = output()->buffer;
    utils::zeroBuffer(out, num_samples);
    for (int index = 0; index < kNumFilters; ++index) {
      if (active[index] && !(used_as_input & (1u << index)))
        utils::addBuffers(out, out, filters_[index]->output()->buffer, num_samples);
    }
  }
} // namespace vital
