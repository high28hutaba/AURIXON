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

#include "sound_engine.h"

#include "compressor_module.h"
#include "flanger_module.h"
#include "phaser_module.h"
#include "decimator.h"
#include "modulation_connection_processor.h"
#include "scale_lock.h"
#include "synth_constants.h"
#include "synth_voice_handler.h"
#include "peak_meter.h"
#include "operators.h"
#include "reorderable_effect_chain.h"
#include "utils.h"
#include "value_switch.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace vital {

  // AURIXON note stage. Sits in front of the voice handler and turns single
  // keys into chords or arpeggios.
  //
  // Chord: every pressed key also sounds the semitone offsets selected in the
  // chord mask. The chord follows the key, because the key is the root.
  //
  // Arp: pressed keys are held, expanded by the arp mask and the octave range,
  // and played back one note at a time on the tempo grid.
  class ArpChordProcessor {
    public:
      static constexpr int kNumNotes = 12;
      static constexpr int kMaxNotes = 128;

      Output* chord_on = nullptr;
      Output* chord_notes[kNumNotes] = { nullptr };
      Output* scale_on = nullptr;
      Output* scale_root = nullptr;
      Output* scale_type = nullptr;
      Output* arp_on = nullptr;
      Output* arp_notes[kNumNotes] = { nullptr };
      Output* arp_octaves = nullptr;
      Output* arp_shape = nullptr;
      Output* arp_rate = nullptr;
      Output* arp_sync = nullptr;
      Output* arp_tempo = nullptr;
      Output* arp_keytrack_transpose = nullptr;
      Output* arp_keytrack_tune = nullptr;
      Output* arp_gate = nullptr;
      Output* beats_per_second = nullptr;

      ArpChordProcessor() { }

      int getDisplayStep() const { return display_step_.load(); }
      int getDisplayNote() const { return display_note_.load(); }

      KeyboardNoteState getKeyboardNotes() const {
        KeyboardNoteState state;
        const bool chord = isChordOn();
        const bool arp = isArpOn();
        const bool scale = isScaleOn();
        state.uses_transformed_notes = chord || arp || scale;

        if (chord) {
          for (const auto& entry : chord_map_) {
            state.addNote(KeyboardNoteState::kChordInput, entry.first % kMaxNotes);
            for (int note : entry.second.notes)
              state.addNote(KeyboardNoteState::kChord, note);
          }
        }
        if (arp) {
          for (int note : arp_sequence_)
            state.addNote(KeyboardNoteState::kArp, note);
        }
        if (scale) {
          const int root = std::round(readValue(scale_root, 0.0f));
          const int type = std::round(readValue(scale_type, 1.0f));
          for (int pitch_class = 0; pitch_class < kNumNotes; ++pitch_class) {
            if (scale_lock::inScale(pitch_class - root, type))
              state.scale_pitch_classes |= 1u << pitch_class;
          }
        }
        return state;
      }

      void reset() {
        held_notes_.clear();
        chord_map_.clear();
        for (auto& channel : direct_note_counts_)
          channel.fill(0);
        arp_sequence_.clear();
        arp_index_ = 0;
        samples_to_step_ = 0;
        gate_remaining_ = 0;
        current_note_ = -1;
        display_step_ = -1;
        display_note_ = -1;
      }

      void noteOn(SynthVoiceHandler* handler, int note, mono_float velocity, int sample, int channel) {
        std::vector<int> notes;
        int root_note = quantizeToScale(note);
        keytrack_note_ = note;
        if (isChordOn()) {
          // The mask is the whole chord, root included. Bit 0 is the root, so
          // switching C off really does drop the root instead of forcing it.
          int mask = noteMask(chord_notes);
          for (int semi = 0; semi < kNumNotes; ++semi) {
            if ((mask & (1 << semi)) == 0)
              continue;

            int chord_note = quantizeToScale(note + semi);
            if (chord_note < kMaxNotes && std::find(notes.begin(), notes.end(), chord_note) == notes.end())
              notes.push_back(chord_note);
          }
        }
        else
          notes.push_back(root_note);

        const int key = channel * kMaxNotes + note;
        if (chord_map_.count(key))
          noteOff(handler, note, 0.0f, sample, channel);
        const bool arp = isArpOn();
        chord_map_[key] = { std::move(notes), arp };
        const auto& output = chord_map_.at(key).notes;
        if (arp) {
          for (int pitch : output) {
            held_notes_.erase(std::remove(held_notes_.begin(), held_notes_.end(), pitch), held_notes_.end());
            held_notes_.push_back(pitch);
          }
          arp_velocity_ = velocity;
          arp_channel_ = channel;
          rebuildArp();
          return;
        }

        for (int pitch : output) {
          if (pitch >= 0 && pitch < kMaxNotes && direct_note_counts_[channel][pitch]++ == 0)
            handler->noteOn(pitch, velocity, sample, channel);
        }
      }

      void noteOff(SynthVoiceHandler* handler, int note, mono_float lift, int sample, int channel) {
        auto location = chord_map_.find(channel * kMaxNotes + note);
        if (location == chord_map_.end())
          return;

        HeldKey key = std::move(location->second);
        chord_map_.erase(location);
        if (key.arp) {
          for (int pitch : key.notes) {
            const bool still_held = std::any_of(chord_map_.begin(), chord_map_.end(), [pitch](const auto& other) {
              const auto& notes = other.second.notes;
              return other.second.arp && std::find(notes.begin(), notes.end(), pitch) != notes.end();
            });
            if (!still_held)
              held_notes_.erase(std::remove(held_notes_.begin(), held_notes_.end(), pitch), held_notes_.end());
          }
          rebuildArp();
          return;
        }

        for (int pitch : key.notes) {
          if (pitch < 0 || pitch >= kMaxNotes)
            continue;
          auto& count = direct_note_counts_[channel][pitch];
          if (count > 0 && --count == 0)
            handler->noteOff(pitch, lift, sample, channel);
        }
      }

      void allNotesOffRange(SynthVoiceHandler* handler, int sample, int first, int last) {
        for (auto key = chord_map_.begin(); key != chord_map_.end();) {
          const int id = key->first;
          ++key;
          const int channel = id / kMaxNotes;
          if (channel >= first && channel <= last)
            noteOff(handler, id % kMaxNotes, 0.0f, sample, channel);
        }
        if (arp_channel_ >= first && arp_channel_ <= last) {
          stopCurrent(handler, sample);
          if (held_notes_.empty()) {
            display_step_ = -1;
            display_note_ = -1;
          }
        }
        handler->allNotesOffRange(sample, first, last);
      }

      void allNotesOff(SynthVoiceHandler* handler, int sample) {
        stopCurrent(handler, sample);
        reset();
        handler->allNotesOff(sample);
      }

      void allSoundsOff(SynthVoiceHandler* handler) {
        reset();
        handler->allSoundsOff();
      }

      void process(SynthVoiceHandler* handler, int num_samples, int sample_rate) {
        if (!isArpOn()) {
          // Notes held through the arp switch never reached the voices, so drop
          // them instead of letting them stick when the arp turns off.
          if (!held_notes_.empty()) {
            held_notes_.clear();
            arp_sequence_.clear();
            arp_index_ = 0;
          }
          stopCurrent(handler, 0);
          display_note_ = -1;
          display_step_ = -1;
          return;
        }

        if (held_notes_.empty() || arp_sequence_.empty()) {
          stopCurrent(handler, 0);
          display_note_ = -1;
          display_step_ = -1;
          return;
        }

        int step_samples = stepSamples(sample_rate);
        int gate_samples = std::max(1, (int)(step_samples * readValue(arp_gate, 0.5f)));

        if (samples_to_step_ <= 0)
          samples_to_step_ = step_samples;
        if (samples_to_step_ > step_samples)
          samples_to_step_ = step_samples;

        int offset = 0;
        while (offset < num_samples) {
          int remaining = num_samples - offset;
          bool gate_first = gate_remaining_ > 0 && gate_remaining_ <= samples_to_step_;
          int chunk = gate_first ? std::min(remaining, gate_remaining_)
                                 : std::min(remaining, samples_to_step_);

          offset += chunk;
          samples_to_step_ -= chunk;
          if (gate_remaining_ > 0)
            gate_remaining_ -= chunk;

          if (gate_first && gate_remaining_ <= 0)
            stopCurrent(handler, offset);

          if (samples_to_step_ <= 0) {
            triggerStep(handler, offset);
            samples_to_step_ = step_samples;
            gate_remaining_ = gate_samples;
          }
        }
      }

    private:
      static float readValue(Output* output, float fallback) {
        if (output == nullptr)
          return fallback;
        return output->buffer[0][0];
      }

      static int noteMask(Output* notes[kNumNotes]) {
        int mask = 0;
        for (int i = 0; i < kNumNotes; ++i) {
          if (readValue(notes[i], 0.0f) >= 0.5f)
            mask |= 1 << i;
        }
        return mask;
      }

      bool isChordOn() const { return readValue(chord_on, 0.0f) >= 0.5f; }
      bool isArpOn() const { return readValue(arp_on, 0.0f) >= 0.5f; }
      bool isScaleOn() const { return readValue(scale_on, 0.0f) >= 0.5f; }

      // Scale lock. A note outside the scale snaps to the nearest degree below
      // it, and only if there is none within six semitones does it snap up. The
      // downward tie-break keeps C# on C in C major instead of lifting it to D.
      int quantizeToScale(int note) const {
        if (!isScaleOn())
          return note;

        int root = (int)std::round(readValue(scale_root, 0.0f));
        int type = (int)std::round(readValue(scale_type, 1.0f));
        return scale_lock::quantize(note, root, type);
      }

      int stepSamples(int sample_rate) const {
        // Rate follows the LFO tempo selector: free seconds, tempo divisions,
        // dotted and triplet variants of them, or the played key as the clock.
        static constexpr int kSeconds = 0;
        static constexpr int kTempo = 1;
        static constexpr int kTempoDotted = 2;
        static constexpr int kTempoTriplet = 3;
        static constexpr int kKeytrack = 4;

        int sync = (int)std::round(readValue(arp_sync, kTempo));
        sync = std::max(kSeconds, std::min(kKeytrack, sync));

        float steps_per_second = 0.0f;
        if (sync == kSeconds) {
          float seconds = std::max(0.001f, readValue(arp_rate, 0.125f));
          steps_per_second = 1.0f / seconds;
        }
        else if (sync == kKeytrack) {
          float transpose = readValue(arp_keytrack_transpose, -12.0f);
          float tune = readValue(arp_keytrack_tune, 0.0f);
          float midi = std::max(0.0f, std::min(127.0f, keytrack_note_ + transpose + tune));
          steps_per_second = utils::midiNoteToFrequency(midi);
        }
        else {
          int tempo_index = (int)std::round(readValue(arp_tempo, 10.0f));
          tempo_index = std::max(0, std::min((int)constants::kNumSyncedFrequencyRatios - 1, tempo_index));
          float bps = std::max(0.1f, readValue(beats_per_second, 2.0f));
          float ratio = constants::kSyncedFrequencyRatios[tempo_index];

          // Dotted divisions stretch the step, triplets compress it.
          if (sync == kTempoDotted)
            ratio *= 2.0f / 3.0f;
          else if (sync == kTempoTriplet)
            ratio *= 3.0f / 2.0f;

          steps_per_second = ratio * bps;
        }

        if (steps_per_second < 0.01f)
          steps_per_second = 0.01f;

        return std::max(1, (int)(sample_rate / steps_per_second));
      }

      void rebuildArp() {
        arp_sequence_.clear();

        int octaves = (int)std::round(readValue(arp_octaves, 1.0f)) + 1;
        octaves = std::max(1, std::min(4, octaves));

        int shape = (int)std::round(readValue(arp_shape, 0.0f));
        bool as_played = shape == 5;

        // With the chord on, the held notes are already the chord tones. Running
        // them through the arp mask a second time stacked the chord intervals on
        // top of the chord, so a black key came back as a different pitch.
        bool chord_active = isChordOn();
        int mask = chord_active ? 0 : noteMask(arp_notes);

        for (int held : held_notes_) {
          for (int octave = 0; octave < octaves; ++octave) {
            if (chord_active) {
              int note = held + kNumNotes * octave;
              if (note < kMaxNotes)
                arp_sequence_.push_back(note);
              continue;
            }

            for (int semi = 0; semi < kNumNotes; ++semi) {
              if ((mask & (1 << semi)) == 0)
                continue;

              int note = held + semi + kNumNotes * octave;
              if (note < kMaxNotes)
                arp_sequence_.push_back(note);
            }
          }
        }

        if (!as_played) {
          std::sort(arp_sequence_.begin(), arp_sequence_.end());
          arp_sequence_.erase(std::unique(arp_sequence_.begin(), arp_sequence_.end()), arp_sequence_.end());
        }

        if (shape == 1 && !as_played)
          std::reverse(arp_sequence_.begin(), arp_sequence_.end());
        else if (shape == 2 && arp_sequence_.size() > 2) {
          std::vector<int> down(arp_sequence_.rbegin() + 1, arp_sequence_.rend() - 1);
          arp_sequence_.insert(arp_sequence_.end(), down.begin(), down.end());
        }
        else if (shape == 3 && arp_sequence_.size() > 2) {
          std::reverse(arp_sequence_.begin(), arp_sequence_.end());
          std::vector<int> up(arp_sequence_.rbegin() + 1, arp_sequence_.rend() - 1);
          arp_sequence_.insert(arp_sequence_.end(), up.begin(), up.end());
        }

        if (arp_index_ >= (int)arp_sequence_.size())
          arp_index_ = 0;
      }

      void triggerStep(SynthVoiceHandler* handler, int offset) {
        stopCurrent(handler, offset);

        if (arp_sequence_.empty()) {
          display_step_ = -1;
          display_note_ = -1;
          return;
        }

        int shape = (int)std::round(readValue(arp_shape, 0.0f));
        int index = arp_index_;
        if (shape == 4)
          index = (int)(random_.nextInt((int)arp_sequence_.size()));

        arp_index_ = (index + 1) % (int)arp_sequence_.size();
        current_note_ = arp_sequence_[index];
        display_step_ = index;
        display_note_ = current_note_;
        handler->noteOn(current_note_, arp_velocity_, offset, arp_channel_);
      }

      void stopCurrent(SynthVoiceHandler* handler, int offset) {
        if (current_note_ >= 0) {
          handler->noteOff(current_note_, 0.0f, offset, arp_channel_);
          current_note_ = -1;
        }
      }

      std::vector<int> held_notes_;
      std::vector<int> arp_sequence_;
      struct HeldKey {
        std::vector<int> notes;
        bool arp;
      };
      std::map<int, HeldKey> chord_map_;
      std::array<std::array<int, kMaxNotes>, kNumMidiChannels> direct_note_counts_ {};
      int arp_index_ = 0;
      int samples_to_step_ = 0;
      int gate_remaining_ = 0;
      int current_note_ = -1;
      int keytrack_note_ = 60;
      mono_float arp_velocity_ = 0.8f;
      int arp_channel_ = 0;
      std::atomic<int> display_step_ { -1 };
      std::atomic<int> display_note_ { -1 };
      juce::Random random_;
  };

  SoundEngine::SoundEngine() : SynthModule(0, 1), voice_handler_(nullptr), effect_chain_(nullptr),
                               note_processor_(nullptr), output_total_(nullptr),
                               last_oversampling_amount_(-1),
                               last_sample_rate_(-1), oversampling_(nullptr), legato_(nullptr),
                               decimator_(nullptr), peak_meter_(nullptr) {
    for (auto& layer : keyboard_note_words_) {
      for (auto& word : layer)
        word.store(0, std::memory_order_relaxed);
    }

    SoundEngine::init();
    bps_ = data_->controls["beats_per_minute"];
    modulation_processors_.reserve(kMaxModulationConnections);
  }

  SoundEngine::~SoundEngine() {
    voice_handler_->prepareDestroy();
    delete note_processor_;
    note_processor_ = nullptr;
  }

  void SoundEngine::init() {
    createBaseControl("bypass");
    createBaseControl("mpe_enabled");
    createBaseControl("voice_rack_slots");
    createBaseControl("view_spectrogram");
    oversampling_ = createBaseControl("oversampling");
    legato_ = createBaseControl("legato");

    Output* stereo_routing = createMonoModControl("stereo_routing");
    Value* stereo_mode = createBaseControl("stereo_mode");
    Output* beats_per_second = createMonoModControl("beats_per_minute");
    cr::LowerBound* beats_per_second_clamped = new cr::LowerBound(0.0f);
    beats_per_second_clamped->plug(beats_per_second);
    addProcessor(beats_per_second_clamped);

    Output* polyphony = createMonoModControl("polyphony");
    Value* voice_priority = createBaseControl("voice_priority");
    Value* voice_override = createBaseControl("voice_override");

    note_processor_ = new ArpChordProcessor();
    note_processor_->beats_per_second = beats_per_second;
    note_processor_->chord_on = createMonoModControl("chord_1_on");
    note_processor_->scale_on = createMonoModControl("scale_1_on");
    note_processor_->scale_root = createMonoModControl("scale_1_root");
    note_processor_->scale_type = createMonoModControl("scale_1_type");
    note_processor_->arp_on = createMonoModControl("arp_1_on");
    note_processor_->arp_octaves = createMonoModControl("arp_1_octaves");
    note_processor_->arp_shape = createMonoModControl("arp_1_shape");
    note_processor_->arp_rate = createMonoModControl("arp_1_rate");
    note_processor_->arp_sync = createMonoModControl("arp_1_sync");
    note_processor_->arp_tempo = createMonoModControl("arp_1_tempo");
    note_processor_->arp_keytrack_transpose = createMonoModControl("arp_1_keytrack_transpose");
    note_processor_->arp_keytrack_tune = createMonoModControl("arp_1_keytrack_tune");
    note_processor_->arp_gate = createMonoModControl("arp_1_gate");
    for (int i = 0; i < ArpChordProcessor::kNumNotes; ++i) {
      std::string index = std::to_string(i);
      note_processor_->chord_notes[i] = createMonoModControl("chord_1_note_" + index);
      note_processor_->arp_notes[i] = createMonoModControl("arp_1_note_" + index);
    }

    voice_handler_ = new SynthVoiceHandler(beats_per_second_clamped->output());
    addSubmodule(voice_handler_);
    voice_handler_->setPolyphony(vital::kMaxPolyphony);
    voice_handler_->plug(polyphony, VoiceHandler::kPolyphony);
    voice_handler_->plug(voice_priority, VoiceHandler::kVoicePriority);
    voice_handler_->plug(voice_override, VoiceHandler::kVoiceOverride);

    addProcessor(voice_handler_);

    createBaseControl("pitch_wheel");
    createBaseControl("mod_wheel");

    Value* effect_chain_order = createBaseControl("effect_chain_order");
    effect_chain_ = new ReorderableEffectChain(beats_per_second, voice_handler_->midi_offset_output());
    addSubmodule(effect_chain_);
    addProcessor(effect_chain_);
    effect_chain_->plug(voice_handler_, ReorderableEffectChain::kAudio);
    (void)effect_chain_order;

    // Every effect instance gets its own readouts, so a panel for the third copy
    // of an effect shows that copy instead of the first one.
    for (int instance = 0; instance < constants::kMaxEffectInstances; ++instance) {
      std::string suffix = instance == 0 ? "" : "_" + std::to_string(instance + 1);

      SynthModule* compressor = effect_chain_->getEffect(constants::kCompressor, instance);
      createStatusOutput("compressor" + suffix + "_low_input",
                         compressor->output(CompressorModule::kLowInputMeanSquared));
      createStatusOutput("compressor" + suffix + "_band_input",
                         compressor->output(CompressorModule::kBandInputMeanSquared));
      createStatusOutput("compressor" + suffix + "_high_input",
                         compressor->output(CompressorModule::kHighInputMeanSquared));
      createStatusOutput("compressor" + suffix + "_low_output",
                         compressor->output(CompressorModule::kLowOutputMeanSquared));
      createStatusOutput("compressor" + suffix + "_band_output",
                         compressor->output(CompressorModule::kBandOutputMeanSquared));
      createStatusOutput("compressor" + suffix + "_high_output",
                         compressor->output(CompressorModule::kHighOutputMeanSquared));

      SynthModule* chorus = effect_chain_->getEffect(constants::kChorus, instance);
      for (int i = 0; i < ChorusModule::kMaxDelayPairs; ++i)
        createStatusOutput("chorus" + suffix + "_delays" + std::to_string(i + 1), chorus->output(i + 1));

      SynthModule* phaser = effect_chain_->getEffect(constants::kPhaser, instance);
      createStatusOutput("phaser" + suffix + "_cutoff", phaser->output(PhaserModule::kCutoffOutput));

      SynthModule* flanger = effect_chain_->getEffect(constants::kFlanger, instance);
      createStatusOutput("flanger" + suffix + "_delay_frequency",
                         flanger->output(FlangerModule::kFrequencyOutput));
    }

    output_total_ = new Add();
    output_total_->plug(effect_chain_, 0);
    output_total_->plug(voice_handler_->getDirectOutput(), 1);
    addProcessor(output_total_);

    decimator_ = new Decimator(3);
    decimator_->plug(output_total_);
    addProcessor(decimator_);

    StereoEncoder* decoder = new StereoEncoder(true);
    decoder->plug(decimator_, StereoEncoder::kAudio);
    decoder->plug(stereo_routing, StereoEncoder::kEncodingValue);
    decoder->plug(stereo_mode, StereoEncoder::kMode);
    addProcessor(decoder);

    Output* volume = createMonoModControl("volume");
    SmoothVolume* scaled_audio = new SmoothVolume();
    scaled_audio->plug(decoder, SmoothVolume::kAudioRate);
    scaled_audio->plug(volume, SmoothVolume::kDb);

    peak_meter_ = new PeakMeter();
    peak_meter_->plug(scaled_audio, 0);
    createStatusOutput("peak_meter", peak_meter_->output(PeakMeter::kLevel));
    createStatusOutput("peak_meter_memory", peak_meter_->output(PeakMeter::kMemoryPeak));

    Clamp* clamp = new Clamp(-2.1f, 2.1f);
    clamp->plug(scaled_audio);
    
    addProcessor(peak_meter_);
    addProcessor(scaled_audio);

    addProcessor(clamp);
    clamp->useOutput(output());

    SynthModule::init();
    disableUnnecessaryModSources();
    setOversamplingAmount(kDefaultOversamplingAmount, kDefaultSampleRate);
  }

  void SoundEngine::connectModulation(const modulation_change& change) {
    change.modulation_processor->plug(change.source, ModulationConnectionProcessor::kModulationInput);
    change.modulation_processor->setDestinationScale(change.destination_scale);
    VITAL_ASSERT(vital::utils::isFinite(change.destination_scale));

    Processor* destination = change.mono_destination;
    bool polyphonic = change.source->owner->isPolyphonic() && change.poly_destination;
    change.modulation_processor->setPolyphonicModulation(polyphonic);
    voice_handler_->enableModulationConnection(change.modulation_processor);
    if (polyphonic) {
      destination = change.poly_destination;
      voice_handler_->setActiveNonaccumulatedOutput(change.poly_destination->output());
    }

    change.modulation_processor->setControlRate(destination->isControlRate());
    change.source->owner->enable(true);
    change.modulation_processor->enable(true);
    destination->plugNext(change.modulation_processor);
    change.modulation_processor->process(1);
    destination->process(1);

    change.mono_modulation_switch->set(1);
    if (change.poly_modulation_switch)
      change.poly_modulation_switch->set(1);

    modulation_processors_.push_back(change.modulation_processor);
  }

  int SoundEngine::getNumPressedNotes() {
    return voice_handler_->getNumPressedNotes();
  }

  void SoundEngine::disconnectModulation(const modulation_change& change) {
    change.modulation_processor->setDestinationScale(0.0f);

    Processor* destination = change.mono_destination;
    if (change.source->owner->isPolyphonic() && change.poly_destination)
      destination = change.poly_destination;

    destination->unplug(change.modulation_processor);
    voice_handler_->disableModulationConnection(change.modulation_processor);

    if (change.mono_destination->connectedInputs() == 1 &&
        (change.poly_destination == nullptr || change.poly_destination->connectedInputs() == 0)) {
      change.mono_modulation_switch->set(0);

      if (change.poly_modulation_switch) {
        change.poly_modulation_switch->set(0);
        voice_handler_->setInactiveNonaccumulatedOutput(change.poly_destination->output());
      }
    }

    change.modulation_processor->enable(false);
    change.modulation_processor->setControlRate(true);
    modulation_processors_.remove(change.modulation_processor);
  }

  int SoundEngine::getNumActiveVoices() {
    return voice_handler_->getNumActiveVoices();
  }

  ModulationConnectionBank& SoundEngine::getModulationBank() {
    return voice_handler_->getModulationBank();
  }

  mono_float SoundEngine::getLastActiveNote() const {
    return voice_handler_->getLastActiveNote();
  }

  void SoundEngine::setTuning(const Tuning* tuning) {
    voice_handler_->setTuning(tuning);
  }

  void SoundEngine::checkOversampling() {
    int oversampling = oversampling_->value();
    int oversampling_amount = 1 << oversampling;
    int sample_rate = getSampleRate();
    if (last_oversampling_amount_ != oversampling_amount || last_sample_rate_ != sample_rate)
      setOversamplingAmount(oversampling_amount, sample_rate);
  }

  void SoundEngine::setOversamplingAmount(int oversampling_amount, int sample_rate) {
    static constexpr int kBaseSampleRate = 44100;
    
    int oversample = oversampling_amount;
    int sample_rate_mult = sample_rate / kBaseSampleRate;
    while (sample_rate_mult > 1 && oversample > 1) {
      sample_rate_mult >>= 1;
      oversample >>= 1;
    }
    voice_handler_->setOversampleAmount(oversample);
    effect_chain_->setOversampleAmount(oversample);
    output_total_->setOversampleAmount(oversample);
    last_oversampling_amount_ = oversampling_amount;
    last_sample_rate_ = sample_rate;
  }

  void SoundEngine::process(int num_samples) {
    VITAL_ASSERT(num_samples <= output()->buffer_size);

    FloatVectorOperations::disableDenormalisedNumberSupport();
    const bool visualize = isVisualizationActive();
    voice_handler_->setVisualizationActive(visualize);
    voice_handler_->setLegato(legato_->value());
    note_processor_->process(voice_handler_, num_samples, getSampleRate());
    ProcessorRouter::process(num_samples);

    if (getNumActiveVoices() == 0) {
      CircularQueue<ModulationConnectionProcessor*>& connections = voice_handler_->enabledModulationConnection();
      for (ModulationConnectionProcessor* modulation : connections) {
        if (!modulation->isInputSourcePolyphonic())
          modulation->process(num_samples);
      }
    }

    if (visualize) {
      for (auto& status_source : data_->status_outputs)
        status_source.second->update();

      KeyboardNoteState keyboard_notes = note_processor_->getKeyboardNotes();
      voice_handler_->collectGatedNotes(keyboard_notes);
      publishKeyboardNotes(keyboard_notes);
    }
  }

  void SoundEngine::publishKeyboardNotes(const KeyboardNoteState& state) {
    if (state.notes == last_keyboard_notes_.notes &&
        state.scale_pitch_classes == last_keyboard_notes_.scale_pitch_classes &&
        state.uses_transformed_notes == last_keyboard_notes_.uses_transformed_notes)
      return;

    // A keyboard frame should never combine notes from two arp steps.
    ++keyboard_note_revision_;
    for (int layer = 0; layer < KeyboardNoteState::kNumLayers; ++layer) {
      for (int word = 0; word < KeyboardNoteState::kNumWords; ++word)
        keyboard_note_words_[layer][word].store(state.notes[layer][word]);
    }
    keyboard_scale_pitch_classes_.store(state.scale_pitch_classes);
    keyboard_uses_transformed_notes_.store(state.uses_transformed_notes);
    ++keyboard_note_revision_;
    last_keyboard_notes_ = state;
  }

  void SoundEngine::readKeyboardNotes(KeyboardNoteState& state) const {
    const unsigned int revision = keyboard_note_revision_.load();
    if (revision & 1u)
      return;

    KeyboardNoteState next;
    for (int layer = 0; layer < KeyboardNoteState::kNumLayers; ++layer) {
      for (int word = 0; word < KeyboardNoteState::kNumWords; ++word)
        next.notes[layer][word] = keyboard_note_words_[layer][word].load();
    }
    next.scale_pitch_classes = keyboard_scale_pitch_classes_.load();
    next.uses_transformed_notes = keyboard_uses_transformed_notes_.load();
    if (revision == keyboard_note_revision_.load())
      state = next;
  }

  int SoundEngine::getArpStep() {
    return note_processor_ ? note_processor_->getDisplayStep() : -1;
  }

  int SoundEngine::getArpNote() {
    return note_processor_ ? note_processor_->getDisplayNote() : -1;
  }

  void SoundEngine::correctToTime(double seconds) {    voice_handler_->correctToTime(seconds);
    effect_chain_->correctToTime(seconds);
  }

  void SoundEngine::allSoundsOff() {
    note_processor_->allSoundsOff(voice_handler_);
    publishKeyboardNotes({});
    effect_chain_->hardReset();
    decimator_->hardReset();
  }

  void SoundEngine::allNotesOff(int sample) {
    note_processor_->allNotesOff(voice_handler_, sample);
  }

  void SoundEngine::allNotesOff(int sample, int channel) {
    note_processor_->allNotesOffRange(voice_handler_, sample, channel, channel);
  }

  void SoundEngine::allNotesOffRange(int sample, int from_channel, int to_channel) {
    note_processor_->allNotesOffRange(voice_handler_, sample, from_channel, to_channel);
  }

  void SoundEngine::noteOn(int note, mono_float velocity, int sample, int channel) {
    note_processor_->noteOn(voice_handler_, note, velocity, sample, channel);
  }

  void SoundEngine::noteOff(int note, mono_float lift, int sample, int channel) {
    note_processor_->noteOff(voice_handler_, note, lift, sample, channel);
  }

  void SoundEngine::setModWheel(mono_float value, int channel) {
    voice_handler_->setModWheel(value, channel);
  }

  void SoundEngine::setModWheelAllChannels(mono_float value) {
    voice_handler_->setModWheelAllChannels(value);
  }
  
  void SoundEngine::setPitchWheel(mono_float value, int channel) {
    voice_handler_->setPitchWheel(value, channel);
  }

  void SoundEngine::setZonedPitchWheel(mono_float value, int from_channel, int to_channel) {
    voice_handler_->setZonedPitchWheel(value, from_channel, to_channel);
  }

  void SoundEngine::disableUnnecessaryModSources() {
    voice_handler_->disableUnnecessaryModSources();
  }

  void SoundEngine::enableModSource(const std::string& source) {
    getModulationSource(source)->owner->enable(true);
  }

  void SoundEngine::disableModSource(const std::string& source) {
    voice_handler_->disableModSource(source);
  }

  bool SoundEngine::isModSourceEnabled(const std::string& source) {
    return getModulationSource(source)->owner->enabled();
  }

  const StereoMemory* SoundEngine::getEqualizerMemory(int instance) {
    return effect_chain_->getEqualizerMemory(instance);
  }

  void SoundEngine::setAftertouch(mono_float note, mono_float value, int sample, int channel) {
    voice_handler_->setAftertouch(note, value, sample, channel);
  }

  void SoundEngine::setChannelAftertouch(int channel, mono_float value, int sample) {
    voice_handler_->setChannelAftertouch(channel, value, sample);
  }

  void SoundEngine::setChannelRangeAftertouch(int from_channel, int to_channel, mono_float value, int sample) {
    voice_handler_->setChannelRangeAftertouch(from_channel, to_channel, value, sample);
  }

  void SoundEngine::setChannelSlide(int channel, mono_float value, int sample) {
    voice_handler_->setChannelSlide(channel, value, sample);
  }

  void SoundEngine::setChannelRangeSlide(int from_channel, int to_channel, mono_float value, int sample) {
    voice_handler_->setChannelRangeSlide(from_channel, to_channel, value, sample);
  }

  void SoundEngine::setBpm(mono_float bpm) {
    mono_float bps = bpm / 60.0f;
    if (bps_->value() != bps)
      bps_->set(bps);
  }

  Wavetable* SoundEngine::getWavetable(int index) {
    return voice_handler_->getWavetable(index);
  }

  Sample* SoundEngine::getSample(int index) {
    return voice_handler_->getSample(index);
  }

  WaveformPlayheads SoundEngine::getWaveformPlayheads(int index, bool soundfont) const {
    return voice_handler_->getWaveformPlayheads(index, soundfont);
  }

  SoundFontModule* SoundEngine::getSoundFont(int index) {
    return voice_handler_->getSoundFont(index);
  }

  LineGenerator* SoundEngine::getLfoSource(int index) {
    return voice_handler_->getLfoSource(index);
  }

  void SoundEngine::sustainOn(int channel) {
    voice_handler_->sustainOn(channel);
  }

  void SoundEngine::sustainOff(int sample, int channel) {
    voice_handler_->sustainOff(sample, channel);
  }

  void SoundEngine::sostenutoOn(int channel) {
    voice_handler_->sostenutoOn(channel);
  }

  void SoundEngine::sostenutoOff(int sample, int channel) {
    voice_handler_->sostenutoOff(sample, channel);
  }

  void SoundEngine::sustainOnRange(int from_channel, int to_channel) {
    voice_handler_->sustainOnRange(from_channel, to_channel);
  }

  void SoundEngine::sustainOffRange(int sample, int from_channel, int to_channel) {
    voice_handler_->sustainOffRange(sample, from_channel, to_channel);
  }

  void SoundEngine::sostenutoOnRange(int from_channel, int to_channel) {
    voice_handler_->sostenutoOnRange(from_channel, to_channel);
  }

  void SoundEngine::sostenutoOffRange(int sample, int from_channel, int to_channel) {
    voice_handler_->sostenutoOffRange(sample, from_channel, to_channel);
  }
} // namespace vital
