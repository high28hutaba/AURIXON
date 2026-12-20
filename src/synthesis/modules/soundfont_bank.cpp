#include "soundfont_module.h"
#include <tuple>

#include "../../../third_party/SFZero/sfzero/RIFF.h"
#include "../../../third_party/SFZero/sfzero/SF2.h"
#include "../../../third_party/SFZero/sfzero/SF2Sound.h"
#include "../../../third_party/SFZero/sfzero/SFZSample.h"

namespace vital {
  namespace {
    float estimateProgramGain(const SoundFontProgram& program) {
      std::vector<float> levels;
      float peak = 0.0f;
      for (const auto& region : program.regions) {
        constexpr int probe_size = 256;
        double power = 0.0;
        for (int i = 0; i < probe_size; ++i) {
          const int position = region.start + int((region.end - region.start - 1) * (i / double(probe_size)));
          const float left = region.left[position] * region.volume;
          const float right = region.right[position] * region.volume;
          power += (left * left + right * right) * 0.5;
          peak = std::max(peak, std::max(std::abs(left), std::abs(right)));
        }
        const float rms = static_cast<float>(std::sqrt(power / probe_size));
        if (rms > 0.0001f)
          levels.push_back(rms);
      }
      if (levels.empty())
        return 1.0f;
      auto middle = levels.begin() + levels.size() / 2;
      std::nth_element(levels.begin(), middle, levels.end());
      return juce::jlimit(0.125f, 8.0f, std::min(0.125f / *middle, 0.9f / peak));
    }
  }

  juce::StringArray SoundFontBank::programNames() const {
    juce::StringArray names;
    for (const auto& program : programs)
      names.add(program.name);
    return names;
  }

  juce::StringArray SoundFontBank::readProgramNames(const juce::File& file, juce::String& error) {
    if (file.existsAsFile() && file.hasFileExtension("sfz"))
      return { file.getFileNameWithoutExtension() };

    juce::StringArray names;
    error = "No SoundFont programs were found.";
    auto stream = file.createInputStream();
    if (!stream || !file.hasFileExtension("sf2") || stream->getTotalLength() < 12)
      return names;

    sfzero::RIFFChunk riff;
    riff.readFrom(stream.get());
    if (riff.type != sfzero::RIFFChunk::RIFF || !FourCCEquals(riff.id, "sfbk") ||
        riff.end() > stream->getTotalLength())
      return names;

    while (stream->getPosition() + 8 <= riff.end()) {
      sfzero::RIFFChunk list;
      list.readFrom(stream.get());
      if (list.start > list.end() || list.end() > riff.end())
        break;
      if (list.type != sfzero::RIFFChunk::LIST || !FourCCEquals(list.id, "pdta")) {
        list.seekAfter(stream.get());
        continue;
      }
      while (stream->getPosition() + 8 <= list.end()) {
        sfzero::RIFFChunk chunk;
        chunk.readFrom(stream.get());
        if (chunk.start > chunk.end() || chunk.end() > list.end())
          break;
        if (!FourCCEquals(chunk.id, "phdr")) {
          chunk.seekAfter(stream.get());
          continue;
        }
        constexpr int size = sfzero::SF2::phdr::sizeInFile;
        const auto count = chunk.size / size;
        if (chunk.size % size || count < 2 || count > 65536)
          return names;
        std::vector<sfzero::SF2::phdr> entries(count - 1);
        for (auto& entry : entries)
          entry.readFrom(stream.get());
        std::stable_sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) {
          return std::tie(left.bank, left.preset) < std::tie(right.bank, right.preset);
        });
        for (const auto& entry : entries) {
          juce::String name;
          if (entry.bank != 0)
            name << int(entry.bank) << "/";
          name << int(entry.preset) << ": " << juce::String::fromUTF8(entry.presetName, 20);
          names.add(name);
        }
        error.clear();
        return names;
      }
      break;
    }
    return names;
  }

  std::shared_ptr<const SoundFontBank> SoundFontBank::load(const juce::File& file, juce::String& error) {
    const bool sf2 = file.hasFileExtension("sf2");
    if (!file.existsAsFile() || (!sf2 && !file.hasFileExtension("sfz"))) {
      error = "Choose an existing SF2 or SFZ file.";
      return {};
    }

    std::shared_ptr<sfzero::Sound> sound;
    if (sf2)
      sound = std::make_shared<sfzero::SF2Sound>(file);
    else
      sound = std::make_shared<sfzero::Sound>(file);
    sound->loadRegions();
    if ((sf2 && sound->numSubsounds() == 0) || (!sf2 && sound->getNumRegions() == 0)) {
      error = sound->getErrors().isEmpty() ? "No instruments were found." : sound->getErrors()[0];
      return {};
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    sound->loadSamples(&formats);
    auto bank = std::make_shared<SoundFontBank>();
    bank->file = file;
    bank->sample_storage = sound;
    bool playable = false;
    for (int instrument = 0; instrument < std::max(1, sound->numSubsounds()); ++instrument) {
      if (sf2)
        sound->useSubsound(instrument);

      bank->programs.emplace_back();
      auto& program = bank->programs.back();
      program.name = sf2 ? sound->subsoundName(instrument) : file.getFileNameWithoutExtension();
      for (auto* source : sound->getRegions()) {
        auto* sample = source->sample;
        auto* buffer = sample ? sample->getBuffer() : nullptr;
        if (!buffer || buffer->getNumChannels() == 0 || sample->getSampleRate() <= 0.0)
          continue;
        const int length = static_cast<int>(std::min<juce::uint64>(sample->getSampleLength(),
                                                                   buffer->getNumSamples()));
        if (length <= 0 || source->offset < 0 || source->offset >= length || source->negative_end)
          continue;

        SoundFontRegion region;
        region.left = buffer->getReadPointer(0);
        region.right = buffer->getReadPointer(std::min(1, buffer->getNumChannels() - 1));
        region.start = static_cast<int>(source->offset);
        region.end = source->end > 0 && source->end < length ? static_cast<int>(source->end) + 1 : length;
        if (region.end <= region.start)
          continue;
        region.low_key = std::max(0, source->lokey);
        region.high_key = std::min(127, source->hikey);
        region.low_velocity = source->lovel;
        region.high_velocity = source->hivel;
        region.sample_rate = static_cast<float>(sample->getSampleRate());
        region.root = static_cast<float>(source->pitch_keycenter);
        region.transpose = source->transpose + 0.01f * source->tune;
        region.keytrack = 0.01f * source->pitch_keytrack;
        region.volume = juce::Decibels::decibelsToGain(juce::jlimit(-100.0f, 24.0f, source->volume));
        region.pan = juce::jlimit(-1.0f, 1.0f, 0.01f * source->pan);
        region.velocity_sensitivity = 0.01f * source->amp_veltrack;
        region.delay = std::max(0.0f, source->ampeg.delay);
        region.attack = std::max(0.0f, source->ampeg.attack);
        region.hold = std::max(0.0f, source->ampeg.hold);
        region.decay = std::max(0.0f, source->ampeg.decay);
        region.sustain = juce::jlimit(0.0f, 1.0f, 0.01f * source->ampeg.sustain);
        region.release = std::max(0.002f, source->ampeg.release);
        region.release_trigger = source->trigger == sfzero::Region::release;
        region.one_shot = source->loop_mode == sfzero::Region::one_shot || region.release_trigger;
        region.sustain_loop = source->loop_mode == sfzero::Region::loop_sustain;
        if (source->loop_mode == sfzero::Region::loop_continuous || region.sustain_loop ||
            source->loop_mode == sfzero::Region::sample_loop) {
          const auto start = source->loop_end > 0 ? source->loop_start : static_cast<juce::int64>(sample->getLoopStart());
          const auto end = source->loop_end > 0 ? source->loop_end : static_cast<juce::int64>(sample->getLoopEnd());
          if (start >= region.start && end > start && end < region.end) {
            region.loop_start = static_cast<int>(start);
            region.loop_end = static_cast<int>(end) + 1;
          }
        }
        if (region.low_key > region.high_key)
          continue;
        const size_t region_index = program.regions.size();
        program.regions.push_back(region);
        for (int key = region.low_key; key <= region.high_key; ++key)
          program.keys[key].push_back(region_index);
        playable = true;
      }
      program.auto_gain = estimateProgramGain(program);
    }
    if (!playable) {
      error = sound->getErrors().isEmpty() ? "No playable samples were found." : sound->getErrors()[0];
      return {};
    }
    return bank;
  }
}
