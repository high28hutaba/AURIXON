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
    const mono_float kUpsampleCoefficients[SampleSource::kNumUpsampleTaps] = {
      -0.000159813115702086552469274316479186382f,
      0.000225405365781280835058009159865832771f,
      -0.000378616814007205900686342525673921955f,
      0.000594907533596884547516525643118256994f,
      -0.000890530515941817101682742574553230952f,
      0.001284040046393844676508866342601322685f,
      -0.001796543223638378920792302295694753411f,
      0.002451862103068884121692683208948437823f,
      -0.003276873018553504678107568537370752892f,
      0.004302012661141991003987961050825106213f,
      -0.005561976429934398571952591794342879439f,
      0.007097105459677621741576558633823879063f,
      -0.008955232561651555595050311353588767815f,
      0.011195057708851860467369476737076183781f,
      -0.013890548104646217864033275191104621626f,
      0.017139719620821350365424962092220084742f,
      -0.021077036318492142763503238711564335972f,
      0.025897497908177177783350941808748757467f,
      -0.03189749744607761616776997470878995955f,
      0.039555400754278852160084056777122896165f,
      -0.049699764879031965714162311087420675904f,
      0.063901297378209126476278356676630210131f,
      -0.08553732517833501081128133591846562922f,
      0.123410206086688845061871688812971115112f,
      -0.209837893291539345774765479291090741754f,
      0.63582677174146173815216798175242729485f,
      0.63582677174146173815216798175242729485f,
      -0.209837893291539345774765479291090741754f,
      0.123410206086688845061871688812971115112f,
      -0.08553732517833501081128133591846562922f,
      0.063901297378209126476278356676630210131f,
      -0.049699764879031965714162311087420675904f,
      0.039555400754278852160084056777122896165f,
      -0.03189749744607761616776997470878995955f,
      0.025897497908177177783350941808748757467f,
      -0.021077036318492142763503238711564335972f,
      0.017139719620821350365424962092220084742f,
      -0.013890548104646217864033275191104621626f,
      0.011195057708851860467369476737076183781f,
      -0.008955232561651555595050311353588767815f,
      0.007097105459677621741576558633823879063f,
      -0.005561976429934398571952591794342879439f,
      0.004302012661141991003987961050825106213f,
      -0.003276873018553504678107568537370752892f,
      0.002451862103068884121692683208948437823f,
      -0.001796543223638378920792302295694753411f,
      0.001284040046393844676508866342601322685f,
      -0.000890530515941817101682742574553230952f,
      0.000594907533596884547516525643118256994f,
      -0.000378616814007205900686342525673921955f,
      0.000225405365781280835058009159865832771f,
      -0.000159813115702086552469274316479186382f
    };

    const mono_float kDownsampleCoefficients[SampleSource::kNumDownsampleTaps] = {
      -0.0013796309221920304f,
      -0.0008322130675804714f,
      0.0030100376204235577f,
      0.00666031332700994f,
      0.0040620073330527315f,
      -0.003019073425031439f,
      -0.004450269579432283f,
      0.0030526281279541555f,
      0.007614361286489334f,
      -0.000546514301955849f,
      -0.010099270019478761f,
      -0.003465846383906444f,
      0.011760981765402261f,
      0.009402148654924303f,
      -0.011429260748035207f,
      -0.016935843679984037f,
      0.008026778073943279f,
      0.025557280950428782f,
      -0.0002093220301655805f,
      -0.03448379812688787f,
      -0.013983156365753766f,
      0.04279770831566429f,
      0.03889228625534586f,
      -0.049566024787935245f,
      -0.09025827224454164f,
      0.05398926693924448f,
      0.31285587793730246f,
      0.4444714418837066f,
      0.31285587793730246f,
      0.05398926693924448f,
      -0.09025827224454164f,
      -0.049566024787935245f,
      0.03889228625534586f,
      0.04279770831566429f,
      -0.013983156365753766f,
      -0.03448379812688787f,
      -0.0002093220301655805f,
      0.025557280950428782f,
      0.008026778073943279f,
      -0.016935843679984037f,
      -0.011429260748035207f,
      0.009402148654924303f,
      0.011760981765402261f,
      -0.003465846383906444f,
      -0.010099270019478761f,
      -0.000546514301955849f,
      0.007614361286489334f,
      0.0030526281279541555f,
      -0.004450269579432283f,
      -0.003019073425031439f,
      0.0040620073330527315f,
      0.00666031332700994f,
      0.0030100376204235577f,
      -0.0008322130675804714f,
      -0.0013796309221920304f
    };

    force_inline mono_float getFilteredSample(const mono_float* buffer, int index, int size) {
      int radius = SampleSource::kNumDownsampleTaps / 2;
      int start = std::max(0, index - radius);
      int end = std::min(size - 1, index + radius);
      mono_float total = 0.0f;
      for (int i = start; i <= end; ++i) {
        mono_float coefficient = kDownsampleCoefficients[i - index + radius];
        total += coefficient *  buffer[i];
      }
      return total;
    }

    force_inline mono_float getFilteredLoopSample(const mono_float* buffer, int index, int size) {
      int radius = SampleSource::kNumDownsampleTaps / 2;
      int start = index - radius;
      int end = index + radius;
      mono_float total = 0.0f;
      for (int i = start; i <= end; ++i) {
        int buffer_index = (i + size * radius) % size;
        mono_float coefficient = kDownsampleCoefficients[i - index + radius];
        total += coefficient * buffer[buffer_index];
      }
      return total;
    }


    force_inline mono_float getInterpolatedSample(const mono_float* buffer, int index, int size) {
      int radius = SampleSource::kNumUpsampleTaps / 2;
      int start = std::max(0, index - radius + 1);
      int end = std::min(size - 1, index + radius);
      mono_float total = 0.0f;
      for (int i = start; i <= end; ++i) {
        int coefficient_index = i - index + radius - 1;
        VITAL_ASSERT(coefficient_index >= 0 && coefficient_index < SampleSource::kNumUpsampleTaps);
        mono_float coefficient = kUpsampleCoefficients[coefficient_index];
        total += coefficient * buffer[i];
      }
      return total;
    }

    void upsample(const mono_float* original, mono_float* dest, int original_size, int dest_size) {
      for (int i = 0; i < original_size; ++i) {
        float value1 = original[i];
        float value2 = getInterpolatedSample(original, i, original_size);
        dest[2 * i] = value1;
        dest[2 * i + 1] = value2;
      }
    }

    void downsample(const mono_float* original, mono_float* dest, int original_size, int dest_size) {
      for (int i = 0; i < dest_size; ++i)
        dest[i] = getFilteredSample(original, 2 * i, original_size);
    }

    void downsampleLoop(const mono_float* original, mono_float* dest, int original_size, int dest_size) {
      for (int i = 0; i < dest_size; ++i)
        dest[i] = getFilteredLoopSample(original, 2 * i, original_size);
    }

    void createBandLimitedBuffers(std::vector<std::unique_ptr<mono_float[]>>& destination,
                                  std::vector<std::unique_ptr<mono_float[]>>& loop_destination,
                                  const mono_float* buffer, int size) {
      destination.push_back(std::make_unique<mono_float[]>(size + 2 * Sample::kBufferSamples));
      loop_destination.push_back(std::make_unique<mono_float[]>(size + 2 * Sample::kBufferSamples));

      mono_float* play_buffer = destination.back().get();
      mono_float* loop_buffer = loop_destination.back().get();
      memcpy(play_buffer + Sample::kBufferSamples, buffer, size * sizeof(mono_float));
      memcpy(loop_buffer + Sample::kBufferSamples, buffer, size * sizeof(mono_float));

      for (int i = 0; i < Sample::kBufferSamples; ++i) {
        play_buffer[i] = 0.0f;
        play_buffer[size + Sample::kBufferSamples + i] = 0.0f;

        loop_buffer[i] = loop_buffer[size + i];
        loop_buffer[size + Sample::kBufferSamples + i] = loop_buffer[Sample::kBufferSamples + i];
      }

      int current_size = size;
      for (int i = 0; i < Sample::kUpsampleTimes; ++i) {
        int upsampled_size = current_size * 2;
        int num_samples = upsampled_size + 2 * Sample::kBufferSamples;
        destination.insert(destination.begin(), std::make_unique<mono_float[]>(num_samples));
        loop_destination.insert(loop_destination.begin(), std::make_unique<mono_float[]>(num_samples));

        mono_float* next_buffer = destination.front().get();
        mono_float* next_loop_buffer = loop_destination.front().get();

        upsample(play_buffer + Sample::kBufferSamples, next_buffer + Sample::kBufferSamples,
                 current_size, upsampled_size);
        memcpy(next_loop_buffer, next_buffer, num_samples * sizeof(mono_float));
        current_size = upsampled_size;
      }

      play_buffer = destination.back().get();
      loop_buffer = loop_destination.back().get();
      current_size = size;

      while (current_size >= Sample::kMinSize) {
        int next_size = (current_size + 1) / 2;
        destination.push_back(std::make_unique<mono_float[]>(next_size + 2 * Sample::kBufferSamples));
        loop_destination.push_back(std::make_unique<mono_float[]>(next_size + 2 * Sample::kBufferSamples));

        mono_float* next_buffer = destination.back().get();
        mono_float* next_loop_buffer = loop_destination.back().get();

        downsample(play_buffer + Sample::kBufferSamples, next_buffer + Sample::kBufferSamples,
                   current_size, next_size);
        downsampleLoop(loop_buffer + Sample::kBufferSamples, next_loop_buffer + Sample::kBufferSamples,
                       current_size, next_size);

        for (int i = 0; i < Sample::kBufferSamples; ++i) {
          next_buffer[i] = 0.0f;
          next_buffer[next_size + Sample::kBufferSamples + i] = 0.0f;

          next_loop_buffer[i] = loop_buffer[next_size + i];
          next_loop_buffer[next_size + Sample::kBufferSamples + i] = next_loop_buffer[Sample::kBufferSamples + i];
        }

        play_buffer = next_buffer;
        loop_buffer = next_loop_buffer;
        current_size = next_size;
      }
    }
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
    createBandLimitedBuffers(data_->left_buffers, data_->left_loop_buffers, buffer, size);

    current_data_ = data_.get();
    while (old_data && active_audio_data_.load() == old_data.get())
      std::this_thread::yield(); // Wait for audio thread to finish using old_data.
  }

  void Sample::loadSample(const mono_float* left_buffer, const mono_float* right_buffer, int size, int sample_rate) {
    std::unique_ptr<SampleData> old_data = std::move(data_);
    data_ = std::make_unique<SampleData>(size, sample_rate, true);
    createBandLimitedBuffers(data_->left_buffers, data_->left_loop_buffers, left_buffer, size);
    createBandLimitedBuffers(data_->right_buffers, data_->right_loop_buffers, right_buffer, size);

    current_data_ = data_.get();
    while (old_data && active_audio_data_.load() == old_data.get())
      std::this_thread::yield(); // Wait for audio thread to finish using old_data.
  }

  float Sample::detectRootNote() {
    const int rate = sampleRate();
    const int stride = std::max(1, rate / 12000);
    const float decimated_rate = float(rate) / stride;
    const int min_lag = std::max(2, int(decimated_rate / 1600.0f));
    const int max_lag = std::min(int(decimated_rate / 42.0f), originalLength() / (3 * stride));
    if (max_lag <= min_lag + 2)
      return -1.0f;

    const auto* samples = data_->left_buffers[kUpsampleTimes].get() + kBufferSamples;
    const int scan_length = std::min(originalLength() / stride, int(decimated_rate * 0.65f));
    const int window = std::min(scan_length - max_lag, 3 * max_lag);
    int start = 0;
    float energy = 0.0f;
    for (int candidate = 0; candidate + window + max_lag <= scan_length; candidate += std::max(1, window / 3)) {
      float next_energy = 0.0f;
      for (int i = 0; i < window; ++i) {
        const float sample = samples[(candidate + i) * stride];
        next_energy += sample * sample;
      }
      if (next_energy > energy) {
        start = candidate;
        energy = next_energy;
      }
    }
    if (energy < 1e-6f * window)
      return -1.0f;

    std::vector<float> difference(max_lag + 1, 1.0f);
    float running_sum = 0.0f;
    for (int lag = 1; lag <= max_lag; ++lag) {
      float squared_difference = 0.0f;
      for (int i = 0; i < window; ++i) {
        const float delta = samples[(start + i) * stride] - samples[(start + i + lag) * stride];
        squared_difference += delta * delta;
      }
      running_sum += squared_difference;
      if (running_sum > 1e-9f)
        difference[lag] = squared_difference * lag / running_sum;
    }

    int lag = min_lag;
    while (lag < max_lag - 1 && difference[lag] >= 0.16f)
      ++lag;
    while (lag < max_lag - 1 && difference[lag + 1] < difference[lag])
      ++lag;
    if (difference[lag] >= 0.16f)
      return -1.0f;
    const float left = difference[lag - 1];
    const float mid = difference[lag];
    const float right = difference[lag + 1];
    const float curvature = left + right - 2.0f * mid;
    const float correction = curvature > 1e-7f ? utils::clamp(0.5f * (left - right) / curvature, -0.5f, 0.5f) : 0.0f;
    const float root = 69.0f + 12.0f * std::log2(decimated_rate / ((lag + correction) * 440.0f));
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
    utils::floatToPcmData(pcm_data.get(), data_->left_buffers[kUpsampleTimes].get(), data_->length);
    String encoded = Base64::toBase64(pcm_data.get(), sizeof(int16_t) * data_->length);
    data["samples"] = encoded.toStdString();
    if (data_->stereo) {
      utils::floatToPcmData(pcm_data.get(), data_->right_buffers[kUpsampleTimes].get(), data_->length);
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
    sample_index_ = 0;
    sample_fraction_ = 0.0f;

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
    const poly_float grain_step = formant ? poly_float(native_step) : phase_inc_;
    const poly_float grain_rate = formant ? utils::clamp(phase_inc_ * (1.0f / period), 0.001f, 0.25f) :
                                           poly_float(0.0f);
    const float last_sample = float(audio_length - (1 << Sample::kUpsampleTimes));
    poly_mask reset_mask = getResetMask(kReset);
    poly_float reset_offset = utils::toFloat(input(kReset)->source->trigger_offset);
    current_pan_amplitude = utils::maskLoad(current_pan_amplitude, pan_amplitude_, reset_mask);
    current_phase_inc = utils::maskLoad(current_phase_inc, phase_inc_, reset_mask);
    bounce_mask_ = bounce_mask_ & ~reset_mask;
    reset_offset *= formant ? poly_float(native_step) : current_phase_inc;
    
    poly_float reset_value = -reset_offset;
    if (input(kRandomPhase)->at(0)[0]) {
      reset_value = random_generator_.next() * audio_length;
      reset_value = utils::maskLoad(reset_value, random_generator_.next() * audio_length, constants::kFirstMask);
      reset_value -= reset_offset;
    }
    
    sample_index_ = utils::maskLoad(sample_index_, utils::floor(reset_value), reset_mask);
    sample_fraction_ = utils::maskLoad(sample_fraction_, reset_value - sample_index_, reset_mask);
    if (formant && !scanning) {
      const poly_mask grain_reset = was_formant_ ? reset_mask : constants::kFullMask;
      const poly_float anchor = sample_index_ + sample_fraction_;
      grain_old_ = utils::maskLoad(grain_old_, anchor, grain_reset);
      grain_new_ = utils::maskLoad(grain_new_, anchor, grain_reset);
      grain_phase_ = grain_phase_ & ~grain_reset;
    }
    was_formant_ = formant && !scanning;

    bool loop = input(kLoop)->at(0)[0] != 0.0f;
    poly_mask loop_enabled_mask = 0;
    if (loop)
      loop_enabled_mask = constants::kFullMask;

    bool bounce = input(kBounce)->at(0)[0] != 0.0f;
    poly_mask bounce_enabled_mask = 0;
    if (bounce)
      bounce_enabled_mask = constants::kFullMask;
    else
      bounce_mask_ = 0;

    const mono_float* audio_buffers[poly_float::kSize];
    poly_float phase_mult = 1.0f;
    for (int i = 0; i < poly_float::kSize; ++i) {
      int index = sample_->getActiveIndex(formant ? grain_step[i] : phase_inc_[i]);
      if (!scanning && loop && !bounce) {
        if (i % 2)
          audio_buffers[i] = sample_->getActiveRightLoopBuffer(index);
        else
          audio_buffers[i] = sample_->getActiveLeftLoopBuffer(index);
      }
      else {
        if (i % 2)
          audio_buffers[i] = sample_->getActiveRightBuffer(index);
        else
          audio_buffers[i] = sample_->getActiveLeftBuffer(index);
      }

      phase_mult.set(i, 1.0f / (1 << index));
    }

    mono_float sample_inc = 1.0f / num_samples;
    poly_float delta_pan_amplitude = (pan_amplitude_ - current_pan_amplitude) * sample_inc;
    poly_float delta_phase_inc = (phase_inc_ - current_phase_inc) * sample_inc;

    poly_float* raw_output = output(kRaw)->buffer;
    poly_float current_fraction = sample_fraction_;
    poly_float current_index = utils::min(sample_index_, audio_length);

    poly_mask current_bounce = bounce_mask_;
    if (scanning) {
      const poly_float scan_rate = utils::clamp(utils::max(formant ? grain_rate : poly_float(80.0f / getSampleRate()),
                                                           grain_step * (2.0f / last_sample)), 0.001f, 0.25f);
      const poly_float scan_span = utils::min(grain_step * 2.0f / scan_rate, last_sample);
      const auto grain_anchor = [&](poly_float phase, poly_float direction) {
        const poly_float at = phase * last_sample;
        return utils::maskLoad(utils::min(at, poly_float(last_sample) - scan_span),
                               utils::max(at, scan_span), poly_float::lessThan(direction, 0.0f));
      };
      const auto read_scan = [&](poly_float read) {
        const poly_float index = utils::clamp(read, 0.0f, last_sample) * phase_mult;
        const poly_int start = utils::floorToInt(index);
        auto values = utils::getValueMatrix(audio_buffers, start);
        values.transpose();
        return utils::getCatmullInterpolationMatrix(index - utils::toFloat(start)).multiplyAndSumRows(values);
      };
      const poly_mask scan_reset = was_scanning_ ? reset_mask : constants::kFullMask;
      scan_position_ = utils::maskLoad(scan_position_, position, scan_reset);
      scan_direction_ = utils::maskLoad(scan_direction_, poly_float(1.0f), scan_reset);
      const auto first_anchor = grain_anchor(position, scan_direction_);
      scan_old_ = utils::maskLoad(scan_old_, first_anchor, scan_reset);
      scan_new_ = utils::maskLoad(scan_new_, first_anchor, scan_reset);
      scan_old_step_ = utils::maskLoad(scan_old_step_, grain_step, scan_reset);
      scan_new_step_ = utils::maskLoad(scan_new_step_, grain_step, scan_reset);
      scan_phase_ = scan_phase_ & ~scan_reset;
      const auto position_delta = (position - scan_position_) * sample_inc;
      scan_direction_ = utils::maskLoad(scan_direction_, poly_float(1.0f), poly_float::greaterThan(position_delta, 1e-8f));
      scan_direction_ = utils::maskLoad(scan_direction_, poly_float(-1.0f), poly_float::lessThan(position_delta, -1e-8f));
      for (int i = 0; i < num_samples; ++i) {
        scan_position_ += position_delta;

        const auto mix = scan_phase_ * scan_phase_ * (poly_float(3.0f) - scan_phase_ * 2.0f);
        raw_output[i] = utils::interpolate(read_scan(scan_old_), read_scan(scan_new_), mix);
        scan_old_ += scan_old_step_;
        scan_new_ += scan_new_step_;
        scan_phase_ += scan_rate;
        const auto next = poly_float::greaterThanOrEqual(scan_phase_, 1.0f);
        if (next.anyMask()) {
          auto anchor = grain_anchor(scan_position_, scan_direction_);
          if (formant)
            anchor = grain_anchor(utils::floor(anchor / period + 0.5f) * (period / last_sample), scan_direction_);
          else if (root >= 0.0f) {
            const auto offset = scan_new_ - anchor;
            anchor = grain_anchor((anchor + offset - utils::floor(offset / period + 0.5f) * period) *
                                  (1.0f / last_sample), scan_direction_);
          }
          scan_old_ = utils::maskLoad(scan_old_, scan_new_, next);
          scan_old_step_ = utils::maskLoad(scan_old_step_, scan_new_step_, next);
          scan_new_ = utils::maskLoad(scan_new_, anchor, next);
          scan_new_step_ = utils::maskLoad(scan_new_step_, grain_step * scan_direction_, next);
          scan_phase_ = utils::maskLoad(scan_phase_, scan_phase_ - 1.0f, next);
        }
      }
      scan_position_ = position;
      // Normal playback can resume from the selected location if the route is removed mid-note.
      current_index = utils::floor(scan_position_ * last_sample);
      current_fraction = scan_position_ * last_sample - current_index;
      current_bounce = 0;
    }
    else for (int i = 0; i < num_samples; ++i) {
      current_phase_inc += delta_phase_inc;

      if (formant) {
        const auto read_grain = [&](poly_float read) {
          if (loop && !bounce)
            read = utils::mod(read * (1.0f / audio_length)) * audio_length;
          else
            read = utils::clamp(read, 0.0f, audio_length - 1.0f);
          read = utils::maskLoad(read, poly_float(audio_length - 1.0f) - read, current_bounce);
          const poly_float phase = read * phase_mult;
          const poly_int index = utils::floorToInt(phase);
          auto values = utils::getValueMatrix(audio_buffers, index);
          values.transpose();
          return utils::getCatmullInterpolationMatrix(phase - utils::toFloat(index)).multiplyAndSumRows(values);
        };
        const poly_float mix = grain_phase_ * grain_phase_ * (poly_float(3.0f) - grain_phase_ * 2.0f);
        raw_output[i] = utils::interpolate(read_grain(grain_old_), read_grain(grain_new_), mix);
        if (!loop && !bounce)
          raw_output[i] = raw_output[i] & ~poly_float::greaterThanOrEqual(current_index, audio_length);

        grain_old_ += grain_step;
        grain_new_ += grain_step;
        grain_phase_ += grain_rate;
        const poly_mask next_grain = poly_float::greaterThanOrEqual(grain_phase_, 1.0f);
        if (next_grain.anyMask()) {
          const auto anchor = utils::floor((current_index + current_fraction) / period + 0.5f) * period;
          grain_old_ = utils::maskLoad(grain_old_, grain_new_, next_grain);
          grain_new_ = utils::maskLoad(grain_new_, anchor, next_grain);
          grain_phase_ = utils::maskLoad(grain_phase_, grain_phase_ - 1.0f, next_grain);
        }
      }
      else {
        const poly_float adjusted = utils::maskLoad(current_index, poly_float(audio_length) - current_index,
                                                    current_bounce);
        const poly_float index_phase = utils::max(adjusted, 0.0f) * phase_mult;
        const poly_int start_indices = utils::floorToInt(index_phase);
        const poly_float fraction = index_phase - utils::toFloat(start_indices) + current_fraction * phase_mult;
        const poly_float t = utils::maskLoad(fraction, poly_float(1.0f) - fraction, current_bounce);
        auto values = utils::getValueMatrix(audio_buffers, start_indices);
        values.transpose();
        raw_output[i] = utils::getCatmullInterpolationMatrix(t).multiplyAndSumRows(values);
      }
      VITAL_ASSERT(utils::isContained(raw_output[i]));

      current_fraction += formant ? poly_float(native_step) : current_phase_inc;
      poly_float increment = utils::floor(current_fraction);
      current_fraction -= increment;

      current_index += increment;
      poly_mask done_mask = poly_float::greaterThanOrEqual(current_index, audio_length);
      poly_mask bounced_mask = done_mask & ~current_bounce & bounce_enabled_mask;
      poly_mask loop_over_mask = done_mask & (current_bounce | ~bounce_enabled_mask) & loop_enabled_mask;
      current_bounce = (bounced_mask | current_bounce) & ~loop_over_mask;

      current_index = utils::maskLoad(current_index, current_index - audio_length, bounced_mask | loop_over_mask);
      current_index = utils::min(audio_length, current_index);
      current_fraction = current_fraction & ~done_mask;
    }

    bounce_mask_ = current_bounce;
    if (reset_mask.anyMask())
      clearOutputBufferForReset(reset_mask, kReset, kRaw);

    const poly_float* level_input = input(kLevel)->source->buffer;
    poly_float* levelled_output = output(kLevelled)->buffer;
    poly_float zero = 0.0f;
    poly_float max = kMaxAmplitude;
    for (int i = 0; i < num_samples; ++i) {
      current_pan_amplitude += delta_pan_amplitude;
      poly_float level = utils::clamp(level_input[i], zero, max);
      levelled_output[i] = current_pan_amplitude * level * level * raw_output[i];
    }

    sample_index_ = current_index;
    sample_fraction_ = current_fraction;
    poly_float phase = utils::maskLoad(sample_index_, poly_float(audio_length) - sample_index_, bounce_mask_);
    phase = phase * (1.0f / audio_length);
    if (scanning)
      phase = scan_position_;
    was_scanning_ = scanning;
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
