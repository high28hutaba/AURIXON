#pragma once

#include "fourier_transform.h"
#include "rack_tone.h"
#include <algorithm>
#include <complex>

namespace vital {

  // A sliding spectrum finds partials, while complex filters apply the
  // correction continuously. The direct path has no frame-sized delay.
  class ColorRetuner {
    public:
      ColorRetuner() {
        for (int i = 0; i < kFftSize; ++i)
          window_[i] = 0.5f - 0.5f * std::cos(2.0f * kPi * i / kFftSize);
      }

      void reset() {
        left_.fill(0.0f);
        right_.fill(0.0f);
        partials_.fill(Partial {});
        write_ = frames_ = decimation_ = 0;
        stereo_frames_ = 0;
        silent_frames_ = kFftSize;
        accumulated_ = poly_float(0.0f);
        phase_valid_ = running_ = false;
        rate_ = 0.0f;
      }

      void process(const poly_float* input, poly_float* output, int samples, float rate,
                   int midi_mask, float low, float high, float fine, const poly_float* amount) {
        if (rate_ != rate) {
          reset();
          rate_ = rate;
          stride_ = std::max(1, int(std::round(rate / 48000.0f)));
          fade_ = -std::expm1(-1.0f / (rate * 0.018f));
        }

        for (int i = 0; i < samples; ++i) {
          const auto sample = input[i];
          const auto strength = utils::clamp(amount[i], 0.0f, 10.0f);
          const auto blend = poly_float::min(strength, 1.0f);
          const auto boost = strength - blend;
          const bool boosting = boost[0] > 0.0f || boost[1] > 0.0f;
          if (strength[0] == 0.0f && strength[1] == 0.0f) {
            output[i] = sample;
            if (running_) {
              const float saved_rate = rate_;
              reset();
              rate_ = saved_rate;
              running_ = false;
            }
            continue;
          }

          running_ = true;
          accumulated_ += sample;
          if (++decimation_ == stride_) {
            stereo_frames_ -= left_[write_] != right_[write_];
            left_[write_] = accumulated_[0] / stride_;
            right_[write_] = accumulated_[1] / stride_;
            stereo_frames_ += left_[write_] != right_[write_];
            const float peak = std::max(std::abs(left_[write_]), std::abs(right_[write_]));
            silent_frames_ = peak > 0.00001f ? 0 : std::min(kFftSize, silent_frames_ + 1);
            write_ = (write_ + 1) & (kFftSize - 1);
            accumulated_ = poly_float(0.0f);
            decimation_ = 0;
            if (++frames_ == kHop) {
              if (silent_frames_ < kFftSize)
                analyse(midi_mask, low, high, fine, boosting);
              else {
                phase_valid_ = false;
                for (auto& partial : partials_)
                  partial.goal = 0.0f;
              }
              frames_ = 0;
            }
          }

          poly_float correction(0.0f);
          poly_float tuned_sum(0.0f);
          for (auto& partial : partials_) {
            if (!partial.active)
              continue;
            const auto& source = partial.source_phase;
            const auto& target = partial.target_phase;
            partial.i1 += (sample * source.real() - partial.i1) * partial.coefficient;
            partial.q1 += (sample * -source.imag() - partial.q1) * partial.coefficient;
            partial.i2 += (partial.i1 - partial.i2) * partial.coefficient;
            partial.q2 += (partial.q1 - partial.q2) * partial.coefficient;
            const auto change = partial.i2 * (target.real() - source.real()) -
                                partial.q2 * (target.imag() - source.imag());
            partial.level += (partial.goal - partial.level) * fade_;
            const float gain = 2.0f * partial.level;
            correction += change * gain;
            if (boosting)
              tuned_sum += (partial.i2 * target.real() - partial.q2 * target.imag()) * gain;
            partial.source_phase *= partial.source_step;
            partial.target_phase *= partial.target_step;
            if (partial.goal == 0.0f && partial.level < 0.002f)
              partial.active = false;
          }
          // Above unity, add more of the tuned signal without subtracting the source again.
          output[i] = sample + correction * blend + tuned_sum * boost;
        }
      }

    private:
      static constexpr int kOrder = 12;
      static constexpr int kFftSize = 1 << kOrder;
      static constexpr int kHop = kFftSize / 8;
      static constexpr int kBins = kFftSize / 2;
      static constexpr int kMaxPartials = 24;
      static constexpr float kTurn = 2.0f * kPi;

      struct Peak {
        float frequency = 0.0f;
        float power = 0.0f;
      };

      struct Partial {
        std::complex<float> source_phase { 1.0f }, target_phase { 1.0f };
        std::complex<float> source_step { 1.0f }, target_step { 1.0f };
        poly_float i1 { 0.0f }, q1 { 0.0f }, i2 { 0.0f }, q2 { 0.0f };
        float frequency = 0.0f;
        float coefficient = 0.0f;
        float level = 0.0f;
        float goal = 0.0f;
        bool active = false;
        bool assigned = false;
      };

      void analyse(int mask, float low, float high, float fine, bool include_in_tune) {
        const bool stereo = stereo_frames_ != 0;
        for (int i = 0; i < kFftSize; ++i) {
          const int index = (write_ + i) & (kFftSize - 1);
          spectrum_left_[i] = left_[index] * window_[i];
          if (stereo)
            spectrum_right_[i] = right_[index] * window_[i];
        }
        fft_.transformRealForward(spectrum_left_.data());
        if (stereo)
          fft_.transformRealForward(spectrum_right_.data());

        const float resolution = rate_ / (stride_ * kFftSize);
        std::array<float, kBins> power;
        std::array<int8_t, kBins> strongest;
        float largest = 0.0f;
        for (int bin = 0; bin < kBins; ++bin) {
          const int index = 2 * bin;
          const float real = spectrum_left_[index], imag = spectrum_left_[index + 1];
          const float left_power = real * real + imag * imag;
          const float real_right = stereo ? spectrum_right_[index] : real;
          const float imag_right = stereo ? spectrum_right_[index + 1] : imag;
          power[bin] = left_power + real_right * real_right + imag_right * imag_right;
          strongest[bin] = left_power < 0.5f * power[bin];
          largest = std::max(largest, power[bin]);
        }

        std::array<Peak, kMaxPartials> peaks {};
        const auto less_power = [](const Peak& a, const Peak& b) { return a.power < b.power; };
        auto quietest = peaks.begin();
        const float threshold = std::max(1.0e-7f, largest * 0.00016f);
        for (int bin = 1; bin < kBins - 1; ++bin) {
          const float center_power = power[bin];
          const int index = 2 * bin;
          const auto& spectrum = stereo && strongest[bin] ? spectrum_right_ : spectrum_left_;
          const float real = spectrum[index], imag = spectrum[index + 1];
          if (center_power > quietest->power && center_power >= threshold &&
              center_power > power[bin - 1] && center_power >= power[bin + 1] &&
              (bin + 0.95f) * resolution >= low && (bin - 0.95f) * resolution <= high) {
            const float a = std::log(std::max(1.0e-12f, power[bin - 1]));
            const float b = std::log(center_power);
            const float c = std::log(std::max(1.0e-12f, power[bin + 1]));
            const float interpolated = 0.5f * (a - c) / std::min(-1.0e-6f, a - 2.0f * b + c);
            float offset = juce::jlimit(-0.5f, 0.5f, interpolated);
            if (phase_valid_ && previous_power_[bin] >= threshold) {
              const float step = kTurn * kHop / kFftSize;
              const float phase = std::atan2(imag, real);
              const float previous = std::atan2(previous_imag_[bin], previous_real_[bin]);
              const float measured = std::remainder(phase - previous - step * bin, kTurn) / step;
              if (std::abs(measured - offset) < 0.45f)
                offset = measured;
            }
            const float frequency = (bin + offset) * resolution;
            if (frequency >= low && frequency <= high) {
              *quietest = { frequency, center_power };
              quietest = std::min_element(peaks.begin(), peaks.end(), less_power);
            }
          }
          previous_real_[bin] = real;
          previous_imag_[bin] = imag;
        }
        previous_power_ = power;
        phase_valid_ = true;

        std::sort(peaks.begin(), peaks.end(), [](const Peak& a, const Peak& b) { return a.power > b.power; });
        for (auto& partial : partials_) {
          partial.goal = 0.0f;
          partial.assigned = false;
        }
        for (const auto& peak : peaks) {
          if (peak.power == 0.0f)
            break;
          const float frequency = peak.frequency;
          const float target = colorTargetFrequency(frequency, mask, fine);
          const bool in_tune = std::abs(target - frequency) < frequency * 0.0006f;
          if (target >= 0.46f * rate_ || (in_tune && !include_in_tune))
            continue;
          Partial* best = nullptr;
          Partial* available = nullptr;
          float distance = std::max(2.0f, frequency * 0.028f);
          for (auto& partial : partials_) {
            if (!partial.active) {
              available = &partial;
            } else if (!partial.assigned && std::abs(partial.frequency - frequency) < distance) {
              distance = std::abs(partial.frequency - frequency);
              best = &partial;
            }
          }
          if (!best) {
            best = available;
            if (!best)
              continue;
            *best = Partial {};
            best->active = true;
          }
          const float bandwidth = juce::jlimit(3.0f, 180.0f, frequency * 0.019f);
          best->coefficient = -std::expm1(-kTurn * bandwidth / rate_);
          best->source_step = std::polar(1.0f, kTurn * frequency / rate_);
          best->source_phase /= std::abs(best->source_phase);
          if (in_tune) {
            best->target_step = best->source_step;
            best->target_phase = best->source_phase;
          }
          else {
            best->target_step = std::polar(1.0f, kTurn * target / rate_);
            best->target_phase /= std::abs(best->target_phase);
          }
          best->frequency = frequency;
          best->goal = 1.0f;
          best->assigned = true;
        }
      }

      FourierTransform fft_ { kOrder };
      std::array<float, kFftSize> window_ {}, left_ {}, right_ {};
      std::array<float, 2 * kFftSize> spectrum_left_ {}, spectrum_right_ {};
      std::array<float, kBins> previous_real_ {}, previous_imag_ {}, previous_power_ {};
      std::array<Partial, kMaxPartials> partials_ {};
      int write_ = 0, frames_ = 0, decimation_ = 0, stride_ = 1;
      int silent_frames_ = kFftSize;
      int stereo_frames_ = 0;
      bool phase_valid_ = false, running_ = false;
      float rate_ = 0.0f, fade_ = 0.0f;
      poly_float accumulated_ { 0.0f };
  };
}
