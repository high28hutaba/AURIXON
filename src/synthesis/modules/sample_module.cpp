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

#include "sample_module.h"

#include "synth_constants.h"
#include "value_switch.h"

namespace vital {

  SampleModule::SampleModule(int index) : SynthModule(kNumInputs, kNumOutputs), prefix_(sampleControlPrefix(index)), on_(nullptr) {
    sampler_ = new SampleSource();
    was_on_ = std::make_shared<bool>(true);
  }

  void SampleModule::init() {
    on_ = createBaseControl(prefix_ + "on");
    Value* random_phase = createBaseControl(prefix_ + "random_phase");
    Value* loop = createBaseControl(prefix_ + "loop");
    Value* bounce = createBaseControl(prefix_ + "bounce");
    Value* keytrack = createBaseControl(prefix_ + "keytrack");
    Value* transpose_quantize = createBaseControl(prefix_ + "transpose_quantize");
    Output* transpose = createPolyModControl(prefix_ + "transpose");
    Output* tune = createPolyModControl(prefix_ + "tune");
    const std::string position_name = prefix_ + "position";
    Output* position = createPolyModControl(position_name);
    Output* position_assigned = getMonoModulationSwitch(position_name)->output(ValueSwitch::kValue);
    Value* formant = createBaseControl(prefix_ + "formant");
    Value* auto_root = createBaseControl(prefix_ + "auto_root");
    Output* level = createPolyModControl(prefix_ + "level", true, true);
    Output* pan = createPolyModControl(prefix_ + "pan");

    sampler_->useInput(input(kReset), SampleSource::kReset);
    sampler_->useInput(input(kMidi), SampleSource::kMidi);
    sampler_->useInput(input(kNoteCount), SampleSource::kNoteCount);
    sampler_->plug(random_phase, SampleSource::kRandomPhase);
    sampler_->plug(keytrack, SampleSource::kKeytrack);
    sampler_->plug(loop, SampleSource::kLoop);
    sampler_->plug(bounce, SampleSource::kBounce);
    sampler_->plug(transpose, SampleSource::kTranspose);
    sampler_->plug(transpose_quantize, SampleSource::kTransposeQuantize);
    sampler_->plug(tune, SampleSource::kTune);
    sampler_->plug(position, SampleSource::kPosition);
    sampler_->plug(position_assigned, SampleSource::kPositionAssigned);
    sampler_->plug(formant, SampleSource::kFormant);
    sampler_->plug(auto_root, SampleSource::kAutoRoot);
    sampler_->plug(level, SampleSource::kLevel);
    sampler_->plug(pan, SampleSource::kPan);
    sampler_->useOutput(output(kRaw), SampleSource::kRaw);
    sampler_->useOutput(output(kLevelled), SampleSource::kLevelled);

    addProcessor(sampler_);
    SynthModule::init();
  }

  void SampleModule::process(int num_samples) {
    bool on = on_->value();

    if (on)
      SynthModule::process(num_samples);
    else if (*was_on_) {
      output(kRaw)->clearBuffer();
      output(kLevelled)->clearBuffer();
      getPhaseOutput()->buffer[0] = 0.0f;
    }

    *was_on_ = on;
  }
} // namespace vital
