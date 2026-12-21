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

#include "processor.h"
#include "rust_dsp.h"
#include "json/json.h"
#include "utils.h"

using json = nlohmann::json;

namespace vital {

  class Sample {
    public:
      static constexpr int kDefaultSampleLength = 44100;
      static constexpr int kUpsampleTimes = 1;
      static constexpr int kBufferSamples = 4;
      static constexpr int kMinSize = 4;

      struct Channel {
        std::unique_ptr<AurixonSampleBuffers, decltype(&aurixon_sample_buffers_destroy)>
            buffers { nullptr, aurixon_sample_buffers_destroy };
        const AurixonSampleLevel* levels = nullptr;
        std::size_t count = 0;

        void load(const mono_float* samples, int size) {
          buffers.reset(aurixon_sample_buffers_create(samples, size));
          levels = aurixon_sample_buffers_levels(buffers.get(), &count);
        }
      };

      struct SampleData {
        SampleData(int l, int sr, bool s) : length(l), sample_rate(sr), stereo(s) { }
        
        int length;
        int sample_rate;
        bool stereo;
        std::atomic<float> root_midi { -1.0f };
        Channel left;
        Channel right;

        JUCE_LEAK_DETECTOR(SampleData)
      };
    
      Sample();

      void loadSample(const mono_float* buffer, int size, int sample_rate);
      void loadSample(const mono_float* left_buffer, const mono_float* right_buffer, int size, int sample_rate);
      void setName(const std::string& name) { name_ = name; }
      std::string getName() const { return name_; }
      void setLastBrowsedFile(const std::string& path) { last_browsed_file_ = path; }
      std::string getLastBrowsedFile() const { return last_browsed_file_; }
      float detectRootNote();
      float getRootNote() const { return current_data_.load()->root_midi.load(); }
      float getActiveRootNote() const { return active_audio_data_.load()->root_midi.load(); }

      force_inline int originalLength() const { return current_data_.load()->length; }
      force_inline int upsampleLength() { return originalLength() * (1 << kUpsampleTimes); }
      force_inline int sampleRate() const { return current_data_.load()->sample_rate; }

      force_inline int activeLength() const { return active_audio_data_.load()->length * (1 << kUpsampleTimes); }
      force_inline int activeSampleRate() const { return active_audio_data_.load()->sample_rate; }

      force_inline const mono_float* buffer() const { return current_data_.load()->left.levels[kUpsampleTimes].play + 1; }
      void init();

      int getActiveIndex(mono_float delta) {
        int octaves = utils::ilog2(std::max<int>(delta, 1));
        return std::min(octaves, (int)active_audio_data_.load()->left.count - 1);
      }

      force_inline const mono_float* getActiveLeftBuffer(int index) {
        const Channel& channel = active_audio_data_.load()->left;
        VITAL_ASSERT(index >= 0 && index < channel.count);
        return channel.levels[index].play;
      }

      force_inline const mono_float* getActiveLeftLoopBuffer(int index) {
        const Channel& channel = active_audio_data_.load()->left;
        VITAL_ASSERT(index >= 0 && index < channel.count);
        return channel.levels[index].looping;
      }

      force_inline const mono_float* getActiveRightBuffer(int index) {
        const SampleData* data = active_audio_data_.load();
        const Channel& channel = data->stereo ? data->right : data->left;
        VITAL_ASSERT(index >= 0 && index < channel.count);
        return channel.levels[index].play;
      }

      force_inline const mono_float* getActiveRightLoopBuffer(int index) {
        const SampleData* data = active_audio_data_.load();
        const Channel& channel = data->stereo ? data->right : data->left;
        VITAL_ASSERT(index >= 0 && index < channel.count);
        return channel.levels[index].looping;
      }

      void markUsed() {
        SampleData* data;
        do {
          data = current_data_.load();
          active_audio_data_.store(data);
        } while (data != current_data_.load());
      }
      force_inline void markUnused() { active_audio_data_ = nullptr; }

      json stateToJson();
      void jsonToState(json data);

    protected:
      std::string name_;
      std::string last_browsed_file_;
      std::atomic<SampleData*> current_data_;
      std::atomic<SampleData*> active_audio_data_;
      std::unique_ptr<SampleData> data_;

      JUCE_LEAK_DETECTOR(Sample)
  };

  class SampleSource : public Processor {
    public:
      static constexpr mono_float kMaxTranspose = 96.0f;
      static constexpr mono_float kMinTranspose = -96.0f;
      static constexpr mono_float kMaxAmplitude = 1.41421356237f;

      enum {
        kReset,
        kMidi,
        kKeytrack,
        kLevel,
        kRandomPhase,
        kTranspose,
        kTransposeQuantize,
        kTune,
        kLoop,
        kBounce,
        kPan,
        kNoteCount,
        kPosition,
        kPositionAssigned,
        kFormant,
        kAutoRoot,
        kNumInputs
      };

      enum {
        kRaw,
        kLevelled,
        kNumOutputs
      };

      SampleSource();

      virtual void process(int num_samples) override;
      virtual Processor* clone() const override { return new SampleSource(*this); }
      Sample* getSample() { return sample_.get(); }
      force_inline Output* getPhaseOutput() const { return phase_output_.get(); }

    private:
      poly_float snapTranspose(poly_float input_midi, poly_float transpose, int quantize);

      poly_float pan_amplitude_;
      int transpose_quantize_;
      poly_float last_quantized_transpose_;
      poly_float phase_inc_;
      AurixonSampleLaneState lanes_[poly_float::kSize];
      bool was_scanning_ = false;
      bool was_formant_ = false;
      std::shared_ptr<cr::Output> phase_output_;
      utils::RandomGenerator random_generator_;

      std::shared_ptr<Sample> sample_;

      JUCE_LEAK_DETECTOR(SampleSource)
  };
} // namespace vital

