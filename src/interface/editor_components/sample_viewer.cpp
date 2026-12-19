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

#include "sample_viewer.h"

#include "skin.h"
#include "synth_gui_interface.h"

SampleViewer::SampleViewer(int slot) : OpenGlLineRenderer(kResolution), bottom_(kResolution),
                               playheads_(vital::kMaxPolyphony, Shaders::kColorFragment),
                               dragging_overlay_(Shaders::kColorFragment) {
  addAndMakeVisible(bottom_);
  animate_ = false;
  active_ = true;
  sampler_slot_ = slot;
  sample_phase_output_ = nullptr;
  last_phase_ = 0.0f;
  last_voice_ = 0.0f;
  sample_ = nullptr;
  dragging_audio_file_ = false;
  addBottomRoundedCorners();

  dragging_overlay_.setTargetComponent(this);
  playheads_.setTargetComponent(this);
                                 
  setFill(true);
  bottom_.setFill(true);
  setLineWidth(2.0f);
  bottom_.setLineWidth(2.0f);
}

SampleViewer::~SampleViewer() { }

void SampleViewer::audioFileLoaded(const File& file) {
  for (Listener* listener : listeners_)
    listener->sampleLoaded(file);
  
  setLinePositions();
}

void SampleViewer::repaintAudio() {
  dragging_audio_file_ = false;
  setLinePositions();
}

void SampleViewer::setLinePositions() {
  if (sample_ == nullptr)
    return;

  double sample_length = sample_->originalLength();
  const vital::mono_float* buffer = sample_->buffer();
  float center = getHeight() / 2.0f;
  for (int i = 0; i < kResolution; ++i) {
    int start_index = std::min<int>(sample_length * i / kResolution, sample_length);
    int end_index = std::min<int>((sample_length * (i + 1) + kResolution - 1) / kResolution, sample_length);
    float top = 0.0f;
    float bottom = 0.0f;
    for (int sample = start_index; sample < end_index; ++sample) {
      top = std::max(top, buffer[sample]);
      bottom = std::min(bottom, buffer[sample]);
    }
    setYAt(i, center - top * center);
    bottom_.setYAt(i, center - bottom * center);
  }
}

std::string SampleViewer::getName() {
  if (sample_)
    return sample_->getName();
  return "";
}

void SampleViewer::resized() {
  bottom_.setBounds(getLocalBounds());
  dragging_overlay_.setColor(findColour(Skin::kOverlayScreen, true));

  for (int i = 0; i < kResolution; ++i) {
    float t = i / (kResolution - 1.0f);
    setXAt(i, getWidth() * t);
    bottom_.setXAt(i, getWidth() * t);
  }

  if (sample_phase_output_ == nullptr) {
    SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
    if (parent)
      sample_phase_output_ = parent->getSynth()->getStatusOutput(vital::sampleControlPrefix(sampler_slot_) + "phase");
  }

  OpenGlLineRenderer::resized();
  setLinePositions();
}

void SampleViewer::render(OpenGlWrapper& open_gl, bool animate) {
  animate_ = animate;

  // The preview is two mirrored halves, one per channel, and each fills from its
  // curve back to the centre line. Two full-alpha layers over the same pixels
  // turned the sample view into a solid band where 1.6.4 keeps the peaks
  // readable over a dim body.
  static constexpr float kSampleFillScale = 0.55f;
  Colour fill_faded;
  Colour fill_solid;

  float boost_amount = findValue(Skin::kWidgetLineBoost);
  float fill_boost_amount = findValue(Skin::kWidgetFillBoost);
  setBoostAmount(boost_amount);
  bottom_.setBoostAmount(boost_amount);
  setFillBoostAmount(fill_boost_amount);
  bottom_.setFillBoostAmount(fill_boost_amount);
  const bool themed = !findColour(Skin::kThemeLighting, true).isTransparent();
  useThemeFillGradient(isActive());
  bottom_.useThemeFillGradient(isActive());
  setGlowAmount(isActive() ? (themed ? 0.82f : 0.09f) : 0.0f);
  bottom_.setGlowAmount(isActive() ? (themed ? 0.82f : 0.09f) : 0.0f);
  
  if (sample_ == nullptr)
    return;

  int sample_length = sample_->originalLength();
  if (sample_phase_output_ == nullptr || sample_length == 0)
    return;

  vital::poly_float encoded_phase = sample_phase_output_->value();
  std::pair<vital::poly_float, vital::poly_float> decoded = vital::utils::decodePhaseAndVoice(encoded_phase);
  vital::poly_float phase = decoded.first;
  vital::poly_float voice = decoded.second;

  vital::poly_mask switch_mask = vital::poly_float::notEqual(voice, last_voice_);
  vital::poly_float phase_reset = vital::utils::max(0.0f, phase);
  last_phase_ = vital::utils::maskLoad(last_phase_, phase_reset, switch_mask);

  if (!sample_phase_output_->isClearValue(phase) && vital::poly_float::notEqual(phase, 0.0f).anyMask() != 0) {
    vital::poly_float phase_delta = vital::poly_float::abs(phase - last_phase_);
    vital::poly_float decay = vital::poly_float(1.0f) - phase_delta * kSpeedDecayMult;
    decay = vital::utils::clamp(decay, kBoostDecay, 1.0f);
    decayBoosts(decay);
    bottom_.decayBoosts(decay);

    if (animate_) {
      boostRange(last_phase_, phase, 0, decay);
      bottom_.boostRange(last_phase_, phase, 0, decay);
    }
  }
  else {
    decayBoosts(kBoostDecay);
    bottom_.decayBoosts(kBoostDecay);
  }

  last_phase_ = phase;
  last_voice_ = voice;

  float fill_fade = 0.0f;
  if (parent_)
    fill_fade = parent_->findValue(Skin::kWidgetFillFade);

  Colour line, fill;
  if (isActive()) {
    line = findColour(Skin::kWidgetPrimary2, true);
    fill = findColour(Skin::kWidgetSecondary2, true);
  }
  else {
    line = findColour(Skin::kWidgetPrimaryDisabled, true);
    fill = findColour(Skin::kWidgetSecondaryDisabled, true);
  }

  setColor(line);
  bottom_.setColor(line);
  fill_faded = fill.withMultipliedAlpha((1.0f - fill_fade) * kSampleFillScale);
  fill_solid = fill.withMultipliedAlpha(kSampleFillScale);
  setFillColors(fill_faded, fill_solid);
  bottom_.setFillColors(fill_faded, fill_solid);
  
  drawLines(open_gl, false);
  bottom_.drawLines(open_gl, false);

  if (isActive()) {
    line = findColour(Skin::kWidgetPrimary1, true);
    fill = findColour(Skin::kWidgetSecondary1, true);
  }
  else {
    line = findColour(Skin::kWidgetPrimaryDisabled, true);
    fill = findColour(Skin::kWidgetSecondaryDisabled, true);
  }
  
  setColor(line);
  bottom_.setColor(line);
  fill_faded = fill.withMultipliedAlpha((1.0f - fill_fade) * kSampleFillScale);
  fill_solid = fill.withMultipliedAlpha(kSampleFillScale);
  setFillColors(fill_faded, fill_solid);
  bottom_.setFillColors(fill_faded, fill_solid);
  
  drawLines(open_gl, anyBoostValue());
  bottom_.drawLines(open_gl, anyBoostValue());

  if (animate && isActive() && getWidth() > 0) {
    const float width = 2.0f / getWidth();
    int count = 0;
    if (auto* parent = findParentComponentOfClass<SynthGuiInterface>()) {
      const auto positions = parent->getSynth()->getWaveformPlayheads(sampler_slot_, false);
      std::array<float, vital::kMaxPolyphony> drawn {};
      for (int voice_index = 0; voice_index < positions.count; ++voice_index) {
        const float left = jlimit(-1.0f, 1.0f - width, -1.0f + 2.0f * positions.positions[voice_index] - width * 0.5f);
        const auto same_pixel = [&](float previous) { return std::abs(left - previous) < width; };
        if (std::any_of(drawn.begin(), drawn.begin() + count, same_pixel))
          continue;
        drawn[count] = left;
        playheads_.setQuad(count++, left, -1.0f, width, 2.0f);
      }
    }
    if (count > 0) {
      playheads_.setColor(line.withAlpha(0.75f));
      playheads_.setNumQuads(count);
      playheads_.render(open_gl, animate);
    }
  }

  if (dragging_audio_file_)
    dragging_overlay_.render(open_gl, animate);
  renderCorners(open_gl, animate);
}
