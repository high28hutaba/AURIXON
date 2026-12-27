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

#include "midi_manager.h"
#include "sound_engine.h"
#include "synth_types.h"
#include "load_save.h"
#include "synth_base.h"

MidiManager::MidiManager(SynthBase* synth, MidiKeyboardState* keyboard_state,
                         std::map<std::string, String>* gui_state, Listener* listener) :
    synth_(synth), keyboard_state_(keyboard_state), gui_state_(gui_state),
    listener_(listener), armed_value_(nullptr) {
  engine_ = synth_->getEngine();
  current_bank_ = -1;
  current_folder_ = -1;
  current_preset_ = -1;
  
  mpe_enabled_ = false;
  mpe_zone_layout_.setLowerZone(vital::kNumMidiChannels - 1);
}

MidiManager::~MidiManager() {
}

void MidiManager::armMidiLearn(std::string name) {
  current_bank_ = -1;
  current_folder_ = -1;
  current_preset_ = -1;
  armed_value_ = &vital::Parameters::getDetails(name);
}

void MidiManager::cancelMidiLearn() {
  armed_value_ = nullptr;
}

void MidiManager::clearMidiLearn(const std::string& name) {
  for (auto& controls : midi_learn_map_) {
    if (controls.second.count(name)) {
      midi_learn_map_[controls.first].erase(name);
      LoadSave::saveMidiMapConfig(this);
    }
  }
}

void MidiManager::midiInput(int midi_id, vital::mono_float value) {
  if (armed_value_) {
    midi_learn_map_[midi_id][armed_value_->name] = armed_value_;
    armed_value_ = nullptr;

    // TODO: Probably shouldn't write this config on the audio thread.
    LoadSave::saveMidiMapConfig(this);
  }

  if (midi_learn_map_.count(midi_id)) {
    for (auto& control : midi_learn_map_[midi_id]) {
      const vital::ValueDetails* details = control.second;
      vital::mono_float percent = value / 127.0f;
      vital::mono_float range = details->max - details->min;
      vital::mono_float translated = percent * range + details->min;

      if (details->value_scale == vital::ValueDetails::kIndexed)
        translated = std::round(translated);
      listener_->valueChangedThroughMidi(control.first, translated);
    }
  }
}

bool MidiManager::isMidiMapped(const std::string& name) const {
  for (auto& controls : midi_learn_map_) {
    if (controls.second.count(name))
      return true;
  }
  return false;
}

void MidiManager::setSampleRate(double sample_rate) {
  midi_collector_.reset(sample_rate);
}

void MidiManager::removeNextBlockOfMessages(MidiBuffer& buffer, int num_samples) {
  midi_collector_.removeNextBlockOfMessages(buffer, num_samples);
}

void MidiManager::processMidiMessage(const MidiMessage& message, int sample_position) {
  const auto* bytes = message.getRawData();
  const int size = message.getRawDataSize();
  if (size < 2 || (size < 3 && (bytes[0] & 0xf0) != 0xd0))
    return;
  if (message.isController())
    mpe_zone_layout_.processNextMidiEvent(message);

  const auto event = aurixon_decode_midi(expression_, bytes[0], bytes[1], size > 2 ? bytes[2] : 0,
                                         mpe_enabled_, mpe_zone_layout_.getLowerZone().numMemberChannels,
                                         mpe_zone_layout_.getUpperZone().numMemberChannels);
  using Action = AurixonMidiAction;
  const int channel = event.channel;
  const bool zoned = event.first >= 0;
  switch (event.action) {
    case Action::NoteOn:
      engine_->noteOn(event.number, event.value, sample_position, channel);
      break;
    case Action::NoteOff:
      engine_->noteOff(event.number, event.value, sample_position, channel);
      break;
    case Action::PolyPressure:
      engine_->setAftertouch(event.number, event.value, sample_position, channel);
      break;
    case Action::Pressure:
      if (zoned)
        engine_->setChannelRangeAftertouch(event.first, event.last, event.value, sample_position);
      else
        engine_->setChannelAftertouch(channel, event.value, sample_position);
      break;
    case Action::Slide:
      if (zoned)
        engine_->setChannelRangeSlide(event.first, event.last, event.value, sample_position);
      else
        engine_->setChannelSlide(channel, event.value, sample_position);
      break;
    case Action::Pitch:
      engine_->setZonedPitchWheel(event.value, channel, channel);
      if (zoned)
        engine_->setZonedPitchWheel(event.value, event.first, event.last);
      listener_->pitchWheelMidiChanged(event.value);
      break;
    case Action::MemberPitch:
      engine_->setPitchWheel(event.value, channel);
      break;
    case Action::ModWheel:
      engine_->setModWheel(event.value, channel);
      listener_->modWheelMidiChanged(event.value);
      break;
    case Action::Sustain:
      if (zoned) {
        if (event.value)
          engine_->sustainOnRange(event.first, event.last);
        else
          engine_->sustainOffRange(sample_position, event.first, event.last);
      }
      else if (event.value)
        engine_->sustainOn(channel);
      else
        engine_->sustainOff(sample_position, channel);
      break;
    case Action::Sostenuto:
      if (zoned) {
        if (event.value)
          engine_->sostenutoOnRange(event.first, event.last);
        else
          engine_->sostenutoOffRange(sample_position, event.first, event.last);
      }
      else if (event.value)
        engine_->sostenutoOn(channel);
      else
        engine_->sostenutoOff(sample_position, channel);
      break;
    case Action::AllNotesOff:
      if (zoned)
        engine_->allNotesOffRange(sample_position, event.first, event.last);
      else
        engine_->allNotesOff(sample_position, channel);
      break;
    case Action::AllSoundsOff:
      engine_->allSoundsOff();
      break;
    case Action::Bank:
      current_bank_ = bytes[2];
      break;
    case Action::Folder:
      current_folder_ = bytes[2];
      break;
    case Action::Ignore:
      break;
  }
  if (event.learn >= 0)
    midiInput(event.learn, bytes[2]);
}

void MidiManager::handleIncomingMidiMessage(MidiInput* source, const MidiMessage &midi_message) {
  midi_collector_.addMessageToQueue(midi_message);
}

void MidiManager::replaceKeyboardMessages(MidiBuffer& buffer, int num_samples) {
  keyboard_state_->processNextMidiBuffer(buffer, 0, num_samples, true);
}
