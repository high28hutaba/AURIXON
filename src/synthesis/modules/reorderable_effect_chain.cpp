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

#include "reorderable_effect_chain.h"

#include "chorus_module.h"
#include "compressor_module.h"
#include "delay_module.h"
#include "distortion_module.h"
#include "equalizer_module.h"
#include "flanger_module.h"
#include "filter_module.h"
#include "futils.h"
#include "phaser_module.h"
#include "reverb_module.h"
#include "rack_tone.h"
#include "rust_dsp.h"
#include "synth_strings.h"

#include <array>
#include <initializer_list>
#include <atomic>
#include "JuceHeader.h"

namespace vital {

  class FilterFxModule : public SynthModule {
    public:
      enum {
        kAudio,
        kKeytrack,
        kNumInputs
      };

      FilterFxModule(const Output* keytrack, const std::string& prefix) : SynthModule(kNumInputs, 1) {
        filter_ = new FilterModule(prefix);
        filter_->setCreateOnValue(false);
        filter_->setMono(true);
        addSubmodule(filter_);
        addProcessor(filter_);
        filter_->useOutput(output());
        filter_->plug(&input_, FilterModule::kAudio);
        filter_->plug(keytrack, FilterModule::kKeytrack);
      }

      void processWithInput(const poly_float* audio_in, int num_samples) override {
        utils::copyBuffer(input_.buffer, audio_in, num_samples);
        filter_->process(num_samples);
      }

      void setOversampleAmount(int oversampling) override {
        input_.ensureBufferSize(kMaxBufferSize * oversampling);
        SynthModule::setOversampleAmount(oversampling);
      }

    private:
      FilterModule* filter_;
      Output input_;
  };

  class RackToneModule : public SynthModule {
    public:
      explicit RackToneModule(int type) : SynthModule(0, 1), type_(type) { hardReset(); }

      void init() override {
        switch (type_) {
          case constants::kFrequencyShift:
            shifter_.reset(aurixon_dsp_frequency_shift_create());
            first_ = createMonoModControl("shiftfx_shift", true, true);
            mix_ = createMonoModControl("shiftfx_mix", true, true);
            break;
          case constants::kColor:
            color_.reset(aurixon_dsp_color_create());
            mix_ = createMonoModControl("colorfx_mix", true, true);
            color_note_ = createMonoModControl("colorfx_note");
            color_scale_ = createMonoModControl("colorfx_scale");
            color_keys_ = createBaseControl("colorfx_keys");
            color_low_ = createMonoModControl("colorfx_low");
            color_high_ = createMonoModControl("colorfx_high");
            color_fine_ = createMonoModControl("colorfx_fine");
            break;
          case constants::kGainPan:
            first_ = createMonoModControl("gainfx_gain", true, true);
            second_ = createMonoModControl("gainfx_pan", true, true);
            break;
          case constants::kWaveDrive:
            mode_ = createBaseControl("drivefx_shape");
            first_ = createMonoModControl("drivefx_drive", true, true);
            mix_ = createMonoModControl("drivefx_mix", true, true);
            break;
          case constants::kLimiter:
            first_ = createMonoModControl("limitfx_input");
            second_ = createMonoModControl("limitfx_ceiling");
            limiter_release_ = createMonoModControl("limitfx_release");
            break;
          default: break;
        }
        SynthModule::init();
      }

      void hardReset() override {
        dc_state_ = poly_float(0.0f);
        limiter_gain_ = 1.0f;
        if (color_)
          aurixon_dsp_color_reset(color_.get());
        if (shifter_)
          aurixon_dsp_frequency_shift_reset(shifter_.get());
      }

      void processWithInput(const poly_float* audio, int samples) override {
        SynthModule::process(samples);
        static_assert(sizeof(poly_float) == sizeof(float) * poly_float::kSize, "Packed DSP lanes required");
        const auto* input = reinterpret_cast<const float*>(audio);
        auto* out = reinterpret_cast<float*>(output()->buffer);
        const auto* first = first_ ? reinterpret_cast<const float*>(first_->buffer) : nullptr;
        const auto* mix = mix_ ? reinterpret_cast<const float*>(mix_->buffer) : nullptr;
        if (type_ == constants::kFrequencyShift) {
          aurixon_dsp_frequency_shift(shifter_.get(), input, out, first, mix, samples, poly_float::kSize,
                                     getSampleRate());
          return;
        }
        if (type_ == constants::kGainPan) {
          aurixon_dsp_gain_pan(input, out, first, reinterpret_cast<const float*>(second_->buffer),
                               samples, poly_float::kSize);
          return;
        }
        if (type_ == constants::kLimiter) {
          const float drive = futils::dbToMagnitude(juce::jlimit(-24.0f, 24.0f, first_->buffer[0][0]));
          const float ceiling = futils::dbToMagnitude(juce::jlimit(-24.0f, 0.0f, second_->buffer[0][0]));
          const float release_ms = juce::jlimit(5.0f, 1000.0f, limiter_release_->buffer[0][0]);
          const float release = -std::expm1(-1000.0f / (getSampleRate() * release_ms));
          aurixon_dsp_limit(input, out, samples, poly_float::kSize, drive, ceiling, release, &limiter_gain_);
          return;
        }
        if (color_) {
          const int note = int(std::round(color_note_->buffer[0][0]));
          const int scale = int(std::round(color_scale_->buffer[0][0]));
          const int keys = int(color_keys_->value());
          const float low = juce::jlimit(20.0f, 20000.0f, color_low_->buffer[0][0]);
          const float high = juce::jlimit(20.0f, 20000.0f, color_high_->buffer[0][0]);
          const float fine = juce::jlimit(-50.0f, 50.0f, color_fine_->buffer[0][0]);
          const AurixonColorSettings settings { float(getSampleRate()), std::min(low, high), std::max(low, high),
                                               fine, colorPitchClasses(note, scale, keys) };
          aurixon_dsp_color_process(color_.get(), input, out, mix, samples, poly_float::kSize, settings);
          return;
        }
        aurixon_dsp_wave_drive(input, out, first, mix, samples, poly_float::kSize, int(mode_->value()),
                               getSampleRate(), reinterpret_cast<float*>(&dc_state_));
      }

    private:
      const int type_;
      Value* mode_ = nullptr;
      Output* first_ = nullptr;
      Output* second_ = nullptr;
      Output* mix_ = nullptr;
      Output* limiter_release_ = nullptr;
      float limiter_gain_ = 1.0f;
      poly_float dc_state_;
      std::unique_ptr<AurixonFrequencyShifter, decltype(&aurixon_dsp_frequency_shift_destroy)>
          shifter_ { nullptr, aurixon_dsp_frequency_shift_destroy };
      std::unique_ptr<AurixonColorRetuner, decltype(&aurixon_dsp_color_destroy)>
          color_ { nullptr, aurixon_dsp_color_destroy };
      Output *color_note_ = nullptr, *color_scale_ = nullptr;
      Output *color_low_ = nullptr, *color_high_ = nullptr, *color_fine_ = nullptr;
      Value* color_keys_ = nullptr;
  };

  // Audio borrows an exclusive buffer for one block. Only the loader and
  // the shared maintenance thread allocate or free the 4 MiB histories.
  class SpatialBuffers final : private juce::TimeSliceClient {
    struct Service : juce::TimeSliceThread {
      Service() : TimeSliceThread("AURIXON FX memory") { startThread(2); }
      ~Service() { stopThread(-1); }
    };
    static constexpr int count = 2 * constants::kMaxEffectInstances;
    std::atomic<AurixonStarin*> slots_[count] {};
    std::atomic<AurixonStarin*> spare_ { nullptr };
    std::atomic<unsigned> requested_ { 0 };
    juce::SharedResourcePointer<Service> service_;
    juce::CriticalSection allocator_;

    void replenish() {
      const juce::ScopedLock guard(allocator_);
      if (!spare_.load())
        spare_.store(aurixon_dsp_starin_create());
    }

    int useTimeSlice() override {
      const unsigned mask = requested_.load();
      for (int i = 0; i < count; ++i) {
        if (!(mask & (1u << i)) && slots_[i].load()) {
          auto* old = slots_[i].exchange(nullptr);
          if (requested_.load() & (1u << i)) {
            AurixonStarin* empty = nullptr;
            if (slots_[i].compare_exchange_strong(empty, old))
              continue;
          }
          aurixon_dsp_starin_destroy(old);
        }
      }
      if (!spare_.load())
        replenish();
      return 15;
    }
    public:
      SpatialBuffers() {
        for (auto& slot : slots_) slot.store(nullptr);
        replenish();
        service_->addTimeSliceClient(this);
      }
      ~SpatialBuffers() {
        service_->removeTimeSliceClient(this);
        for (auto& slot : slots_) aurixon_dsp_starin_destroy(slot.load());
        aurixon_dsp_starin_destroy(spare_.load());
      }
      void setMask(unsigned mask) { requested_.store(mask); }
      void prepare(unsigned mask) {
        requested_.store(mask);
        for (int i = 0; i < count; ++i) {
          if ((mask & (1u << i)) && !slots_[i].load()) {
            auto* fresh = aurixon_dsp_starin_create();
            AurixonStarin* empty = nullptr;
            if (!slots_[i].compare_exchange_strong(empty, fresh))
              aurixon_dsp_starin_destroy(fresh);
          }
        }
      }
      AurixonStarin* take(int i) {
        auto* history = slots_[i].exchange(nullptr);
        return history ? history : spare_.exchange(nullptr);
      }
      void put(int i, AurixonStarin* history) { slots_[i].store(history); }
  };

  class RackSpatialModule : public SynthModule {
    public:
      RackSpatialModule(int type, const Output* beats_per_second, SpatialBuffers* buffers, int index) :
          SynthModule(0, 1), type_(type), beats_per_second_(beats_per_second),
          buffers_(buffers), index_(index) { }

      void init() override {
        if (type_ == constants::kAllpassPhase) {
          allpass_.reset(aurixon_dsp_allpass_create());
          createControls({ "allpassfx_frequency", "allpassfx_q", "allpassfx_intensity", "allpassfx_mix" });
        }
        else {
          if (type_ == constants::kGranular)
            createControls({ "grainfx_mix", "grainfx_grain", "grainfx_rate",
                             "grainfx_spray", "grainfx_scatter", "grainfx_stereo" });
          else
            createControls({ "reversefx_mix", "reversefx_reverb", "reversefx_reverse",
                             "reversefx_length", "reversefx_size", "reversefx_stereo" });
        }
        SynthModule::init();
      }

      void enable(bool enabled) override {
        if (enabled && !this->enabled())
          hardReset();
        SynthModule::enable(enabled);
      }

      void hardReset() override {
        if (allpass_)
          aurixon_dsp_allpass_reset(allpass_.get());
        reset_pending_ = true;
      }

      void processWithInput(const poly_float* audio, int frames) override {
        SynthModule::process(frames);
        const auto* input = reinterpret_cast<const float*>(audio);
        auto* out = reinterpret_cast<float*>(output()->buffer);
        if (allpass_) {
          const AurixonAllpassSettings settings { control(0), control(1), control(2), control(3),
                                                  float(getSampleRate()) };
          aurixon_dsp_allpass_process(allpass_.get(), input, out, frames, poly_float::kSize, settings);
          return;
        }

        const bool granular = type_ == constants::kGranular;
        AurixonStarinSettings settings {};
        settings.mix = control(0);
        settings.stereo = control(5);
        settings.beats_per_second = beats_per_second_->buffer[0][0];
        settings.sample_rate = float(getSampleRate());
        settings.granular = granular;
        if (granular) {
          settings.grain_ms = control(1);
          settings.grain_rate = int(std::round(control(2)));
          settings.spray = control(3);
          settings.scatter = control(4);
        }
        else {
          settings.reverb = control(1);
          settings.reverse = control(2);
          settings.reverse_length = int(std::round(control(3)));
          settings.room_size = control(4);
        }
        auto* history = buffers_->take(index_);
        if (!history) {
          // Simultaneous host insertions can exhaust the reserve briefly.
          std::copy_n(audio, frames, output()->buffer);
          reset_pending_ = true;
          return;
        }
        if (reset_pending_) {
          aurixon_dsp_starin_reset(history);
          reset_pending_ = false;
        }
        aurixon_dsp_starin_process(history, input, out, frames, poly_float::kSize, settings);
        buffers_->put(index_, history);
      }

    private:
      void createControls(std::initializer_list<const char*> names) {
        int index = 0;
        for (const auto* name : names)
          controls_[index++] = createMonoModControl(name);
      }

      float control(int index) const { return controls_[index]->buffer[0][0]; }

      const int type_;
      const Output* beats_per_second_;
      std::array<Output*, 6> controls_ {};
      SpatialBuffers* buffers_;
      int index_;
      bool reset_pending_ = true;
      std::unique_ptr<AurixonAllpassPhase, decltype(&aurixon_dsp_allpass_destroy)>
          allpass_ { nullptr, aurixon_dsp_allpass_destroy };
  };

  std::string ReorderableEffectChain::effectName(int index) {
    return strings::kEffectOrder[index];
  }

  std::string ReorderableEffectChain::effectOnControl(int index, int instance) {
    return controlInstanceName(strings::kEffectOrder[index] + "_on", instance);
  }

  ReorderableEffectChain::ReorderableEffectChain(const Output* beats_per_second, const Output* keytrack) :
      vital::SynthModule(kNumInputs, 1), beats_per_second_(beats_per_second), keytrack_(keytrack),
      spatial_buffers_(std::make_shared<SpatialBuffers>()) {
    for (int instance = 0; instance < constants::kMaxEffectInstances; ++instance)
      equalizer_memory_[instance] = nullptr;

    for (int instance = 0; instance < constants::kMaxEffectInstances; ++instance) {
      for (int i = 0; i < constants::kNumEffects; ++i) {
        int slot = constants::effectSlotId(i, instance) - 1;
        SynthModule* effect_module = createEffectModule(i, instance);
        VITAL_ASSERT(effect_module);

        effect_module->setInstance(instance);
        addSubmodule(effect_module);
        addProcessor(effect_module);
        effects_on_[slot] = createBaseControl(effectOnControl(i, instance));
        effects_[slot] = effect_module;
      }
    }

    for (int i = 0; i < constants::kMaxEffectSlots; ++i)
      chain_slots_[i] = createBaseControl(constants::effectSlotControlName(i));

    chain_mix_ = createBaseControl("effect_chain_mix");
    chain_bypass_ = createBaseControl("effect_chain_bypass");
  }

  SynthModule* ReorderableEffectChain::createEffectModule(int index, int instance) {
    switch(index) {
      case constants::kChorus:
        return new ChorusModule(beats_per_second_);
      case constants::kCompressor:
        return new CompressorModule();
      case constants::kDelay:
        return new DelayModule(beats_per_second_);
      case constants::kDistortion:
        return new DistortionModule();
      case constants::kEq: {
        EqualizerModule* eq = new EqualizerModule();
        equalizer_memory_[instance] = eq->getAudioMemory();
        return eq;
      }
      case constants::kFlanger:
        return new FlangerModule(beats_per_second_);
      case constants::kFilterFx: {
        // The filter names its controls after the prefix it is handed, so every
        // copy past the first takes a numbered prefix instead of a module-wide map.
        std::string prefix = instance == 0 ? "filter_fx" : "filter_fx_" + std::to_string(instance + 1);
        return new FilterFxModule(keytrack_, prefix);
      }
      case constants::kPhaser:
        return new PhaserModule(beats_per_second_);
      case constants::kReverb:
        return new ReverbModule();
      case constants::kFrequencyShift:
      case constants::kColor:
      case constants::kGainPan:
      case constants::kWaveDrive:
      case constants::kLimiter:
        return new RackToneModule(index);
      case constants::kGranular:
      case constants::kReverseReverb:
      case constants::kAllpassPhase:
        return new RackSpatialModule(index, beats_per_second_, spatial_buffers_.get(),
          instance * 2 + (index == constants::kReverseReverb));
      default:
        return nullptr;
    }
  }

  static unsigned spatialMask(const float* slots, int count) {
    unsigned mask = 0;
    for (int i = 0; i < count; ++i) {
      if (!(slots[i] > 0 && slots[i] <= constants::kMaxEffectSlots)) continue;
      const int id = int(slots[i]);
      const int type = constants::effectSlotType(id);
      if (type == constants::kGranular || type == constants::kReverseReverb)
        mask |= 1u << (2 * constants::effectSlotInstance(id) + (type == constants::kReverseReverb));
    }
    return mask;
  }

  void ReorderableEffectChain::prepareSpatialBuffers() {
    float slots[constants::kMaxEffectSlots];
    for (int i = 0; i < constants::kMaxEffectSlots; ++i)
      slots[i] = chain_slots_[i]->value();
    spatial_buffers_->prepare(spatialMask(slots, constants::kMaxEffectSlots));
  }

  void ReorderableEffectChain::process(int num_samples) {
    const poly_float* audio_in = input(kAudio)->source->buffer;
    processWithInput(audio_in, num_samples);
  }

  void ReorderableEffectChain::processWithInput(const poly_float* audio_in, int num_samples) {
    float slots[constants::kMaxEffectSlots];
    const int count = chain_bypass_->value() <= 0.5f ? constants::kMaxEffectSlots : 0;
    for (int i = 0; i < count; ++i)
      slots[i] = chain_slots_[i]->value();

    poly_float* output_buffer = output()->buffer;
    if (count) spatial_buffers_->setMask(spatialMask(slots, count));
    aurixon_effect_chain(slots, count, this,
      [](void* context, std::size_t slot, const float* input, std::int32_t frames) -> const float* {
        auto* chain = static_cast<ReorderableEffectChain*>(context);
        auto* effect = chain->effects_[slot];
        const bool on = chain->effects_on_[slot]->value();
        if (on != effect->enabled())
          effect->enable(on);
        if (!on)
          return input;
        effect->correctToTime(chain->transport_seconds_);
        effect->processWithInput(reinterpret_cast<const poly_float*>(input), frames);
        return reinterpret_cast<const float*>(effect->output(0)->buffer);
      },
      reinterpret_cast<const float*>(audio_in), reinterpret_cast<float*>(output_buffer),
      num_samples, poly_float::kSize, chain_mix_->value());

    VITAL_ASSERT(utils::isFinite(output_buffer, num_samples));
  }

  void ReorderableEffectChain::hardReset() {
    for (int i = 0; i < constants::kMaxEffectSlots; ++i)
      effects_[i]->hardReset();
  }

  void ReorderableEffectChain::correctToTime(double seconds) {
    transport_seconds_ = seconds;
  }
} // namespace vital
