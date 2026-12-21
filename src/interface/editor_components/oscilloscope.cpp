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

#include "oscilloscope.h"

#include "synth_constants.h"
#include "skin.h"
#include "shaders.h"
#include "utils.h"

Oscilloscope::Oscilloscope() : OpenGlLineRenderer(kResolution) {
  memory_ = nullptr;
  setFill(true);
  addRoundedCorners();
}

Oscilloscope::~Oscilloscope() { }

void Oscilloscope::drawWaveform(OpenGlWrapper& open_gl, int index) {
  float y_adjust = getHeight() / 2.0f;
  float width = getWidth();
  if (memory_) {
    for (int i = 0; i < kResolution; ++i) {
      float t = i / (kResolution - 1.0f);
      float memory_spot = (1.0f * i * vital::kOscilloscopeMemoryResolution) / kResolution;
      int memory_index = memory_spot;
      float remainder = memory_spot - memory_index;
      float from = memory_[memory_index][index];
      float to = memory_[memory_index + 1][index];
      setXAt(i, t * width);
      setYAt(i, (1.0f - vital::utils::interpolate(from, to, remainder)) * y_adjust);
    }
  }
  OpenGlLineRenderer::render(open_gl, true);
}

void Oscilloscope::render(OpenGlWrapper& open_gl, bool animate) {
  setLineWidth(findValue(Skin::kWidgetLineWidth));
  setFillCenter(findValue(Skin::kWidgetFillCenter));
  // 1.6.4 draws the header scope as a bare stroke. 1.0.6 fills under the
  // waveform, which is invisible at its own 0.3 fade but turns the whole strip
  // into a solid block of the line colour once an imported theme sets the fade
  // to zero for the envelope and LFO graphs.
  setFill(false);

  const Colour grid = findColour(Skin::kLightenScreen, true);
  Colour trace = findColour(Skin::kBar, true);
  if (trace.isTransparent())
    trace = findColour(Skin::kWidgetPrimary2, true);
  setColor(grid.overlaidWith(trace.withMultipliedAlpha(0.58f)));

  drawWaveform(open_gl, 0);
  drawWaveform(open_gl, 1);
  renderCorners(open_gl, animate);
}

Spectrogram::Spectrogram() : OpenGlLineRenderer(kResolution), transform_buffer_(),
                             left_amps_(), right_amps_(),
                             analyzer_(aurixon_spectrum_display_create(), aurixon_spectrum_display_destroy) {
  static constexpr float kDefaultAmp = 0.000001f;

  paint_background_lines_ = true;
  memory_ = nullptr;
  setFill(true);
  setGlowAmount(0.0f);
  oversample_amount_ = 1;
  sample_rate_ = 44100;
  min_frequency_ = kDefaultMinFrequency;
  max_frequency_ = kDefaultMaxFrequency;
  min_db_ = kDefaultMinDb;
  max_db_ = kDefaultMaxDb;

  for (int i = 0; i < kResolution; ++i) {
    left_amps_[i] = kDefaultAmp;
    right_amps_[i] = kDefaultAmp;
  }

  addRoundedCorners();
}

Spectrogram::~Spectrogram() = default;

void Spectrogram::updateAmplitudes(int index, int offset) {
  static_assert(kAudioSize == 16384, "Rust spectrum display FFT layout");
  if (memory_ == nullptr)
    return;

  float min_frequency = min_frequency_ / oversample_amount_;
  float max_frequency = max_frequency_ / oversample_amount_;
  float* amps = index == 0 ? left_amps_ : right_amps_;
  memory_->readSamples(transform_buffer_, kAudioSize, offset, index);
  aurixon_spectrum_display_update(analyzer_.get(), transform_buffer_, amps, kResolution,
                                  float(sample_rate_), min_frequency, max_frequency);
}

void Spectrogram::updateAmplitudes(int index) {
  updateAmplitudes(index, 0);
}

void Spectrogram::drawWaveform(OpenGlWrapper& open_gl, int index) {
  float* amps = index == 0 ? left_amps_ : right_amps_;
  float height = getHeight();
  float width = getWidth();
  float range_mult = 1.0f / (max_db_ - min_db_);
  float num_octaves = log2f(max_frequency_ / min_frequency_);

  for (int i = 0; i < kResolution; ++i) {
    float t = i / (kResolution - 1.0f);
    float db = vital::utils::magnitudeToDb(amps[i]);
    db += t * num_octaves * kDbSlopePerOctave;
    float y = (db - min_db_) * range_mult;
    setXAt(i, t * width);
    setYAt(i, height - y * height);
  }
  OpenGlLineRenderer::render(open_gl, true);
}

void Spectrogram::render(OpenGlWrapper& open_gl, bool animate) {
  SynthGuiInterface* synth_interface = findParentComponentOfClass<SynthGuiInterface>();
  if (synth_interface == nullptr)
    return;

  sample_rate_ = synth_interface->getSynth()->getSampleRate();

  setLineWidth(1.35f);
  setFillCenter(-1.0f);

  updateAmplitudes(0);
  updateAmplitudes(1);

  const Colour line = findColour(Skin::kWidgetPrimary1, true);
  const Colour fill = findColour(Skin::kWidgetPrimary2, true);
  setColor(line.withMultipliedAlpha(0.43f));
  setFillColors(fill.withMultipliedAlpha(0.035f), fill.withMultipliedAlpha(0.16f));
  drawWaveform(open_gl, 0);
  drawWaveform(open_gl, 1);
  renderCorners(open_gl, animate);
}

void Spectrogram::paintBackground(Graphics& g) {
  static constexpr int kLineSpacing = 10;

  OpenGlLineRenderer::paintBackground(g);
  if (!paint_background_lines_)
    return;

  int height = getHeight();
  float max_octave = log2f(max_frequency_ / min_frequency_);
  g.setColour(findColour(Skin::kLightenScreen, true).withMultipliedAlpha(0.5f));
  float frequency = 0.0f;
  float increment = 1.0f;

  int x = 0;
  while (frequency < max_frequency_) {
    for (int i = 0; i < kLineSpacing; ++i) {
      frequency += increment;
      float t = log2f(frequency / min_frequency_) / max_octave;
      x = std::round(t * getWidth());
      g.fillRect(x, 0, 1, height);
    }
    g.fillRect(x, 0, 1, height);
    increment *= kLineSpacing;
  }
}
