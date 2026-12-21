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

#include "sample_source.h"
#include "futils.h"
#include "synth_constants.h"

#include <thread>

namespace vital {

  namespace {
    const std::string kDefaultName = "White Noise";
  }

  Sample::Sample() : name_(kDefaultName), current_data_(nullptr), active_audio_data_(nullptr) {
    init();
  }

  void Sample::loadSample(const mono_float* buffer, int size, int sample_rate) {
    static constexpr int kMaxSize = 1764000;

    VITAL_ASSERT(active_audio_data_.is_lock_free());

    size = std::min(size, kMaxSize);
    std::unique_ptr<SampleData> old_data = std::move(data_);
    data_ = std::make_unique<SampleData>(size, sample_rate, false);
    data_->left.load(buffer, size);

    current_data_ = data_.get();
    while (old_data && active_audio_data_.load() == old_data.get())
      std::this_thread::yield(); // Wait for audio thread to finish using old_data.
  }

  void Sample::loadSample(const mono_float* left_buffer, const mono_float* right_buffer, int size, int sample_rate) {
    std::unique_ptr<SampleData> old_data = std::move(data_);
    data_ = std::make_unique<SampleData>(size, sample_rate, true);
    data_->left.load(left_buffer, size);
    data_->right.load(right_buffer, size);

    current_data_ = data_.get();
    while (old_data && active_audio_data_.load() == old_data.get())
      std::this_thread::yield(); // Wait for audio thread to finish using old_data.
  }

  float Sample::detectRootNote() {
    const auto* samples = data_->left.levels[kUpsampleTimes].play + kBufferSamples;
    const float root = aurixon_dsp_sample_detect_root(samples, data_->length, data_->sample_rate);
    if (root != -1.0f)
      data_->root_midi.store(root);
    return root;
  }

  void Sample::init() {
    name_ = kDefaultName;
    mono_float buffer[kDefaultSampleLength];
    utils::RandomGenerator random_generator(-0.9f, 0.9f);

    for (int i = 0; i < kDefaultSampleLength; ++i)
      buffer[i] = random_generator.next();

    loadSample(buffer, kDefaultSampleLength, kDefaultSampleRate);
  }

  json Sample::stateToJson() {
    json data;
    data["name"] = name_;
    data["length"] = data_->length;
    data["sample_rate"] = data_->sample_rate;
    const float root_midi = data_->root_midi.load();
    if (root_midi >= 0.0f)
      data["root_midi"] = root_midi;
    std::unique_ptr<int16_t[]> pcm_data = std::make_unique<int16_t[]>(data_->length);
    utils::floatToPcmData(pcm_data.get(), data_->left.levels[kUpsampleTimes].play, data_->length);
    String encoded = Base64::toBase64(pcm_data.get(), sizeof(int16_t) * data_->length);
    data["samples"] = encoded.toStdString();
    if (data_->stereo) {
      utils::floatToPcmData(pcm_data.get(), data_->right.levels[kUpsampleTimes].play, data_->length);
      String encoded_stereo = Base64::toBase64(pcm_data.get(), sizeof(int16_t) * data_->length);
      data["samples_stereo"] = encoded_stereo.toStdString();
    }
    return data;
  }

  void Sample::jsonToState(json data) {
    name_ = "";
    if (data.count("name"))
      name_ = data["name"].get<std::string>();

    int length = data["length"];
    int sample_rate = data["sample_rate"];
    static constexpr int kMaxStoredSamples = 17640000;
    if (length < kMinSize || length > kMaxStoredSamples || sample_rate <= 0 || sample_rate > 768000) {
      init();
      return;
    }

    MemoryOutputStream decoded(length * sizeof(int16_t));
    std::string wave_data = data["samples"];
    if (!Base64::convertFromBase64(decoded, wave_data) || decoded.getDataSize() != size_t(length) * sizeof(int16_t)) {
      init();
      return;
    }
    std::unique_ptr<int16_t[]> pcm_data = std::make_unique<int16_t[]>(length);
    memcpy(pcm_data.get(), decoded.getData(), length * sizeof(int16_t));
    std::unique_ptr<mono_float[]> buffer = std::make_unique<mono_float[]>(length);
    utils::pcmToFloatData(buffer.get(), pcm_data.get(), length);

    if (data.count("samples_stereo")) {
      MemoryOutputStream decoded_stereo(length * sizeof(int16_t));
      std::string wave_data_stereo = data["samples_stereo"];
      if (!Base64::convertFromBase64(decoded_stereo, wave_data_stereo) ||
          decoded_stereo.getDataSize() != size_t(length) * sizeof(int16_t)) {
        init();
        return;
      }
      std::unique_ptr<int16_t[]> pcm_data_stereo = std::make_unique<int16_t[]>(length);
      memcpy(pcm_data_stereo.get(), decoded_stereo.getData(), length * sizeof(int16_t));

      std::unique_ptr<mono_float[]> buffer_stereo = std::make_unique<mono_float[]>(length);
      utils::pcmToFloatData(buffer_stereo.get(), pcm_data_stereo.get(), length);
      loadSample(buffer.get(), buffer_stereo.get(), length, sample_rate);
    }
    else
      loadSample(buffer.get(), length, sample_rate);

    const float root = data.value("root_midi", -1.0f);
    if (std::isfinite(root) && root >= 0.0f && root <= 127.0f)
      data_->root_midi.store(root);
  }

  SampleSource::SampleSource() : Processor(kNumInputs, kNumOutputs), pan_amplitude_(0.0f), phase_inc_(0.0f),
                                 random_generator_(0.0f, 1.0f) {
    transpose_quantize_ = 0;
    last_quantized_transpose_ = 0.0f;

    sample_ = std::make_shared<Sample>();
    phase_output_ = std::make_shared<cr::Output>();
  }

  void SampleSource::process(int num_samples) {
    sample_->markUsed();

    poly_float current_pan_amplitude = pan_amplitude_;
    poly_float input_pan = utils::clamp(input(kPan)->at(0), -1.0f, 1.0f);
    pan_amplitude_ = futils::panAmplitude(input_pan);

    const float root = sample_->getActiveRootNote();
    const bool auto_root = input(kAutoRoot)->at(0)[0] > 0.0f && root >= 0.0f;
    poly_float input_midi = 0.0f;
    if (input(kKeytrack)->at(0)[0] || auto_root)
      input_midi = input(kMidi)->at(0) - (auto_root ? root : kMidiTrackCenter);

    int transpose_quantize = static_cast<int>(input(kTransposeQuantize)->at(0)[0]);
    poly_float transpose = snapTranspose(input_midi, input(kTranspose)->at(0), transpose_quantize);
    transpose = utils::clamp(transpose + input(kTune)->at(0), kMinTranspose, kMaxTranspose);

    mono_float sample_rate_ratio = (1.0f * sample_->activeSampleRate()) / getSampleRate();
    poly_float current_phase_inc = phase_inc_;
    phase_inc_ = utils::centsToRatio(transpose * kCentsPerNote) * sample_rate_ratio * (1 << Sample::kUpsampleTimes);

    int audio_length = sample_->activeLength();
    const poly_float position = utils::clamp(input(kPosition)->at(0), 0.0f, 1.0f);
    const bool scanning = input(kPositionAssigned)->at(0)[0] != 0.0f ||
                          poly_float::notEqual(position, 0.0f).anyMask();
    const bool formant = input(kFormant)->at(0)[0] > 0.0f && root >= 0.0f;
    const float native_step = sample_rate_ratio * (1 << Sample::kUpsampleTimes);
    const float period = (scanning || formant) && root >= 0.0f ?
        sample_->activeSampleRate() * (1 << Sample::kUpsampleTimes) / (440.0f * std::exp2((root - 69.0f) / 12.0f)) :
        1.0f;
    const poly_mask reset_mask = getResetMask(kReset);
    const poly_int trigger_offsets = input(kReset)->source->trigger_offset;
    poly_float reset_offset = utils::toFloat(trigger_offsets);
    current_pan_amplitude = utils::maskLoad(current_pan_amplitude, pan_amplitude_, reset_mask);
    current_phase_inc = utils::maskLoad(current_phase_inc, phase_inc_, reset_mask);
    reset_offset *= formant ? poly_float(native_step) : current_phase_inc;

    poly_float reset_value = -reset_offset;
    if (input(kRandomPhase)->at(0)[0]) {
      reset_value = random_generator_.next() * audio_length;
      reset_value = utils::maskLoad(reset_value, random_generator_.next() * audio_length, constants::kFirstMask);
      reset_value -= reset_offset;
    }

    const bool loop = input(kLoop)->at(0)[0] != 0.0f;
    const bool bounce = input(kBounce)->at(0)[0] != 0.0f;
    AurixonSampleLane lanes[poly_float::kSize];
    for (size_t i = 0; i < poly_float::kSize; ++i) {
      const int index = sample_->getActiveIndex(formant ? native_step : phase_inc_[i]);
      const bool use_loop_buffer = !scanning && loop && !bounce;
      const bool right = i % 2 != 0;
      const auto* buffer = right ? (use_loop_buffer ? sample_->getActiveRightLoopBuffer(index)
                                                  : sample_->getActiveRightBuffer(index))
                                 : (use_loop_buffer ? sample_->getActiveLeftLoopBuffer(index)
                                                    : sample_->getActiveLeftBuffer(index));
      const int stride = 1 << index;
      const auto length = size_t((audio_length + stride - 1) / stride + 2 * Sample::kBufferSamples);
      lanes[i] = { buffer, length, position[i], 1.0f / stride, current_phase_inc[i], phase_inc_[i],
                   current_pan_amplitude[i], pan_amplitude_[i], reset_value[i],
                   reset_mask[i] ? int(trigger_offsets[i]) : -1 };
    }

    const std::uint32_t flags = (scanning ? kAurixonSampleScan : 0u) |
        (formant ? kAurixonSampleFormant : 0u) | (loop ? kAurixonSampleLoop : 0u) |
        (bounce ? kAurixonSampleBounce : 0u) | (was_scanning_ ? kAurixonSampleWasScanning : 0u) |
        (was_formant_ ? kAurixonSampleWasFormant : 0u) | (root >= 0.0f ? kAurixonSampleRootKnown : 0u);
    static_assert(sizeof(poly_float) == sizeof(float) * poly_float::kSize, "Packed sample lanes required");
    const AurixonSampleBlock block { size_t(num_samples), poly_float::kSize,
                                     float(audio_length), native_step, period, float(getSampleRate()), flags };
    poly_float phase;
    aurixon_dsp_sample_playback(lanes_, lanes, block, reinterpret_cast<const float*>(input(kLevel)->source->buffer),
                               reinterpret_cast<float*>(output(kRaw)->buffer),
                               reinterpret_cast<float*>(output(kLevelled)->buffer), reinterpret_cast<float*>(&phase));
    was_scanning_ = scanning;
    was_formant_ = formant && !scanning;
    phase_output_->buffer[0] = utils::encodePhaseAndVoice(phase, input(kNoteCount)->at(0));

    sample_->markUnused();
  }

  force_inline poly_float SampleSource::snapTranspose(poly_float input_midi, poly_float transpose, int quantize) {
    if (quantize == 0)
      return input_midi + transpose;

    bool global_transpose = utils::isTransposeQuantizeGlobal(quantize);
    poly_float pre_add = 0.0f;
    poly_float post_add = input_midi;
    if (global_transpose) {
      pre_add = input_midi;
      post_add = 0.0f;
    }

    poly_float snapped = utils::snapTranspose(pre_add + transpose, quantize);

    if (transpose_quantize_)
      phase_inc_ *= utils::noteOffsetToRatio(snapped - last_quantized_transpose_);

    last_quantized_transpose_ = snapped;
    transpose_quantize_ = quantize;
    return post_add + snapped;
  }
} // namespace vital
