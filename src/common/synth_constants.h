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

#pragma once

#include "value.h"

#include <array>
#include <string>

namespace vital {

  constexpr int kNumLfos = 8;
  constexpr int kNumOscillators = 5;
      constexpr int kNumNotes = 12;
  constexpr int kNumOscillatorWaveFrames = 257;
  constexpr int kNumEnvelopes = 6;
  constexpr int kNumRandomLfos = 4;
  constexpr int kNumMacros = 8;
  constexpr int kNumFilters = 4;
  constexpr int kLegacyNumSamplers = 3;
  constexpr int kNumSamplers = 5;
  constexpr int kNumSoundFonts = 5;
  constexpr int kSoundFontSourceIndex = kNumOscillators + kNumSamplers;

  inline std::string voiceFilterInputControl(int destination, int source) {
    std::string control = "filter_" + std::to_string(destination + 1) + "_filter_input";
    if (destination >= 2 || source >= 2)
      control += "_" + std::to_string(source + 1);
    return control;
  }

  struct VoiceFilterRouting {
    std::array<unsigned int, kNumFilters> inputs {};

    bool connect(int destination, int source) {
      if (destination == source)
        return false;

      // If the proposed source already depends on the destination, adding
      // this input would create an audio feedback loop.
      unsigned int dependencies = inputs[source];
      for (int depth = 0; depth < kNumFilters; ++depth) {
        if (dependencies & (1u << destination))
          return false;

        unsigned int next = dependencies;
        for (int filter = 0; filter < kNumFilters; ++filter) {
          if (dependencies & (1u << filter))
            next |= inputs[filter];
        }
        if (next == dependencies)
          break;
        dependencies = next;
      }

      inputs[destination] |= 1u << source;
      return true;
    }
  };

  inline std::string sampleControlPrefix(int slot) {
    return slot == 0 ? "sample_" : "sample_" + std::to_string(slot + 1) + "_";
  }
  inline std::string soundFontControlPrefix(int slot) {
    return slot == 0 ? "soundfont_" : "soundfont_" + std::to_string(slot + 1) + "_";
  }
  constexpr int kNumFormants = 4;
  constexpr int kNumChannels = 2;
  constexpr int kMaxPolyphony = 33;
  struct WaveformPlayheads {
    std::array<float, kMaxPolyphony> positions {};
    int count = 0;
  };
  constexpr int kMaxActivePolyphony = 32;
  constexpr int kLfoDataResolution = 2048;
  constexpr int kMaxModulationConnections = 64;

  // Effects can sit in the chain twice. The second copy owns a full parameter
  // set under a numbered name: "chorus_voices" -> "chorus_2_voices". The insert
  // happens after the first token, and applying it twice is a no-op so every
  // create path can map its name without tracking who already did.
  inline std::string controlInstanceName(const std::string& name, int instance) {
    if (instance <= 0)
      return name;

    std::string token = std::to_string(instance + 1);
    size_t split = name.find('_');
    // A bare prefix ("chorus") is handed to createTempoSyncSwitch, which appends
    // the tail itself, so the number has to go on the end.
    if (split == std::string::npos)
      return name + "_" + token;

    // "filter_fx" is one name, not a filter with an fx tail.
    size_t token_start = split + 1;
    if (name.compare(0, 10, "filter_fx_") == 0)
      token_start = 10;

    if (name.compare(token_start, token.size(), token) == 0) {
      size_t after = token_start + token.size();
      if (after == name.size() || name[after] == '_')
        return name;
    }

    return name.substr(0, token_start) + token + "_" + name.substr(token_start);
  }

  constexpr int kOscilloscopeMemorySampleRate = 22000;
  constexpr int kOscilloscopeMemoryResolution = 512;
  constexpr int kAudioMemorySamples = 1 << 15;
  constexpr int kDefaultWindowWidth = 1400;
  constexpr int kDefaultWindowHeight = 820;
  constexpr int kMinWindowWidth = 350;
  constexpr int kMinWindowHeight = 205;

  constexpr int kDefaultKeyboardOffset = 48;
  constexpr wchar_t kDefaultKeyboardOctaveUp = 'x';
  constexpr wchar_t kDefaultKeyboardOctaveDown = 'z';
  const std::wstring kDefaultKeyboard = L"awsedftgyhujkolp;'";

  // AURIXON uses its own extensions and folders. The legacy Vital extensions stay
  // readable so every existing .vital / .vitalbank keeps loading.
  const std::string kPluginName = "AURIXON";
  const std::string kPresetExtension = "aurixon";
  const std::string kLegacyPresetExtension = "vital";
  const std::string kPresetExtensionsList =
      "*." + kPresetExtension + ";*." + kLegacyPresetExtension;

  const std::string kWavetableExtension = "aurixontable";
  const std::string kLegacyWavetableExtension = "vitaltable";
  const std::string kWavetableExtensionsList =
      "*." + kWavetableExtension + ";*." + kLegacyWavetableExtension + ";*.wav;*.flac";

  const std::string kSampleExtensionsList = "*.wav;*.flac";

  const std::string kSkinExtension = "aurixonskin";
  const std::string kLegacySkinExtension = "vitalskin";
  // .vitaltheme is the palette-indirection skin shipped by later Vital builds.
  // Skin::stringToState folds it down to the flat 1.0.6 form on load.
  const std::string kThemeExtension = "vitaltheme";
  const std::string kSkinExtensionsList =
      "*." + kSkinExtension + ";*." + kLegacySkinExtension + ";*." + kThemeExtension;

  const std::string kLfoExtension = "aurixonlfo";
  const std::string kLegacyLfoExtension = "vitallfo";
  const std::string kLfoExtensionsList =
      "*." + kLfoExtension + ";*." + kLegacyLfoExtension;

  const std::string kBankExtension = "aurixonbank";
  const std::string kLegacyBankExtension = "vitalbank";
  const std::string kBankExtensionsList =
      "*." + kBankExtension + ";*." + kLegacyBankExtension;

  namespace constants {
    enum SourceDestination {
      kFilter1,
      kFilter2,
      kDualFilters,
      kEffects,
      kDirectOut,
      kNumSourceDestinations
    };

    static SourceDestination toggleFilter1(SourceDestination current_destination, bool on) {
      if (on) {
        if (current_destination == vital::constants::kFilter2)
          return vital::constants::kDualFilters;
        else
          return vital::constants::kFilter1;
      }
      else if (current_destination == vital::constants::kDualFilters)
        return vital::constants::kFilter2;
      else if (current_destination == vital::constants::kFilter1)
        return vital::constants::kEffects;

      return current_destination;
    }

    static SourceDestination toggleFilter2(SourceDestination current_destination, bool on) {
      if (on) {
        if (current_destination == vital::constants::kFilter1)
          return vital::constants::kDualFilters;
        else
          return vital::constants::kFilter2;
      }
      else if (current_destination == vital::constants::kDualFilters)
        return vital::constants::kFilter1;
      else if (current_destination == vital::constants::kFilter2)
        return vital::constants::kEffects;

      return current_destination;
    }

    enum Effect {
      kChorus,
      kCompressor,
      kDelay,
      kDistortion,
      kEq,
      kFilterFx,
      kFlanger,
      kPhaser,
      kReverb,
      kFrequencyShift,
      kColor,
      kGainPan,
      kWaveDrive,
      kLimiter,
      kGranular,
      kReverseReverb,
      kAllpassPhase,
      kNumEffects
    };

    // The rack keeps a fixed pool of instances per effect type. Host automation
    // needs the parameter list to be static, so the pool is allocated up front
    // and the chain is a list of stable slot IDs.
    constexpr int kMaxEffectInstances = 8;
    constexpr int kNumLegacyEffects = kFrequencyShift;
    constexpr int kMaxLegacyEffectSlots = kNumLegacyEffects * kMaxEffectInstances;
    constexpr int kNumExistingRackEffects = kLimiter - kNumLegacyEffects;
    constexpr int kPreLimiterEffectSlots = kLimiter * kMaxEffectInstances;
    constexpr int kFilter3Destination = kNumSourceDestinations + kNumLegacyEffects;
    constexpr int kFilter4Destination = kFilter3Destination + 1;
    constexpr int kNumVoiceDestinations = kFilter4Destination + 1;

    inline bool routesToVoiceFilter(int destination, int filter) {
      if (filter < 2)
        return destination == filter || destination == kDualFilters;
      return destination == kFilter3Destination + filter - 2;
    }

    inline int stepVoiceDestination(int destination, int filter_mask, int direction) {
      constexpr int choices[] = { kFilter1, kFilter2, kDualFilters, kFilter3Destination,
                                  kFilter4Destination, kEffects, kDirectOut };
      constexpr int required[] = { 1, 2, 3, 4, 8, 0, 0 };
      constexpr int count = sizeof(choices) / sizeof(choices[0]);
      int index = count - 1;
      for (int i = 0; i < count; ++i) {
        if (choices[i] == destination)
          index = i;
      }
      do {
        index = (index + direction + count) % count;
      } while ((filter_mask & required[index]) != required[index]);
      return choices[index];
    }

    inline int changeVoiceFilterRoute(int destination, int filter, bool on) {
      if (filter == 0)
        return toggleFilter1(static_cast<SourceDestination>(destination), on);
      if (filter == 1)
        return toggleFilter2(static_cast<SourceDestination>(destination), on);
      if (on)
        return kFilter3Destination + filter - 2;
      return routesToVoiceFilter(destination, filter) ? kEffects : destination;
    }

    constexpr int kMaxEffectSlots = kNumEffects * kMaxEffectInstances;

    // A slot id is 1-based so zero can mean "empty slot" in a stored chain.
    inline int effectSlotId(int type, int instance) {
      if (type < kNumLegacyEffects)
        return instance * kNumLegacyEffects + type + 1;
      if (type < kLimiter)
        return kMaxLegacyEffectSlots + instance * kNumExistingRackEffects + type - kNumLegacyEffects + 1;
      // Append each newer pool without renumbering any saved slot.
      return kPreLimiterEffectSlots + (type - kLimiter) * kMaxEffectInstances + instance + 1;
    }
    inline int effectSlotType(int slot_id) {
      if (slot_id <= kMaxLegacyEffectSlots)
        return (slot_id - 1) % kNumLegacyEffects;
      if (slot_id <= kPreLimiterEffectSlots)
        return kNumLegacyEffects + (slot_id - kMaxLegacyEffectSlots - 1) % kNumExistingRackEffects;
      return kLimiter + (slot_id - kPreLimiterEffectSlots - 1) / kMaxEffectInstances;
    }
    inline int effectSlotInstance(int slot_id) {
      if (slot_id <= kMaxLegacyEffectSlots)
        return (slot_id - 1) / kNumLegacyEffects;
      if (slot_id <= kPreLimiterEffectSlots)
        return (slot_id - kMaxLegacyEffectSlots - 1) / kNumExistingRackEffects;
      return (slot_id - kPreLimiterEffectSlots - 1) % kMaxEffectInstances;
    }
    inline std::string effectSlotControlName(int index) {
      return "effect_slot_" + std::to_string(index);
    }
    inline std::string effectCollapsedControlName(int index) {
      return "effect_collapsed_" + std::to_string(index);
    }
    inline bool isStructuralEffectControl(const std::string& name) {
      return name.compare(0, 12, "effect_slot_") == 0 ||
             name.compare(0, 17, "effect_collapsed_") == 0;
    }

    enum FilterModel {
      kAnalog,
      kDirty,
      kLadder,
      kDigital,
      kDiode,
      kFormant,
      kComb,
      kPhase,
      kNumFilterModels
    };

    enum RetriggerStyle {
      kFree,
      kRetrigger,
      kSyncToPlayHead,
      kNumRetriggerStyles,
    };

    constexpr int kNumSyncedFrequencyRatios = 13;
    constexpr vital::mono_float kSyncedFrequencyRatios[kNumSyncedFrequencyRatios] = {
      0.0f,
      1.0f / 128.0f,
      1.0f / 64.0f,
      1.0f / 32.0f,
      1.0f / 16.0f,
      1.0f / 8.0f,
      1.0f / 4.0f,
      1.0f / 2.0f,
      1.0f,
      2.0f,
      4.0f,
      8.0f,
      16.0f
    };

    const poly_float kLeftOne(1.0f, 0.0f);
    const poly_float kRightOne(0.0f, 1.0f);
    const poly_float kFirstVoiceOne(1.0f, 1.0f, 0.0f, 0.0f);
    const poly_float kSecondVoiceOne(0.0f, 0.0f, 1.0f, 1.0f);
    const poly_float kStereoSplit = kLeftOne - kRightOne;
    const poly_float kPolySqrt2 = kSqrt2;
    const poly_mask kFullMask = poly_float::equal(0.0f, 0.0f);
    const poly_mask kLeftMask = poly_float::equal(kLeftOne, 1.0f);
    const poly_mask kRightMask = poly_float::equal(kRightOne, 1.0f);
    const poly_mask kFirstMask = poly_float::equal(kFirstVoiceOne, 1.0f);
    const poly_mask kSecondMask = poly_float::equal(kSecondVoiceOne, 1.0f);

    const cr::Value kValueZero(0.0f);
    const cr::Value kValueOne(1.0f);
    const cr::Value kValueTwo(2.0f);
    const cr::Value kValueHalf(0.5f);
    const cr::Value kValueFifth(0.2f);
    const cr::Value kValueTenth(0.1f);
    const cr::Value kValuePi(kPi);
    const cr::Value kValue2Pi(2.0f * kPi);
    const cr::Value kValueSqrt2(kSqrt2);
    const cr::Value kValueNegOne(-1.0f);
  } // namespace constants
} // namespace vital
