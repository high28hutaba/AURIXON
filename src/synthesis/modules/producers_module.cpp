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

#include "producers_module.h"

namespace vital {
  ProducersModule::ProducersModule() :
      SynthModule(kNumInputs, kNumOutputs) {
    for (int i = 0; i < kNumOscillators; ++i) {
      std::string number = std::to_string(i + 1);
      oscillators_[i] = new OscillatorModule("osc_" + number);
      addSubmodule(oscillators_[i]);
      addProcessor(oscillators_[i]);
      oscillators_[i]->enable(false);
      oscillator_destinations_[i] = nullptr;
    }

    for (int i = 0; i < kNumSamplers; ++i) {
      samplers_[i] = new SampleModule(i);
      addSubmodule(samplers_[i]);
      addProcessor(samplers_[i]);
      samplers_[i]->enable(false);
    }
    for (int index = 0; index < kNumSoundFonts; ++index) {
      auto* soundfont = new SoundFontModule(index);
      soundfonts_[index] = soundfont;
      addSubmodule(soundfont);
      addProcessor(soundfont);
      soundfont->enable(false);
    }
  }

  void ProducersModule::init() {
    for (int i = 0; i < kNumOscillators; ++i) {
      std::string number = std::to_string(i + 1);
      oscillator_destinations_[i] = createBaseControl("osc_" + number + "_destination");
      modulation_sources_[i] = createBaseControl("osc_" + number + "_mod_source");
      soundfont_sources_[i] = createBaseControl("osc_" + number + "_mod_soundfont");
      extended_modulation_sources_[i] = createBaseControl("osc_" + number + "_mod_source_extra");

      oscillators_[i]->useInput(input(kReset), OscillatorModule::kReset);
      oscillators_[i]->useInput(input(kRetrigger), OscillatorModule::kRetrigger);
      oscillators_[i]->useInput(input(kMidi), OscillatorModule::kMidi);
      oscillators_[i]->useInput(input(kActiveVoices), OscillatorModule::kActiveVoices);
    }

    for (int i = 0; i < kNumSamplers; ++i) {
      sample_destinations_[i] = createBaseControl(sampleControlPrefix(i) + "destination");
      samplers_[i]->useInput(input(kReset), SampleModule::kReset);
      samplers_[i]->useInput(input(kNoteCount), SampleModule::kNoteCount);
      samplers_[i]->useInput(input(kMidi), SampleModule::kMidi);
    }
    createBaseControl("voice_extra_sampler_slots");
    for (int index = 0; index < kNumSoundFonts; ++index) {
      const auto prefix = soundFontControlPrefix(index);
      soundfont_destinations_[index] = createBaseControl(prefix + "destination");
      createBaseControl(prefix + "present");
      auto* soundfont = soundfonts_[index];
      soundfont->useInput(input(kRetrigger), SoundFontModule::kEvent);
      soundfont->useInput(input(kMidi), SoundFontModule::kMidi);
      soundfont->useInput(input(kKey), SoundFontModule::kKey);
      soundfont->useInput(input(kVelocity), SoundFontModule::kVelocity);
      soundfont->useInput(input(kActiveVoices), SoundFontModule::kActiveVoices);
    }

    SynthModule::init();
    for (int i = 0; i < kNumOscillators; ++i) {
      int index1 = getFirstModulationIndex(i);
      int index2 = getSecondModulationIndex(i);
      oscillators_[i]->oscillator()->setFirstOscillatorOutput(oscillators_[index1]->output(OscillatorModule::kRaw));
      oscillators_[i]->oscillator()->setSecondOscillatorOutput(oscillators_[index2]->output(OscillatorModule::kRaw));
      oscillators_[i]->oscillator()->setSampleOutput(samplers_[0]->output(SampleModule::kRaw));
    }
  }

  void ProducersModule::process(int num_samples) {
    SynthModule::process(num_samples);

    for (auto* sampler : samplers_)
      getLocalProcessor(sampler)->process(num_samples);
    for (auto* soundfont : soundfonts_)
      getLocalProcessor(soundfont)->process(num_samples);

    SynthOscillator::DistortionType distortion_types[kNumOscillators];
    bool processed[kNumOscillators];
    int first_sources[kNumOscillators];
    for (int i = 0; i < kNumOscillators; ++i) {
      distortion_types[i] = oscillators_[i]->getDistortionType();
      const int source = modulation_sources_[i]->value();
      first_sources[i] = source >= 0 && source < kNumOscillators && source != i ?
                         source : getFirstModulationIndex(i);
      oscillators_[i]->oscillator()->setFirstOscillatorOutput(
          oscillators_[first_sources[i]]->output(OscillatorModule::kRaw));
      const int extended = extended_modulation_sources_[i]->value();
      const int sampler = extended > 0 && extended <= kNumSamplers ? extended - 1 :
                          source >= kNumOscillators ? source - kNumOscillators : 0;
      const int soundfont = extended > kNumSamplers ? extended - kNumSamplers - 1 :
                            soundfont_sources_[i]->value() ? 0 : -1;
      auto* modulation = soundfont >= 0 ? soundfonts_[soundfont]->output(SoundFontModule::kRaw)
                                        : samplers_[sampler]->output(SampleModule::kRaw);
      oscillators_[i]->oscillator()->setSampleOutput(modulation);
      processed[i] = false;
    }
   
    int num_processed = 0;
    int index = 0;
    for (int i = 0; i < kNumOscillators * kNumOscillators && num_processed < kNumOscillators; ++i) {
      OscillatorModule* module = oscillators_[index];
      int first_source = first_sources[index];
      int second_source = getSecondModulationIndex(index);
      if ((!SynthOscillator::isFirstModulation(distortion_types[index]) || processed[first_source]) &&
          (!SynthOscillator::isSecondModulation(distortion_types[index]) || processed[second_source]) &&
          !processed[index]) {
        num_processed++;
        processed[index] = true;
        getLocalProcessor(module)->process(num_samples);
      }
      index = (index + 1) % kNumOscillators;
    }

    constexpr int filter_outputs[kNumFilters] = { kToFilter1, kToFilter2, kToFilter3, kToFilter4 };
    for (int i = 0; i < kNumOutputs; ++i)
      utils::zeroBuffer(output(i)->buffer, num_samples);

    auto route = [&](const poly_float* source, int destination) {
      bool filtered = false;
      for (int index = 0; index < kNumFilters; ++index) {
        if (!constants::routesToVoiceFilter(destination, index))
          continue;
        auto* buffer = output(filter_outputs[index])->buffer;
        utils::addBuffers(buffer, buffer, source, num_samples);
        filtered |= filter_on_[index] == nullptr || filter_on_[index]->value() != 0.0f;
      }
      if (destination == constants::kDirectOut) {
        auto* buffer = output(kDirectOut)->buffer;
        utils::addBuffers(buffer, buffer, source, num_samples);
      }
      else if (!filtered &&
               (destination < constants::kNumSourceDestinations || destination >= constants::kFilter3Destination)) {
        auto* buffer = output(kRawOut)->buffer;
        utils::addBuffers(buffer, buffer, source, num_samples);
      }
    };

    for (int i = 0; i < kNumOscillators; ++i) {
      if (oscillators_[i]->isOn())
        route(oscillators_[i]->output(OscillatorModule::kLevelled)->buffer, oscillator_destinations_[i]->value());
    }
    for (int i = 0; i < kNumSamplers; ++i) {
      if (samplers_[i]->isOn())
        route(samplers_[i]->output(SampleModule::kLevelled)->buffer, sample_destinations_[i]->value());
    }
    for (int index = 0; index < kNumSoundFonts; ++index) {
      if (soundfonts_[index]->isOn())
        route(soundfonts_[index]->output(SoundFontModule::kLevelled)->buffer, soundfont_destinations_[index]->value());
    }
  }
} // namespace vital
