#include "soundfont_module.h"

#include "futils.h"

namespace vital {
  SoundFontModule::SoundFontModule() : SynthModule(kNumInputs, kNumOutputs),
                                      bank_(std::make_shared<std::shared_ptr<const SoundFontBank>>()) { }

  void SoundFontModule::init() {
    on_ = createBaseControl("soundfont_on");
    program_ = createBaseControl("soundfont_program");
    auto_level_ = createBaseControl("soundfont_auto_level");
    transpose_ = createPolyModControl("soundfont_transpose");
    tune_ = createPolyModControl("soundfont_tune");
    level_ = createPolyModControl("soundfont_level", true, true);
    pan_ = createPolyModControl("soundfont_pan");
    trim_ = createPolyModControl("soundfont_trim", true, true);
    SynthModule::init();
  }

  void SoundFontModule::setBank(std::shared_ptr<const SoundFontBank> bank) {
    std::atomic_store(bank_.get(), std::move(bank));
  }

  std::shared_ptr<const SoundFontBank> SoundFontModule::getBank() const {
    return std::atomic_load(bank_.get());
  }

  float SoundFontModule::envelope(const Layer& layer) {
    const auto& region = *layer.region;
    if (layer.release_time >= 0.0f)
      return layer.release_level * std::max(0.0f, 1.0f - layer.release_time / region.release);

    float time = layer.time - region.delay;
    if (time < 0.0f)
      return 0.0f;
    if (time < region.attack)
      return time / region.attack;
    time -= region.attack + region.hold;
    if (time <= 0.0f)
      return 1.0f;
    if (time < region.decay)
      return 1.0f + (region.sustain - 1.0f) * (time / region.decay);
    return region.sustain;
  }

  void SoundFontModule::addLayers(Note& note, const SoundFontProgram& program, bool release) {
    if (note.key < 0)
      return;
    for (size_t region_index : program.keys[note.key]) {
      if (note.count == kMaxLayers)
        break;
      const auto* region = &program.regions[region_index];
      if (region->release_trigger != release ||
          note.velocity < region->low_velocity || note.velocity > region->high_velocity)
        continue;
      auto& layer = note.layers[note.count++];
      layer = Layer {};
      layer.region = region;
      layer.position = region->start;
      const float velocity = note.velocity / 127.0f;
      const float volume = region->volume * std::pow(velocity, 2.0f * region->velocity_sensitivity);
      layer.gain_left = volume * std::sqrt(1.0f - region->pan);
      layer.gain_right = volume * std::sqrt(1.0f + region->pan);
    }
  }

  void SoundFontModule::render(Note& note, int from, int to, int lane, poly_float* samples, float pitch) const {
    const double dt = 1.0 / getSampleRate();
    for (int index = 0; index < note.count;) {
      auto& layer = note.layers[index];
      const auto& region = *layer.region;
      const float semitones = juce::jlimit(-120.0f, 120.0f,
                                          (pitch - region.root) * region.keytrack + region.transpose);
      const double step = region.sample_rate * dt * std::exp2(semitones / 12.0f);
      const bool loop = region.loop_end > region.loop_start && (!region.sustain_loop || layer.release_time < 0.0f);

      for (int i = from; i < to; ++i) {
        if (layer.position >= region.end || layer.release_time >= region.release)
          break;
        const float gain = envelope(layer);
        if (layer.time >= region.delay) {
          const int first = static_cast<int>(layer.position);
          const int next = loop && first + 1 >= region.loop_end ? region.loop_start : std::min(first + 1, region.end - 1);
          const float fraction = static_cast<float>(layer.position - first);
          const auto left = region.left[first] + fraction * (region.left[next] - region.left[first]);
          const auto right = region.right[first] + fraction * (region.right[next] - region.right[first]);
          samples[i].set(lane, samples[i][lane] + left * layer.gain_left * gain);
          samples[i].set(lane + 1, samples[i][lane + 1] + right * layer.gain_right * gain);
          layer.position += step;
          if (loop && layer.position >= region.loop_end)
            layer.position = region.loop_start +
                std::fmod(layer.position - region.loop_end, region.loop_end - region.loop_start);
        }
        layer.time += static_cast<float>(dt);
        if (layer.release_time >= 0.0f)
          layer.release_time += static_cast<float>(dt);
      }
      if (layer.position >= region.end || layer.release_time >= region.release)
        layer = note.layers[--note.count];
      else
        ++index;
    }
  }

  void SoundFontModule::process(int num_samples) {
    auto* samples = output(kRaw)->buffer;
    auto* levelled = output(kLevelled)->buffer;
    utils::zeroBuffer(samples, num_samples);
    const auto bank = on_->value() ? getBank() : nullptr;
    if (!bank || bank->programs.empty()) {
      active_program_ = -1;
      utils::zeroBuffer(levelled, num_samples);
      return;
    }

    const int program_index = juce::jlimit(0, int(bank->programs.size()) - 1, int(program_->value()));
    const bool changed_bank = active_bank_.owner_before(bank) || bank.owner_before(active_bank_);
    if (changed_bank || active_program_ != program_index) {
      for (auto& note : notes_) {
        note.count = 0;
        note.key = -1;
      }
      active_bank_ = bank;
      active_program_ = program_index;
    }
    SynthModule::process(num_samples);
    const auto& program = bank->programs[program_index];
    const auto* event = input(kEvent)->source;
    const auto midi = input(kMidi)->at(0);
    const auto pitch = midi + transpose_->buffer[0] + tune_->buffer[0];
    const auto active = input(kActiveVoices)->source->trigger_value;
    for (int index = 0; index < int(notes_.size()); ++index) {
      const int lane = index * 2;
      auto& note = notes_[index];
      if (!active[lane]) {
        note.count = 0;
        note.key = -1;
        continue;
      }
      int offset = 0;
      if (event->trigger_mask[lane]) {
        offset = juce::jlimit(0, num_samples, static_cast<int>(event->trigger_offset[lane]));
        render(note, 0, offset, lane, samples, pitch[lane]);
        if (event->trigger_value[lane] == kVoiceOn) {
          note.count = 0;
          note.key = juce::jlimit(0, 127, int(std::round(input(kKey)->source->trigger_value[lane])));
          note.velocity = juce::jlimit(1, 127, int(std::round(input(kVelocity)->source->trigger_value[lane] * 127.0f)));
          addLayers(note, program, false);
        }
        else if (event->trigger_value[lane] == kVoiceOff) {
          for (int i = 0; i < note.count; ++i) {
            auto& layer = note.layers[i];
            if (!layer.region->one_shot && layer.release_time < 0.0f) {
              layer.release_level = envelope(layer);
              layer.release_time = 0.0f;
            }
          }
          addLayers(note, program, true);
        }
        else {
          note.count = 0;
          note.key = -1;
        }
      }
      render(note, offset, num_samples, lane, samples, pitch[lane]);
    }

    const float auto_gain = auto_level_->value() ? program.auto_gain : 1.0f;
    const poly_float pan = futils::panAmplitude(utils::clamp(pan_->buffer[0], -1.0f, 1.0f)) * auto_gain;
    for (int i = 0; i < num_samples; ++i) {
      const auto gain = utils::clamp(level_->buffer[i], 0.0f, 1.0f);
      const auto trim = utils::clamp(trim_->buffer[i], -24.0f, 24.0f);
      levelled[i] = samples[i] * pan * gain * gain * futils::dbToMagnitude(trim);
    }
  }
}
