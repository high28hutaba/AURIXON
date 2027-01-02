/* Copyright 2013-2019 Matt Tytel
 *
 * pylon is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * pylon is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with pylon.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "synth_plugin.h"
#include "synth_editor.h"
#include "sound_engine.h"
#include "load_save.h"

SynthPlugin::SynthPlugin() {
  last_seconds_time_ = 0.0;
  setAudioVisualizationActive(false);

  int num_params = vital::Parameters::getNumParameters();
  for (int i = 0; i < num_params; ++i) {
    const vital::ValueDetails* details = vital::Parameters::getDetails(i);
    const auto& name = details->name;
    const auto control = controls_.find(name);
    const auto kind = aurixon_host_parameter_kind(name.c_str(), name.size(), control != controls_.end());
    if (kind == AurixonParameterKind::Hidden)
      continue;
    if (kind == AurixonParameterKind::Reserved) {
      addParameter(new ValueBridge(name, nullptr, false));
      continue;
    }

    auto* bridge = new ValueBridge(name, control->second, kind == AurixonParameterKind::WaveDriveShape);
    bridge->setListener(this);
    bridge_lookup_[details->name] = bridge;
    addParameter(bridge);
  }

  bypass_parameter_ = bridge_lookup_["bypass"];
}

SynthPlugin::~SynthPlugin() {
  midi_manager_ = nullptr;
  keyboard_state_ = nullptr;
}

SynthGuiInterface* SynthPlugin::getGuiInterface() {
  AudioProcessorEditor* editor = getActiveEditor();
  if (editor)
    return dynamic_cast<SynthGuiInterface*>(editor);
  return nullptr;
}

void SynthPlugin::beginChangeGesture(const std::string& name) {
  if (bridge_lookup_.count(name))
    bridge_lookup_[name]->beginChangeGesture();
}

void SynthPlugin::endChangeGesture(const std::string& name) {
  if (bridge_lookup_.count(name))
    bridge_lookup_[name]->endChangeGesture();
}

void SynthPlugin::setValueNotifyHost(const std::string& name, vital::mono_float value) {
  if (bridge_lookup_.count(name)) {
    vital::mono_float plugin_value = bridge_lookup_[name]->convertToPluginValue(value);
    bridge_lookup_[name]->setValueNotifyHost(plugin_value);
  }
}

const CriticalSection& SynthPlugin::getCriticalSection() {
  return getCallbackLock();
}

void SynthPlugin::pauseProcessing(bool pause) {
  suspendProcessing(pause);
}

const String SynthPlugin::getName() const {
  return JucePlugin_Name;
}

const String SynthPlugin::getInputChannelName(int channel_index) const {
  return String(channel_index + 1);
}

const String SynthPlugin::getOutputChannelName(int channel_index) const {
  return String(channel_index + 1);
}

bool SynthPlugin::isInputChannelStereoPair(int index) const {
  return true;
}

bool SynthPlugin::isOutputChannelStereoPair(int index) const {
  return true;
}

bool SynthPlugin::acceptsMidi() const {
#if JucePlugin_WantsMidiInput
  return true;
#else
  return false;
#endif
}

bool SynthPlugin::producesMidi() const {
#if JucePlugin_ProducesMidiOutput
  return true;
#else
  return false;
#endif
}

bool SynthPlugin::silenceInProducesSilenceOut() const {
  return false;
}

double SynthPlugin::getTailLengthSeconds() const {
  return 0.0;
}

const String SynthPlugin::getProgramName(int index) {
  SynthGuiInterface* editor = getGuiInterface();
  if (editor == nullptr || editor->getSynth() == nullptr)
    return "";

  return editor->getSynth()->getPresetName();
}

void SynthPlugin::prepareToPlay(double sample_rate, int buffer_size) {
  engine_->setSampleRate(sample_rate);
  engine_->updateAllModulationSwitches();
  midi_manager_->setSampleRate(sample_rate);
}

void SynthPlugin::releaseResources() {
}

void SynthPlugin::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midi_messages) {
  if (bypass_parameter_->getValue()) {
    processBlockBypassed(buffer, midi_messages);
    return;
  }

  AudioPlayHead::CurrentPositionInfo position {};
  AudioPlayHead* play_head = getPlayHead();
  const bool position_valid = play_head && play_head->getCurrentPosition(position);
  const AurixonHostTransport transport {
    position.bpm, position.ppqPosition, AudioProcessor::getSampleRate(),
    buffer.getNumSamples(), vital::kMaxBufferSize, position_valid, position.isPlaying,
  };

  struct RenderContext {
    SynthPlugin& plugin;
    AudioSampleBuffer& audio;
    MidiBuffer& midi;
    int channels;
    MidiBufferIterator next, end;
  } context { *this, buffer, midi_messages, getTotalNumOutputChannels(), {}, {} };

  aurixon_host_process_block(&last_seconds_time_, transport, &context,
    [](void* data, double tempo, std::int32_t frames) {
      auto& context = *static_cast<RenderContext*>(data);
      if (tempo > 0.0)
        context.plugin.engine_->setBpm(tempo);
      context.plugin.processModulationChanges();
      if (frames)
        context.plugin.processKeyboardEvents(context.midi, frames);
      context.next = context.midi.begin();
      context.end = context.midi.end();
    },
    [](void* data, double seconds, std::int32_t offset, std::int32_t count) {
      auto& context = *static_cast<RenderContext*>(data);
      auto& plugin = context.plugin;
      plugin.engine_->correctToTime(seconds);
      const int end = offset + count;
      while (context.next != context.end) {
        const auto event = *context.next;
        if (event.samplePosition >= end)
          break;
        if (event.samplePosition >= offset)
          plugin.midi_manager_->processMidiMessage(event.getMessage(), event.samplePosition - offset);
        ++context.next;
      }
      plugin.processAudio(&context.audio, context.channels, count, offset);
    });
}

bool SynthPlugin::hasEditor() const {
  return true;
}

AudioProcessorEditor* SynthPlugin::createEditor() {
  return new SynthEditor(*this);
}

void SynthPlugin::parameterChanged(std::string name, vital::mono_float value) {
  valueChangedExternal(name, value);
}

void SynthPlugin::getStateInformation(MemoryBlock& dest_data) {
  json data = LoadSave::stateToJson(this, getCallbackLock());
  data["tuning"] = getTuning()->stateToJson();
  {
    const auto session = rollSession();
    const ScopedLock guard(session->lock);
    if (session->state.is_object()) data["aurixon_randomizer"] = session->state;
  }

  String data_string = data.dump();
  MemoryOutputStream stream;
  stream.writeString(data_string);
  dest_data.append(stream.getData(), stream.getDataSize());
}

void SynthPlugin::setStateInformation(const void* data, int size_in_bytes) {
  MemoryInputStream stream(data, size_in_bytes, false);
  String data_string = stream.readEntireStreamAsString();

  pauseProcessing(true);
  try {
    json json_data = json::parse(data_string.toStdString());
    auto session = rollSession();
    json panel;
    if (json_data.count("aurixon_randomizer")) {
      panel = std::move(json_data["aurixon_randomizer"]);
      json_data.erase("aurixon_randomizer");
    }
    LoadSave::jsonToState(this, save_info_, json_data);
    {
      const ScopedLock guard(session->lock);
      session->state = std::move(panel);
    }

    if (json_data.count("tuning"))
      getTuning()->jsonToState(json_data["tuning"]);
  }
  catch (const json::exception& e) {
    std::string error = "There was an error open the preset. Preset file is corrupted.";
    AlertWindow::showNativeDialogBox("Error opening preset", error, false);
  }
  pauseProcessing(false);

  SynthGuiInterface* editor = getGuiInterface();
  if (editor)
    editor->updateFullGui();
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
  return new SynthPlugin();
}
