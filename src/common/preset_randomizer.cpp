// GPL-3.0-or-later. See roll/README.md for the source revision.
#include "preset_randomizer.h"
#include "sound_engine.h"
#include <unordered_map>
#include <set>
#include <algorithm>
#include <cmath>
#include <complex>
#include <random>
#include <regex>
#include <numeric>
#include <functional>

// A private synth isolates offline notes, release tails and parameter changes
// from the playing DAW instance. Feed it chunks at the engine block limit.
class RollHost : public HeadlessSynth {
 public:
  RollHost() : HeadlessSynth(false) {
    getEngine()->setSampleRate(48000);
    getEngine()->setBpm(120.0);
  }
  bool isLoaded() const { return true; }
  RollHost* processor() { return this; }
  bool applyPreset(const json& preset) {
    if (!loadFromJson(preset)) return false;
    processModulationChanges();
    getEngine()->updateAllModulationSwitches();
    return true;
  }
  bool applyPresetVerified(const json& preset) { return applyPreset(preset); }
  void reset() { getEngine()->allSoundsOff(); elapsed_ = 0; }
  void processBlock(juce::AudioBuffer<float>& block, juce::MidiBuffer& midi) {
    auto* engine = getEngine();
    int start = 0;
    auto render = [&](int end) {
      while (start < end) {
        int n = std::min(128, end - start);
        engine->correctToTime(double(elapsed_) / 48000);
        engine->process(n);
        const auto* samples = engine->output()->buffer;
        for (int ch = 0; ch < 2; ++ch) {
          auto* dest = block.getWritePointer(ch, start);
          for (int i = 0; i < n; ++i) dest[i] = samples[i][ch];
        }
        start += n;
        elapsed_ += n;
      }
    };
    juce::MidiBuffer::Iterator it(midi);
    juce::MidiMessage msg;
    int pos = 0;
    while (it.getNextEvent(msg,pos)) {
      render(std::min(pos,block.getNumSamples()));
      if (msg.isNoteOn()) engine->noteOn(msg.getNoteNumber(),msg.getFloatVelocity(),0,0);
      if (msg.isNoteOff()) engine->noteOff(msg.getNoteNumber(),0.5f,0,0);
    }
    render(block.getNumSamples());
  }
 private:
  int elapsed_ = 0;
};

#include "roll/Schema.inc"
#include "roll/Axes.inc"
#include "roll/Archetypes.inc"
#include "roll/Drums.inc"
#include "roll/SampleFactory.inc"
#include "roll/WavetableFactory.inc"
#include "roll/Loudness.inc"
#include "roll/Generator.inc"
#include "roll/Audition.inc"
#include "roll/Screen.inc"

namespace preset_randomizer {
  std::vector<std::string> styles() { return gen::Generator::styles(); }
  std::vector<std::string> drumsList() {
    std::vector<std::string> names;
    for (auto& kind : drums::all()) names.emplace_back(kind.name);
    return names;
  }
  std::vector<std::pair<std::string, int>> scales() { return gen::sequenceScaleMenu(); }
  std::array<float,5> defaults(const std::string& style) {
    auto d = archetype::defaultSlidersFor(style);
    return { d.bright,d.move,d.dirt,d.space,d.complexity };
  }

  json roll(const json& current, const Options& o, bool vary, uint32_t& seed,
            const std::atomic<bool>& cancelled, std::string& reason) {
    RollHost host;
    gen::Generator generator;
    const auto init = host.captureRandomizerPreset();
    generator.setInitPreset(init);
    gen::Request r;
    r.style = o.style;
    r.sliders = { {"bright",o.bright}, {"move",o.motion}, {"dirt",o.dirt},
                  {"space",o.space}, {"complexity",o.complexity} };
    if (current.is_object()) r.keepFrom = &current;
    r.name = "AURIXON " + o.style;
    if (vary) {
      r.base = &current;
      r.amount = o.variation;
      r.varySections = { schema::Section::filter, schema::Section::env };
    }
    for (int i=0; i<kNumSections; ++i)
      if (o.locked[i]) r.locks.insert(schema::Section(i));
    for (int attempt=0; attempt<8 && !cancelled.load(); ++attempt) {
      r.seed = seed + attempt;
      std::mt19937 rng(r.seed);
      auto draw = [&](const std::vector<int>& choices) {
        return choices.empty() ? -1 : choices[rng() % choices.size()];
      };
      r.scale = draw(o.scales);
      r.drumKind = draw(o.drums);
      auto result = generator.roll(r);
      if (!result.ok) { reason = result.error; continue; }
      auto& settings = result.preset["settings"];
      // For a fresh patch let the existing import path rebuild the rack from
      // the nine switches. On Vary and FX lock retain all custom rack slots.
      if (!vary && !r.locks.count(schema::Section::fx)) {
        for (int i=0; i<vital::constants::kMaxEffectSlots; ++i)
          settings.erase(vital::constants::effectSlotControlName(i));
      }
      if (!vary && !r.locks.count(schema::Section::osc)) {
        settings["voice_rack_slots"] = 0;
        // The generator creates three tables. Clear any edits in OSC4/5 too.
        auto& tables = settings["wavetables"];
        const auto& initial = init.at("settings").at("wavetables");
        while (tables.size() < initial.size()) tables.push_back(initial.at(tables.size()));
      }
      if (!r.locks.empty() && current.is_object() && current.count("settings")) {
        const auto& old = current.at("settings");
        const auto locked = gen::Generator::lockedPart(r.locks,old);
        for (auto it = locked.begin(); it != locked.end(); ++it) settings[it.key()] = it.value();
      }
      audition::Measurement measurement;
      const auto verdict = screen::judge(host,48000,512,result,o.style,o.complexity,measurement);
      if (verdict.passed) { seed = result.seed; return std::move(result.preset); }
      reason = verdict.why;
    }
    return nullptr;
  }
}

namespace juce {
  bool testAurixonRoll(const String& style) {
    using namespace preset_randomizer;
    try {
      auto choices = styles();
      if (std::find(choices.begin(),choices.end(),style.toStdString()) == choices.end()) return false;
      Options o {};
      o.style = style.toStdString();
      const auto d = defaults(o.style);
      o.bright=d[0]; o.motion=d[1]; o.dirt=d[2]; o.space=d[3]; o.complexity=d[4]; o.variation=0.25f;
      uint32_t seed = 1234;
      std::atomic<bool> cancel { false };
      std::string why;
      auto patch = roll(nullptr,o,false,seed,cancel,why);
      if (patch.is_null()) { fprintf(stderr,"%s\n",why.c_str()); return false; }
      fprintf(stderr,"%s seed %u passed\n",o.style.c_str(),seed);
      return true;
    } catch (const std::exception& e) { fprintf(stderr,"%s\n",e.what()); return false; }
  }
}
