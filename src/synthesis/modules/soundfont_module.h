#pragma once

#include "synth_module.h"
#include <array>
#include <memory>
#include <vector>

namespace vital {
  struct SoundFontRegion {
    const float* left = nullptr;
    const float* right = nullptr;
    int start = 0;
    int end = 0;
    int loop_start = 0;
    int loop_end = 0;
    int low_key = 0;
    int high_key = 127;
    int low_velocity = 1;
    int high_velocity = 127;
    float sample_rate = 0.0f;
    float root = 60.0f;
    float transpose = 0.0f;
    float keytrack = 1.0f;
    float volume = 1.0f;
    float pan = 0.0f;
    float velocity_sensitivity = 1.0f;
    float delay = 0.0f;
    float attack = 0.0f;
    float hold = 0.0f;
    float decay = 0.0f;
    float sustain = 1.0f;
    float release = 0.01f;
    bool release_trigger = false;
    bool one_shot = false;
    bool sustain_loop = false;
  };

  struct SoundFontProgram {
    juce::String name;
    float auto_gain = 1.0f;
    std::vector<SoundFontRegion> regions;
    std::array<std::vector<size_t>, 128> keys;
  };

  struct SoundFontBank {
    juce::File file;
    std::shared_ptr<const void> sample_storage;
    std::vector<SoundFontProgram> programs;

    juce::StringArray programNames() const;
    static juce::StringArray readProgramNames(const juce::File& file, juce::String& error);
    static std::shared_ptr<const SoundFontBank> load(const juce::File& file, juce::String& error);
  };

  class SoundFontModule : public SynthModule {
    public:
      enum { kEvent, kMidi, kKey, kVelocity, kActiveVoices, kNumInputs };
      enum { kRaw, kLevelled, kPlayhead, kNumOutputs };

      explicit SoundFontModule(int index);
      unsigned getPlayhead() const {
        const auto current = playhead_->load(std::memory_order_relaxed);
        const auto elapsed = juce::Time::getMillisecondCounter() - juce::uint32(current >> 32);
        return elapsed <= 120 ? unsigned(current) : unsigned(current) & 0xffff0000u;
      }
      void init() override;
      void process(int num_samples) override;
      Processor* clone() const override { return new SoundFontModule(*this); }

      void setBank(std::shared_ptr<const SoundFontBank> bank);
      std::shared_ptr<const SoundFontBank> getBank() const;
      bool isOn() const { return on_->value() != 0.0f; }

    private:
      static constexpr int kMaxLayers = 64;
      struct Layer {
        const SoundFontRegion* region = nullptr;
        double position = 0.0;
        float time = 0.0f;
        float release_time = -1.0f;
        float release_level = 0.0f;
        float gain_left = 0.0f;
        float gain_right = 0.0f;
        double grain_old = 0.0;
        double grain_new = 0.0;
        double old_step = 0.0;
        double new_step = 0.0;
        float grain_phase = 0.0f;
        bool grains_active = false;
        bool scanning = false;
        int direction = 1;
      };
      struct Note {
        std::array<Layer, kMaxLayers> layers {};
        int count = 0;
        int key = -1;
        int velocity = 0;
      };

      static float envelope(const Layer& layer);
      bool scansPosition(int lane) const;
      void addLayers(Note& note, const SoundFontProgram& program, bool release);
      void render(Note& note, int from, int to, int lane, poly_float* samples, float pitch);
      void publishPlayhead(const Note& note);

      std::shared_ptr<std::shared_ptr<const SoundFontBank>> bank_;
      std::weak_ptr<const SoundFontBank> active_bank_;
      std::shared_ptr<std::atomic<juce::uint64>> playhead_;
      std::string prefix_;
      uint32_t random_state_ = 0x9e3779b9u;
      std::array<Note, poly_float::kSize / 2> notes_ {};
      // All voice clones write into the same output buffers.
      std::shared_ptr<bool> outputs_dirty_ = std::make_shared<bool>(true);
      int active_program_ = -1;
      Value* on_ = nullptr;
      Value* program_ = nullptr;
      Value* auto_level_ = nullptr;
      Value* transpose_quantize_ = nullptr;
      Value* fixed_key_ = nullptr;
      Value* keytrack_ = nullptr;
      Value* formant_ = nullptr;
      Value* random_ = nullptr;
      Value* loop_ = nullptr;
      Value* bounce_ = nullptr;
      Output* position_ = nullptr;
      Output* position_assigned_ = nullptr;
      Output* transpose_ = nullptr;
      Output* tune_ = nullptr;
      Output* level_ = nullptr;
      Output* pan_ = nullptr;
      Output* trim_ = nullptr;
  };
}
