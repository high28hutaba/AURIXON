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
#include "phaser_module.h"
#include "reverb_module.h"
#include "rack_tone.h"
#include "synth_strings.h"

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
            first_ = createMonoModControl("shiftfx_shift", true, true);
            mix_ = createMonoModControl("shiftfx_mix", true, true);
            break;
          case constants::kColor:
            first_ = createMonoModControl("colorfx_tilt", true, true);
            second_ = createMonoModControl("colorfx_pivot");
            mix_ = createMonoModControl("colorfx_mix", true, true);
            mode_ = createBaseControl("colorfx_mode");
            color_note_ = createMonoModControl("colorfx_note");
            color_scale_ = createMonoModControl("colorfx_scale");
            color_octave_ = createMonoModControl("colorfx_octave");
            color_boost_ = createMonoModControl("colorfx_boost", true, true);
            color_q_ = createMonoModControl("colorfx_q");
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
          default: break;
        }
        SynthModule::init();
      }

      void hardReset() override {
        history_.fill(poly_float(0.0f));
        tone_state_ = dc_state_ = poly_float(0.0f);
        phase_ = 0.0f;
        write_ = 0;
        color_band_count_ = 0;
        last_color_rate_ = 0.0f;
      }

      void processWithInput(const poly_float* audio, int samples) override {
        SynthModule::process(samples);
        auto* out = output()->buffer;
        if (type_ == constants::kFrequencyShift) {
          shift(audio, out, samples);
          return;
        }
        if (type_ == constants::kGainPan) {
          for (int i = 0; i < samples; ++i)
            out[i] = audio[i] * futils::dbToMagnitude(utils::clamp(first_->buffer[i], -60.0f, 18.0f)) *
                     futils::panAmplitude(utils::clamp(second_->buffer[i], -1.0f, 1.0f));
          return;
        }
        if (type_ == constants::kColor) {
          if (mode_->value() < 0.5f) {
            processColorBands(audio, out, samples);
            return;
          }
          last_color_rate_ = 0.0f;
          const float pivot = juce::jlimit(200.0f, 6000.0f, second_->buffer[0][0]);
          const float coefficient = -std::expm1(-2.0f * kPi * pivot / getSampleRate());
          for (int i = 0; i < samples; ++i) {
            const auto input = audio[i];
            tone_state_ += (input - tone_state_) * coefficient;
            const auto tilt = futils::dbToMagnitude(utils::clamp(first_->buffer[i], -12.0f, 12.0f) * 0.5f);
            const auto wet = tone_state_ / tilt + (input - tone_state_) * tilt;
            out[i] = utils::interpolate(input, wet, utils::clamp(mix_->buffer[i], 0.0f, 1.0f));
          }
          return;
        }
        const int mode = int(mode_->value());
        const float dc_rate = -std::expm1(-2.0f * kPi * 12.0f / getSampleRate());
        for (int i = 0; i < samples; ++i) {
          const auto input = audio[i];
          const auto wet = waveDriveShape(mode, input * futils::dbToMagnitude(first_->buffer[i]));
          dc_state_ += (wet - dc_state_) * dc_rate;
          out[i] = utils::interpolate(input, wet - dc_state_, utils::clamp(mix_->buffer[i], 0.0f, 1.0f));
        }
      }

    private:
      static constexpr int kDelay = 64;
      static constexpr int kHistory = 2 * kDelay;

      void processColorBands(const poly_float* audio, poly_float* out, int samples) {
        const int note = int(std::round(color_note_->buffer[0][0]));
        const int scale = int(std::round(color_scale_->buffer[0][0]));
        const int octave = int(std::round(color_octave_->buffer[0][0]));
        const float q = juce::jlimit(5.0f, 32.0f, color_q_->buffer[0][0]);
        const float rate = getSampleRate();
        if (rate != last_color_rate_ || note != last_color_note_ || scale != last_color_scale_ ||
            octave != last_color_octave_ || q != last_color_q_) {
          const bool reset = rate != last_color_rate_ || note != last_color_note_ ||
                             scale != last_color_scale_ || octave != last_color_octave_;
          const auto notes = colorBands(note, scale, octave, rate);
          color_band_count_ = notes.count;
          for (int band = 0; band < notes.count; ++band) {
            auto& filter = color_filters_[band];
            filter.coefficients = colorBandCoefficients(notes.frequencies[band], q, rate);
            if (reset)
              filter.state1 = filter.state2 = poly_float(0.0f);
          }
          last_color_rate_ = rate;
          last_color_note_ = note;
          last_color_scale_ = scale;
          last_color_octave_ = octave;
          last_color_q_ = q;
        }
        for (int i = 0; i < samples; ++i) {
          const auto input = audio[i];
          poly_float resonance = 0.0f;
          for (int band = 0; band < color_band_count_; ++band) {
            auto& filter = color_filters_[band];
            const auto& c = filter.coefficients;
            const auto feed = input * c.b;
            const auto bandpass = feed + filter.state1;
            filter.state1 = filter.state2 - bandpass * c.a1;
            filter.state2 = -feed - bandpass * c.a2;
            resonance += bandpass;
          }
          const auto boost = futils::dbToMagnitude(utils::clamp(color_boost_->buffer[i], 0.0f, 24.0f)) - 1.0f;
          const auto mix = utils::clamp(mix_->buffer[i], 0.0f, 1.0f);
          out[i] = input + resonance * boost * mix;
        }
      }

      void shift(const poly_float* audio, poly_float* out, int samples) {
        // Only odd offsets of the antisymmetric Hilbert FIR are nonzero.
        static const auto coefficients = [] {
          std::array<float, kDelay / 2> values {};
          for (int tap = 0; tap < int(values.size()); ++tap) {
            const int distance = 2 * tap + 1;
            const float angle = kPi * distance / kDelay;
            values[tap] = 2.0f * (0.42f + 0.5f * std::cos(angle) + 0.08f * std::cos(2.0f * angle)) /
                          (kPi * distance);
          }
          return values;
        }();
        const float phase_scale = 1.0f / getSampleRate();
        for (int i = 0; i < samples; ++i) {
          history_[write_] = audio[i];
          const int center = write_ + kHistory - kDelay;
          poly_float quadrature = 0.0f;
          for (int tap = 0; tap < int(coefficients.size()); ++tap) {
            const int distance = 2 * tap + 1;
            quadrature += (history_[(center - distance) & (kHistory - 1)] -
                           history_[(center + distance) & (kHistory - 1)]) * coefficients[tap];
          }
          phase_ += juce::jlimit(-2000.0f, 2000.0f, first_->buffer[i][0]) * phase_scale;
          phase_ -= std::floor(phase_);
          const float angle = 2.0f * kPi * phase_;
          const auto wet = history_[center & (kHistory - 1)] * std::cos(angle) - quadrature * std::sin(angle);
          out[i] = utils::interpolate(audio[i], wet, utils::clamp(mix_->buffer[i], 0.0f, 1.0f));
          write_ = (write_ + 1) & (kHistory - 1);
        }
      }

      const int type_;
      Value* mode_ = nullptr;
      Output* first_ = nullptr;
      Output* second_ = nullptr;
      Output* mix_ = nullptr;
      std::array<poly_float, kHistory> history_;
      poly_float tone_state_, dc_state_;

      struct ColorFilter {
        ColorBandCoefficients coefficients;
        poly_float state1 { 0.0f }, state2 { 0.0f };
      };
      Output *color_note_ = nullptr, *color_scale_ = nullptr, *color_octave_ = nullptr;
      Output *color_boost_ = nullptr, *color_q_ = nullptr;
      std::array<ColorFilter, ColorBands::kMaximum> color_filters_;
      int color_band_count_ = 0;
      int last_color_note_ = -1, last_color_scale_ = -1, last_color_octave_ = -1;
      float last_color_q_ = 0.0f, last_color_rate_ = 0.0f;
      float phase_;
      int write_;
  };

  std::string ReorderableEffectChain::effectName(int index) {
    return strings::kEffectOrder[index];
  }

  std::string ReorderableEffectChain::effectOnControl(int index, int instance) {
    return controlInstanceName(strings::kEffectOrder[index] + "_on", instance);
  }

  ReorderableEffectChain::ReorderableEffectChain(const Output* beats_per_second, const Output* keytrack) :
      vital::SynthModule(kNumInputs, 1), beats_per_second_(beats_per_second), keytrack_(keytrack) {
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
        return new RackToneModule(index);
      default:
        return nullptr;
    }
  }

  void ReorderableEffectChain::process(int num_samples) {
    const poly_float* audio_in = input(kAudio)->source->buffer;
    processWithInput(audio_in, num_samples);
  }

  void ReorderableEffectChain::processWithInput(const poly_float* audio_in, int num_samples) {
    const poly_float* dry = audio_in;
    const poly_float* wet = audio_in;

    if (chain_bypass_->value() <= 0.5f) {
      for (int chain_index = 0; chain_index < constants::kMaxEffectSlots; ++chain_index) {
        int slot_id = (int)std::round(chain_slots_[chain_index]->value());
        if (slot_id <= 0 || slot_id > constants::kMaxEffectSlots)
          continue;

        int slot = slot_id - 1;
        bool on = effects_on_[slot]->value();
        bool enabled = effects_[slot]->enabled();
        if (on != enabled)
          effects_[slot]->enable(on);

        if (on) {
          effects_[slot]->processWithInput(wet, num_samples);
          wet = effects_[slot]->output(0)->buffer;
        }
      }
    }

    // The chain-wide mix sits on top of each effect's own mix. A bypassed chain
    // hands the dry signal back untouched, so the individual switches keep their
    // state for when it is released.
    poly_float mix = chain_mix_->value();
    poly_float* output_buffer = output()->buffer;
    if (mix[0] >= 1.0f || dry == wet)
      utils::copyBuffer(output_buffer, wet, num_samples);
    else {
      poly_float dry_gain = poly_float(1.0f) - mix;
      for (int i = 0; i < num_samples; ++i)
        output_buffer[i] = dry[i] * dry_gain + wet[i] * mix;
    }

    VITAL_ASSERT(utils::isFinite(output_buffer, num_samples));
  }

  void ReorderableEffectChain::hardReset() {
    for (int i = 0; i < constants::kMaxEffectSlots; ++i)
      effects_[i]->hardReset();
  }

  void ReorderableEffectChain::correctToTime(double seconds) {
    for (int i = 0; i < constants::kMaxEffectSlots; ++i)
      effects_[i]->correctToTime(seconds);
  }
} // namespace vital
