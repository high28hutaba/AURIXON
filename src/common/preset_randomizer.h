#pragma once

#include "JuceHeader.h"
#include "line_generator.h"
#include "synth_constants.h"
#include "synth_parameters.h"
#include "wave_frame.h"

#include <array>
#include <random>

namespace preset_randomizer {
  enum Section { kOscillators, kFilters, kEnvelopes, kLfos, kEffects, kMatrix, kNumSections };
  enum Style { kBass, kLead, kKeys, kPad, kPercussion, kSequence, kSfx, kNumStyles };
  constexpr std::array<const char*, kNumStyles> kStyleNames {
    "Bass", "Lead", "Keys", "Pad", "Percussion", "Sequence", "SFX"
  };
  constexpr std::array<const char*, kNumSections> kSectionNames {
    "OSC", "FILTER", "ENV", "LFO", "FX", "MATRIX"
  };

  struct DrumProfile {
    const char* name;
    bool noise;
    int transpose;
    float cutoff;
    float attack;
    float decay;
  };

  constexpr DrumProfile kDrumProfiles[] = {
    { "Kick", false, -24, 65.0f, 0.08f, 0.72f },
    { "Snare", true, -12, 84.0f, 0.12f, 0.64f },
    { "Hi-Hat", true, 12, 112.0f, 0.09f, 0.50f },
    { "Tom", false, -12, 75.0f, 0.12f, 0.76f },
    { "Clap", true, -2, 98.0f, 0.23f, 0.68f },
    { "Crash", true, 0, 103.0f, 0.24f, 1.21f },
    { "Ride", true, 5, 94.0f, 0.12f, 1.06f },
    { "Timpani", false, -12, 71.0f, 0.24f, 1.08f },
    { "Cowbell", false, 7, 89.0f, 0.10f, 0.65f },
    { "Rim", false, 19, 96.0f, 0.08f, 0.47f },
    { "Shaker", true, 7, 105.0f, 0.30f, 0.58f },
  };

  struct Options {
    int style = kLead;
    int drum = 0;
    int scale = 0;
    float bright = 0.5f;
    float motion = 0.5f;
    float dirt = 0.3f;
    float space = 0.3f;
    float complexity = 0.5f;
    float variation = 0.25f;
    std::array<bool, kNumSections> locked {};
  };

  inline json makeWave(std::mt19937& random, float brightness, float dirt, bool noise) {
    json frames = json::array();
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    for (int frame = 0; frame < 2; ++frame) {
      std::array<float, vital::WaveFrame::kWaveformSize> samples {};
      if (noise) {
        for (float& sample : samples)
          sample = 2.0f * unit(random) - 1.0f;
      } else {
        const int harmonics = 3 + int(24.0f * brightness);
        for (int harmonic = 1; harmonic <= harmonics; ++harmonic) {
          const float phase = harmonic == 1 ? 0.0f : unit(random) * 2.0f * vital::kPi;
          const float falloff = std::pow(float(harmonic), 1.9f - brightness - 0.15f * frame);
          const float gain = harmonic == 1 ? 1.0f : (0.22f + 0.6f * dirt) * (0.4f + unit(random)) / falloff;
          const float step = 2.0f * vital::kPi * harmonic / float(samples.size());
          for (size_t i = 0; i < samples.size(); ++i)
            samples[i] += gain * std::sin(step * i + phase);
        }
      }
      frames.push_back({ { "position", frame * 16 },
                         { "wave_data", Base64::toBase64(samples.data(), sizeof(samples)).toStdString() } });
    }
    json component { { "type", "Wave Source" }, { "interpolation_style", 1 }, { "keyframes", std::move(frames) } };
    return { { "name", noise ? "Random Noise" : "Random Harmonics" },
             { "version", ProjectInfo::versionString }, { "full_normalize", true },
             { "remove_all_dc", true },
             { "groups", json::array({ { { "components", json::array({ std::move(component) }) } } }) } };
  }

  inline json generate(json state, const Options& options, bool vary, uint32_t seed) {
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    json& settings = state.at("settings");
    auto between = [&](float low, float high) { return low + (high - low) * unit(random); };
    auto set = [&](const std::string& key, float value) {
      auto entry = settings.find(key);
      if (entry == settings.end() || !entry->is_number())
        return;
      const auto& details = vital::Parameters::getDetails(key);
      (*entry) = juce::jlimit(details.min, details.max, value);
    };
    auto change = [&](const std::string& key, float target, float step) {
      if (vary)
        target = settings.value(key, target) + between(-step, step) * options.variation;
      set(key, target);
    };
    const auto& locked = options.locked;
    const bool pad = options.style == kPad;
    const bool bass = options.style == kBass;
    const bool percussion = options.style == kPercussion;
    const bool short_note = percussion || options.style == kKeys || options.style == kSequence;
    const auto& drum = kDrumProfiles[options.drum];
    const bool texture = percussion && drum.noise;
    const int layers = options.complexity >= 0.35f && !percussion ? (options.complexity > 0.8f ? 3 : 2) : 1;
    if (!locked[kOscillators]) {
      if (!vary) {
        const unsigned int oscillator_bits = (1u << vital::kNumOscillators) - 1u;
        const unsigned int mask = unsigned(std::max(0, settings.value("voice_rack_slots", 0)));
        set("voice_rack_slots", float(mask & ~oscillator_bits));
        for (int i = 0; i < vital::kNumSamplers; ++i)
          set(vital::sampleControlPrefix(i) + "on", 0.0f);
        for (int i = 0; i < vital::kNumSoundFonts; ++i)
          set(vital::soundFontControlPrefix(i) + "on", 0.0f);
      }
      auto& tables = settings.at("wavetables");
      for (int i = 0; i < vital::kNumOscillators; ++i) {
        const std::string osc = "osc_" + std::to_string(i + 1) + "_";
        if (!vary) {
          set(osc + "on", i < layers);
          if (i >= layers)
            continue;
          tables.at(i) = makeWave(random, bass ? options.bright * 0.55f : options.bright, options.dirt, texture);
          set(osc + "transpose", percussion ? drum.transpose : i == 2 ? 12 : 0);
          set(osc + "transpose_quantize", 0.0f);
          set(osc + "tune", 0.0f);
          set(osc + "phase_distortion_type", 0.0f);
          set(osc + "spectral_morph_type", 0.0f);
          set(osc + "midi_track", 1.0f);
          set(osc + "stack_style", 0.0f);
          set(osc + "unison_voices", (pad || (options.style == kLead && options.complexity > 0.6f)) ? 3 : 1);
          if (!locked[kFilters])
            set(osc + "destination", vital::constants::kFilter1);
        } else if (settings.value(osc + "on", 0.0f) < 0.5f) {
          continue;
        }
        change(osc + "level", i == 0 ? between(0.51f, 0.66f) : between(0.22f, 0.35f), 0.13f);
        change(osc + "pan", i == 0 || bass ? 0.0f : between(-0.45f, 0.45f), 0.25f);
        change(osc + "unison_detune", between(1.0f, 1.7f + 3.0f * options.motion), 1.4f);
        change(osc + "wave_frame", between(0.0f, 16.0f), 24.0f);
      }
    }
    if (!locked[kFilters]) {
      if (!vary) {
        for (int i = 1; i <= vital::kNumFilters; ++i)
          set("filter_" + std::to_string(i) + "_on", i == 1);
        set("filter_1_model", 0.0f);
        set("filter_1_style", 0.0f);
        set("filter_1_blend", texture ? 2.0f : 0.0f);
        set("filter_1_keytrack", 0.28f);
        set("filter_1_mix", 1.0f);
        set("filter_1_filter_input", 0.0f);
      }
      change("filter_1_cutoff", (percussion ? drum.cutoff : bass ? 54.0f : 69.0f) +
             (percussion ? 12.0f : 28.0f) * options.bright + between(-6.0f, 6.0f), 20.0f);
      change("filter_1_resonance", between(0.11f, 0.24f + 0.3f * options.motion), 0.24f);
      change("filter_1_drive", between(0.0f, 9.0f * options.dirt), 5.0f);
    }
    if (!locked[kEnvelopes]) {
      if (!vary) {
        set("env_1_delay", 0.0f);
        set("env_1_hold", 0.0f);
        set("env_1_attack_power", 0.0f);
        set("env_1_decay_power", -2.0f);
      }
      change("env_1_attack", pad ? between(0.75f, 1.15f) : percussion ? drum.attack : between(0.17f, 0.36f), 0.25f);
      change("env_1_decay", percussion ? drum.decay * between(0.87f, 1.11f) :
             short_note ? between(0.69f, 0.88f) : between(0.79f, 1.12f), 0.29f);
      change("env_1_sustain", percussion ? 0.0f : short_note ? between(0.04f, 0.26f) :
             between(0.56f, 0.98f), 0.28f);
      change("env_1_release", percussion ? 0.4f : pad ? between(0.85f, 1.12f) :
             between(0.52f, 0.78f), 0.2f);
    }
    if (!locked[kLfos]) {
      if (!vary) {
        LineGenerator shape(vital::WaveFrame::kWaveformSize);
        shape.initTriangle();
        settings.at("lfos").at(0) = shape.stateToJson();
        set("lfo_1_sync", 0.0f);
        set("lfo_1_delay_time", 0.0f);
      }
      const float motion_bias = options.style == kSfx ? 2.0f : 0.0f;
      change("lfo_1_frequency", motion_bias + between(-2.8f, -1.0f + 4.0f * options.motion), 2.0f);
      change("lfo_1_stereo", 0.3f * options.space, 0.35f);
    }
    if (!locked[kMatrix]) {
      if (!vary) {
        const std::string destination = locked[kOscillators] ? "filter_1_cutoff" : "osc_1_wave_frame";
        settings["modulations"] = options.motion > 0.05f && (!locked[kOscillators] || !locked[kFilters]) ?
            json::array({ { { "source", "lfo_1" }, { "destination", destination } } }) : json::array();
        set("modulation_1_bipolar", 0.0f);
        set("modulation_1_bypass", 0.0f);
        set("modulation_1_stereo", 0.0f);
        set("modulation_1_power", 0.0f);
        set("arp_1_on", options.style == kSequence);
        set("chord_1_on", 0.0f);
        set("scale_1_on", options.style == kSequence && options.scale > 0);
        if (options.style == kSequence) {
          // Relative pitch classes for triad, major, natural minor, and major pentatonic.
          static constexpr int kMasks[] = { 0x091, 0xAB5, 0x5AD, 0x295 };
          for (int i = 0; i < 12; ++i)
            set("arp_1_note_" + std::to_string(i), (kMasks[options.scale] >> i) & 1);
          static constexpr int kScaleTypes[] = { 0, 1, 2, 8 };
          if (options.scale > 0)
            set("scale_1_type", float(kScaleTypes[options.scale]));
          set("scale_1_root", 0.0f);
          set("arp_1_octaves", options.complexity > 0.6f ? 1.0f : 0.0f);
          set("arp_1_sync", 1.0f);
          set("arp_1_tempo", options.motion > 0.7f ? 9.0f : 10.0f);
          set("arp_1_gate", between(0.38f, 0.75f));
        }
      }
      change("modulation_1_amount", (locked[kOscillators] ? 0.1f : 0.054f) * options.motion, 0.19f);
    }
    if (!locked[kEffects]) {
      using namespace vital::constants;
      if (!vary) {
        for (int i = 0; i < kMaxEffectSlots; ++i)
          set(effectSlotControlName(i), 0.0f);
        set("effect_chain_bypass", 0.0f);
        set("effect_chain_mix", 1.0f);
        int slot = 0;
        if (options.dirt > 0.08f) {
          set(effectSlotControlName(slot++), float(effectSlotId(kWaveDrive, 0)));
          set("drivefx_on", 1.0f);
          set("drivefx_shape", 0.0f);
        }
        if (options.space > 0.08f) {
          set(effectSlotControlName(slot), float(effectSlotId(kReverb, 0)));
          set("reverb_on", 1.0f);
        }
      }
      change("drivefx_drive", 3.0f + 12.0f * options.dirt, 8.0f);
      change("drivefx_mix", 0.52f * options.dirt, 0.32f);
      change("reverb_dry_wet", (percussion || bass ? 0.19f : 0.45f) * options.space, 0.32f);
    }
    const char* name = vary ? "Variation" : percussion ? drum.name : kStyleNames[options.style];
    state["preset_name"] = std::string(name) + " " +
                           std::to_string(seed % 10000);
    if (!vary) {
      state["preset_style"] = kStyleNames[options.style];
      state["author"] = "";
      state["comments"] = "";
    }
    return state;
  }
}
