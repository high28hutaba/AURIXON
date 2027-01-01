#include "soundfont_module.h"

#include "futils.h"
#include "value_switch.h"

namespace vital {
  SoundFontModule::SoundFontModule(int index) : SynthModule(kNumInputs, kNumOutputs),
      bank_(std::make_shared<std::shared_ptr<const SoundFontBank>>()),
      playhead_(std::make_shared<std::atomic<juce::uint64>>(0)), prefix_(soundFontControlPrefix(index)) { }

  void SoundFontModule::init() {
    on_ = createBaseControl(prefix_ + "on");
    program_ = createBaseControl(prefix_ + "program");
    auto_level_ = createBaseControl(prefix_ + "auto_level");
    transpose_quantize_ = createBaseControl(prefix_ + "transpose_quantize");
    fixed_key_ = createBaseControl(prefix_ + "fixed_key");
    keytrack_ = createBaseControl(prefix_ + "keytrack");
    formant_ = createBaseControl(prefix_ + "formant");
    random_ = createBaseControl(prefix_ + "random_phase");
    loop_ = createBaseControl(prefix_ + "loop");
    bounce_ = createBaseControl(prefix_ + "bounce");
    position_ = createPolyModControl(prefix_ + "position");
    position_assigned_ = getMonoModulationSwitch(prefix_ + "position")->output(ValueSwitch::kValue);
    transpose_ = createPolyModControl(prefix_ + "transpose");
    tune_ = createPolyModControl(prefix_ + "tune");
    level_ = createPolyModControl(prefix_ + "level", true, true);
    pan_ = createPolyModControl(prefix_ + "pan");
    trim_ = createPolyModControl(prefix_ + "trim", true, true);
    SynthModule::init();
  }

  void SoundFontModule::setBank(std::shared_ptr<const SoundFontBank> bank) {
    playhead_->store(0, std::memory_order_relaxed);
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
      if (!release && random_->value() != 0.0f) {
        random_state_ = random_state_ * 1664525u + 1013904223u;
        const int end = region->loop_end > region->loop_start ? region->loop_end : region->end;
        layer.position += (end - region->start - 1) * ((random_state_ >> 8) / 16777216.0);
      }
      const float velocity = note.velocity / 127.0f;
      const float volume = region->volume * std::pow(velocity, 2.0f * region->velocity_sensitivity);
      layer.gain_left = volume * std::sqrt(1.0f - region->pan);
      layer.gain_right = volume * std::sqrt(1.0f + region->pan);
    }
  }

  bool SoundFontModule::scansPosition(int lane) const {
    return position_assigned_->buffer[0][lane] != 0.0f || position_->buffer[0][lane] > 0.0f;
  }

  void SoundFontModule::render(Note& note, int from, int to, int lane, poly_float* samples, float pitch) {
    if (from >= to)
      return;
    const double dt = 1.0 / getSampleRate();
    const bool keep_formants = fixed_key_->value() >= 0 && formant_->value() != 0.0f;
    const float target = juce::jlimit(0.0f, 1.0f, position_->buffer[0][lane]);
    const bool scanning_position = scansPosition(lane);

    for (int index = 0; index < note.count;) {
      auto& layer = note.layers[index];
      const auto& region = *layer.region;
      const bool scanning = scanning_position && !region.release_trigger;
      const double first_sample = region.start;
      const double last_sample = region.end - 1;
      const float semitones = juce::jlimit(-120.0f, 120.0f,
                                          (pitch - region.root) * region.keytrack + region.transpose);
      const double native_step = region.sample_rate * dt;
      const double step = native_step * std::exp2(semitones / 12.0f);
      const bool mapped_loop = region.loop_end > region.loop_start &&
                               (!region.sustain_loop || layer.release_time < 0.0f);
      const bool ping_pong = bounce_->value() != 0.0f;
      const bool loop = !scanning && (mapped_loop || ping_pong || loop_->value() != 0.0f);
      const int loop_start = mapped_loop ? region.loop_start : region.start;
      const int loop_end = mapped_loop ? region.loop_end : region.end;
      const double loop_length = loop_end - loop_start;
      const double scan_target = first_sample + target * (last_sample - first_sample);
      if (scanning && !layer.scanning)
        layer.position = scan_target;
      const double scan_increment = (scan_target - layer.position) / (to - from);
      if (scanning && std::abs(scan_increment) > 1e-8)
        layer.direction = scan_increment < 0.0 ? -1 : 1;
      const double formant_step = keep_formants ? native_step : step;
      const double root_period = region.sample_rate / (440.0 * std::exp2((region.root - 69.0) / 12.0));
      const double period = juce::jlimit(8.0, 4096.0, root_period);
      const double grain_rate = keep_formants ? juce::jlimit(0.001, 0.25, step / period)
                                             : juce::jlimit(0.001, 0.25, 100.0 * dt);
      const auto anchor = [&](double position, int direction) {
        const double span = std::min(last_sample - first_sample, formant_step / grain_rate);
        if (keep_formants)
          position = first_sample + std::round((position - first_sample) / period) * period;
        return direction < 0 ? juce::jlimit(first_sample + span, last_sample, position) :
                               juce::jlimit(first_sample, last_sample - span, position);
      };
      const bool granular = scanning || keep_formants;
      if (granular && (!layer.grains_active || layer.scanning != scanning)) {
        layer.grain_old = layer.grain_new = anchor(layer.position, layer.direction);
        layer.old_step = layer.new_step = formant_step * layer.direction;
        layer.grain_phase = 0.0f;
      }
      layer.grains_active = granular;
      layer.scanning = scanning;
      const auto read = [&](const float* data, double pos, bool wrap) {
        pos = juce::jlimit(first_sample, last_sample, pos);
        const int first = static_cast<int>(pos);
        const int next = wrap && first + 1 == loop_end ? loop_start : std::min(first + 1, region.end - 1);
        return data[first] + static_cast<float>(pos - first) * (data[next] - data[first]);
      };
      auto finished = [&] {
        return (!scanning && layer.position >= region.end) || layer.release_time >= region.release;
      };
      for (int i = from; i < to && !finished(); ++i) {
        if (layer.time >= region.delay) {
          const float gain = scanning && layer.release_time < 0.0f ? 1.0f : envelope(layer);
          float left = 0.0f, right = 0.0f;
          if (granular) {
            const float x = layer.grain_phase;
            const float mix = x * x * (3.0f - 2.0f * x);
            const auto blend = [&](const float* data) {
              const float old = read(data, layer.grain_old, false);
              return old + mix * (read(data, layer.grain_new, false) - old);
            };
            left = blend(region.left);
            right = blend(region.right);
            layer.grain_old += layer.old_step;
            layer.grain_new += layer.new_step;
            layer.grain_phase += static_cast<float>(grain_rate);
            if (layer.grain_phase >= 1.0f) {
              layer.grain_old = layer.grain_new;
              layer.old_step = layer.new_step;
              layer.grain_new = anchor(layer.position, layer.direction);
              if (scanning && !keep_formants) {
                const double offset = layer.grain_old - layer.grain_new;
                layer.grain_new = anchor(layer.grain_new + offset - std::round(offset / period) * period,
                                         layer.direction);
              }
              layer.new_step = formant_step * layer.direction;
              layer.grain_phase -= 1.0f;
            }
          }
          else {
            left = read(region.left, layer.position, loop && !ping_pong);
            right = read(region.right, layer.position, loop && !ping_pong);
          }
          samples[i].set(lane, samples[i][lane] + left * layer.gain_left * gain);
          samples[i].set(lane + 1, samples[i][lane + 1] + right * layer.gain_right * gain);
          layer.position += scanning ? scan_increment : layer.direction * (keep_formants ? native_step : step);
          if (loop && (layer.position >= loop_end || (layer.direction < 0 && layer.position < loop_start))) {
            if (ping_pong && loop_length > 1.0) {
              const double width = loop_length - 1.0;
              const double offset = layer.position - loop_start;
              const double travelled = layer.direction > 0 ? offset : 2.0 * width - offset;
              const double folded = std::fmod(travelled, 2.0 * width);
              layer.direction = folded < width ? 1 : -1;
              layer.position = loop_start + (folded < width ? folded : 2.0 * width - folded);
            }
            else {
              layer.direction = 1;
              layer.position = loop_start + std::fmod(std::max(0.0, layer.position - loop_end), loop_length);
            }
          }
        }
        layer.time += static_cast<float>(dt);
        if (layer.release_time >= 0.0f)
          layer.release_time += static_cast<float>(dt);
      }
      if (scanning)
        layer.position = scan_target;
      if (finished())
        layer = note.layers[--note.count];
      else
        ++index;
    }
  }

  void SoundFontModule::publishPlayhead(const Note& note) {
    if (note.key < 0)
      return;
    const juce::uint64 now = juce::uint64(juce::Time::getMillisecondCounter()) << 32;
    const unsigned mapping = (unsigned(note.key + 1) << 24) | (unsigned(note.velocity) << 16);
    if (!note.count) {
      playhead_->store(now | mapping, std::memory_order_relaxed);
      return;
    }
    const auto& layer = note.layers.front();
    const auto& region = *layer.region;
    const double fraction = (layer.position - region.start) / std::max(1, region.end - region.start - 1);
    const auto phase = static_cast<unsigned>(juce::jlimit(0.0, 1.0, fraction) * 65534.0) + 1;
    playhead_->store(now | mapping | phase, std::memory_order_relaxed);
  }

  void SoundFontModule::process(int num_samples) {
    auto* samples = output(kRaw)->buffer;
    auto* levelled = output(kLevelled)->buffer;
    poly_float phases(-1.0f);
    output(kPlayhead)->buffer[0] = phases;
    const auto bank = on_->value() ? getBank() : nullptr;
    if (!bank || bank->programs.empty()) {
      active_program_ = -1;
      if (*outputs_dirty_) {
        output(kRaw)->clearBuffer();
        output(kLevelled)->clearBuffer();
        *outputs_dirty_ = false;
      }
      return;
    }
    *outputs_dirty_ = true;
    utils::zeroBuffer(samples, num_samples);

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
    const int fixed_key = static_cast<int>(fixed_key_->value());
    const auto base_pitch = fixed_key >= 0 && keytrack_->value() == 0.0f ? poly_float(float(fixed_key)) : midi;
    const auto transpose = transpose_->buffer[0];
    const int quantize = int(transpose_quantize_->value());
    auto pitch = base_pitch + transpose;
    if (utils::isTransposeSnapping(quantize)) {
      pitch = utils::isTransposeQuantizeGlobal(quantize) ? utils::snapTranspose(pitch, quantize) :
                                                          base_pitch + utils::snapTranspose(transpose, quantize);
    }
    pitch += tune_->buffer[0];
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
          note.key = fixed_key >= 0 ? fixed_key : juce::jlimit(0, 127, int(std::round(input(kKey)->source->trigger_value[lane])));
          note.velocity = juce::jlimit(1, 127, int(std::round(input(kVelocity)->source->trigger_value[lane] * 127.0f)));
          addLayers(note, program, false);
        }
        else if (event->trigger_value[lane] == kVoiceOff) {
          for (int i = 0; i < note.count; ++i) {
            auto& layer = note.layers[i];
            const bool scanning = scansPosition(lane) && !layer.region->release_trigger;
            if ((scanning || !layer.region->one_shot) && layer.release_time < 0.0f) {
              layer.release_level = scanning ? 1.0f : envelope(layer);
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
      if (note.count) {
        const auto& layer = note.layers.front();
        const auto& region = *layer.region;
        phases.set(lane, juce::jlimit(0.0f, 1.0f, float((layer.position - region.start) /
                   std::max(1, region.end - region.start - 1))));
      }
      const bool new_note = event->trigger_mask[lane] && event->trigger_value[lane] == kVoiceOn;
      const auto shown_key = unsigned(playhead_->load(std::memory_order_relaxed)) >> 24;
      if (new_note || (note.count && shown_key == unsigned(note.key + 1)))
        publishPlayhead(note);
    }

    output(kPlayhead)->buffer[0] = phases;
    const float auto_gain = auto_level_->value() ? program.auto_gain : 1.0f;
    const poly_float pan = futils::panAmplitude(utils::clamp(pan_->buffer[0], -1.0f, 1.0f)) * auto_gain;
    for (int i = 0; i < num_samples; ++i) {
      const auto gain = utils::clamp(level_->buffer[i], 0.0f, 1.0f);
      const auto trim = utils::clamp(trim_->buffer[i], -24.0f, 24.0f);
      levelled[i] = samples[i] * pan * gain * gain * futils::dbToMagnitude(trim);
    }
  }
}
