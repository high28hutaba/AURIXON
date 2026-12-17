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

#include "bend_section.h"

#include "skin.h"
#include "fonts.h"
#include "synth_gui_interface.h"
#include "sound_engine.h"
#include "synth_slider.h"

namespace {
  // 1.6.4 has dedicated WheelMarker / WheelLine defaults that are far brighter
  // than this theme's Widget Primary 1 / Accent 1, which resolve to a near-black
  // teal. A fixed multiplier still left the thumb at #43575E, so the colour is
  // normalised instead: push the brightest channel to a target level and leave
  // anything already that bright alone, so an imported theme keeps its palette.
  constexpr float kWheelMarkerLevel = 1.0f;
  // Measured off 1.6.4's wheel: the ribs read 144..167 on Acidic against a
  // 48/48/36 body, where 0.75 put them at 176..190 and the strip looked lit
  // rather than shaded.
  constexpr float kWheelRibLevel = 0.66f;
  constexpr float kWheelGlowAlpha = 0.30f;
  constexpr float kWheelGlowRadiusRatio = 0.42f;
  // The theme's Widget Primary 1 is a saturated mint. 1.6.4's WheelMarker is the
  // same hue pushed most of the way to white, so the thumb reads as a lit bar
  // rather than a neon stripe.
  constexpr float kWheelMarkerWhiten = 0.55f;
  // At rest the mod wheel sits at the very end of its travel, where the fade
  // curve reaches zero and the thumb blended into the body. A floor keeps the
  // marker readable at every position while still letting it dim toward the
  // ends. 1.6.4 has no floor; this is a deliberate legibility change.
  constexpr float kWheelMarkerMinAlpha = 0.70f;
  // Hover lift. The wheel is a cached image, so SynthSlider::mouseEnter /
  // mouseExit already call redoImage() -- paint just has to look at the state.
  constexpr float kWheelHoverMarkerLift = 0.22f;
  constexpr float kWheelHoverRibLift = 0.18f;
  constexpr float kWheelHoverBodyLift = 0.10f;

  Colour normalizeWheelColour(Colour color, float target) {
    float max_channel = jmax(color.getFloatRed(), jmax(color.getFloatGreen(), color.getFloatBlue()));
    float scale = 1.0f;
    if (max_channel > 0.0f && max_channel < target)
      scale = target / max_channel;
    return Colour::fromFloatRGBA(jmin(1.0f, color.getFloatRed() * scale),
                                 jmin(1.0f, color.getFloatGreen() * scale),
                                 jmin(1.0f, color.getFloatBlue() * scale),
                                 color.getFloatAlpha());
  }

  Colour whitenWheelColour(Colour color, float amount) {
    return Colour::fromFloatRGBA(color.getFloatRed() + (1.0f - color.getFloatRed()) * amount,
                                 color.getFloatGreen() + (1.0f - color.getFloatGreen()) * amount,
                                 color.getFloatBlue() + (1.0f - color.getFloatBlue()) * amount,
                                 color.getFloatAlpha());
  }
}

ControlWheel::ControlWheel(String name) : SynthSlider(std::move(name)), parent_(nullptr) {
  paintToImage(true);
  setValue(0.0f);
  setSliderStyle(LinearBarVertical);
  setSensitivity(0.5f);
}

void ControlWheel::paintLine(Graphics& g, float y_percent, Colour line_color, Colour fill_color, bool glow) {
  static constexpr float kLineWidthRatio = 0.165f;
  static constexpr float kFadeRatio = 0.12f;
  // The marker is a fixed-height pill, not a scaled rib. Adding the corner
  // radius to its height made it 17 px tall at the end of the travel and 10 px
  // in the middle, so the mod wheel's thumb read as a second body rather than a
  // marker. 1.6.4's thumb is the same height at every position.
  static constexpr float kMarkerMinHeight = 10.0f;

  float buffer = getWidth() * kBufferWidthRatio;
  float width = getWidth() - 2.0f * buffer;
  float height = getHeight() - 4.0f * buffer;
  float end_radians = vital::kPi / 2.0f;
  float radians = 2.0f * end_radians * y_percent - end_radians;

  if (radians > vital::kPi * 0.6f || radians < -vital::kPi * 0.6f)
    return;

  float sin_value = sinf(radians);
  float cos_value = cosf(radians);
  float y = 2.0f * buffer + height * 0.5f + sin_value * height * 0.45f;

  float round_amount = fabsf(sin_value) * getWidth() * kWheelRoundAmountRatio;
  float line_height = cos_value * height * kLineWidthRatio;

  float distance_from_edge = std::min(y - 2.0f * buffer, height + 2.0f * buffer - y);
  float alpha = std::max(0.0f, std::min(1.0f, distance_from_edge / (height * kFadeRatio)));

  // The marker is one solid pill at every position. The rib shape below is two
  // stacked faces, and reusing it here collapsed the marker to a hairline as
  // soon as the sine left zero -- the mod wheel sits near the end of its travel
  // at rest and its thumb was invisible because of it.
  if (glow) {
    float bar_height = std::max(kMarkerMinHeight, line_height);
    alpha = std::max(alpha, kWheelMarkerMinAlpha);
    g.setColour(fill_color.interpolatedWith(line_color, alpha));
    g.fillRoundedRectangle(buffer, y - bar_height * 0.5f, width, bar_height,
                           bar_height * 0.5f);

    float center_x = buffer + width * 0.5f;
    float glow_radius = width * kWheelGlowRadiusRatio;
    ColourGradient halo(line_color.withAlpha(kWheelGlowAlpha * alpha), center_x, y,
                        line_color.withAlpha(0.0f), center_x + glow_radius, y, true);
    g.setGradientFill(halo);
    g.fillRect(center_x - glow_radius, y - glow_radius,
               2.0f * glow_radius, 2.0f * glow_radius);
    return;
  }

  // Ribs keep the two faces so the wheel still reads as a curved surface: a lit
  // upper face with the shaded body drawn over it.
  float offset = (line_height + round_amount) / 2.0f;
  float bar_height = std::max(0.0f, line_height + round_amount);
  g.setColour(fill_color.interpolatedWith(line_color, alpha));
  g.fillRoundedRectangle(buffer, y - offset, width, bar_height, round_amount);

  g.setColour(fill_color);
  if (sin_value > 0.0f)
    y -= round_amount;
  else
    y += line_height;

  g.fillRoundedRectangle(buffer, y - offset, width, 2.0f * round_amount, round_amount);
}

void ControlWheel::paint(Graphics& g) {
  static constexpr int kNumLines = 6;
  static constexpr float kRotatePercent = 0.8f;

  float round_amount = getWidth() * kContainerRoundAmountRatio;

  // Vital 1.5 gives the wheels their own WheelFill, which an imported theme is
  // free to leave transparent; 1.0.6's Secondary 1 is the white-key colour and
  // the same slot cannot carry both. Linear Slider is the one slot the Keyboard
  // section never draws, so the wheel body rides on it.
  Colour background = findColour(Skin::kLinearSlider, true);
  // Neo Minimal leaves WheelFill at alpha 0, and 1.6.4 then draws no body at
  // all -- the wheel disappears into the panel and only the marker survives.
  // That leaves nothing to grab in 1.0.6's horizontal wheel strip, so a
  // transparent WheelFill falls back to the section background rather than the
  // panel body: the darker slot reads as a recess instead of a flat patch of
  // panel. This is the one place AURIXON deliberately differs from 1.6.4.
  if (background.getAlpha() == 0)
    background = findColour(Skin::kBackground, true);
  Colour line_color = normalizeWheelColour(findColour(Skin::kWidgetAccent1, true), kWheelRibLevel);
  Colour fill_color = background;
  Colour marker_color = whitenWheelColour(
      normalizeWheelColour(findColour(Skin::kWidgetPrimary1, true), kWheelMarkerLevel),
      kWheelMarkerWhiten);
  // The wheel paints into a cached image, so a hover change only shows up
  // because SynthSlider::mouseEnter / mouseExit call redoImage(). Both wheels
  // were pixel-identical hovered and idle before this.
  bool hovered = isMouseOverOrDragging();
  if (hovered) {
    marker_color = marker_color.brighter(kWheelHoverMarkerLift);
    line_color = line_color.brighter(kWheelHoverRibLift);
    background = background.brighter(kWheelHoverBodyLift);
  }
  // Same story for the ribs: 1.5 disables WheelLine with alpha 0 and draws only
  // the marker, while 1.0.6 painted all six bars in the accent colour.
  bool draw_ribs = line_color.getAlpha() > 0;

  float buffer = getWidth() * kBufferWidthRatio;
  g.setColour(background);
  g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(buffer, buffer), round_amount);

  float t = 1.0f - (getValue() - getMinimum()) / (getMaximum() - getMinimum());
  t = (t - 0.5f) * kRotatePercent + 0.5f;
  float ratio_spacing = 1.0f / kNumLines;
  for (int i = kNumLines; t + ratio_spacing * i >= 0.5f; --i) {
    float ratio = t + ratio_spacing * i;
    if (i == 0)
      paintLine(g, ratio, marker_color, fill_color, true);
    else if (draw_ribs)
      paintLine(g, ratio, line_color, fill_color);
  }

  for (int i = -kNumLines; t + ratio_spacing * i < 0.5f; ++i) {
    float ratio = t + ratio_spacing * i;
    if (i == 0)
      paintLine(g, ratio, marker_color, fill_color, true);
    else if (draw_ribs)
      paintLine(g, ratio, line_color, fill_color);
  }

  g.setColour(findColour(Skin::kBody, true));
  Path erase;
  erase.addRectangle(getLocalBounds().toFloat());
  erase.setUsingNonZeroWinding(false);
  erase.addRoundedRectangle(getLocalBounds().toFloat().reduced(buffer, buffer), round_amount);
  g.fillPath(erase);

  g.setColour(findColour(Skin::kShadow, true));
  Path shadow;
  shadow.addRoundedRectangle(getLocalBounds().toFloat(), round_amount);
  shadow.setUsingNonZeroWinding(false);
  shadow.addRoundedRectangle(getLocalBounds().toFloat().reduced(buffer, buffer), round_amount);
  g.fillPath(shadow);

  // Explicit hover edge. The body lift alone is a couple of levels on a dark
  // theme and impossible to see; the outline is what actually confirms the
  // pointer is on the control.
  if (hovered) {
    g.setColour(marker_color.withAlpha(0.35f));
    g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(buffer, buffer).reduced(0.5f),
                           round_amount, 1.0f);
  }
}

void ControlWheel::resized() {
  SynthSlider::resized();
  // The wheel paints into a cached image. setBounds fires resized, but the cache
  // keeps the old size unless it is rebuilt here, which left the marker drawn at
  // its previous position -- the mod wheel's thumb vanished entirely when the
  // two wheels moved from stacked to side by side.
  redoImage();
}

void ControlWheel::parentHierarchyChanged() {
  if (parent_ == nullptr)
    parent_ = findParentComponentOfClass<SynthGuiInterface>();

  SynthSlider::parentHierarchyChanged();
}

ModWheel::ModWheel() : ControlWheel("mod_wheel") { }

PitchWheel::PitchWheel() : ControlWheel("pitch_wheel") { }

void PitchWheel::mouseUp(const MouseEvent& e) {
  SynthSlider::mouseUp(e);
  setValue(0.0, sendNotification);
}

BendSection::BendSection(const String& name) : SynthSection(name) {
  pitch_wheel_ = std::make_unique<PitchWheel>();
  addSlider(pitch_wheel_.get());
  pitch_wheel_->setPopupPlacement(BubbleComponent::above);

  mod_wheel_ = std::make_unique<ModWheel>();
  addSlider(mod_wheel_.get());
  mod_wheel_->setPopupPlacement(BubbleComponent::above);

  setSkinOverride(Skin::kKeyboard);
}

BendSection::~BendSection() = default;

void BendSection::paintBackground(Graphics& g) {
  paintBody(g);
  paintBorder(g);
  paintOpenGlChildrenBackgrounds(g);
  paintKnobShadows(g);
}

void BendSection::resized() {
  int widget_margin = getWidgetMargin();
  const int wheel_height = std::max(0, getHeight() - 2 * widget_margin);
  const int left_width = (getWidth() + 1) / 2;
  const int right_width = getWidth() - left_width;
  const int available_width = std::max(0, right_width - 2 * widget_margin);
  const int wheel_width = std::min(available_width, std::max(12, (int)std::round(wheel_height * 0.39f)));
  pitch_wheel_->setBounds((left_width - wheel_width) / 2, widget_margin, wheel_width, wheel_height);
  mod_wheel_->setBounds(left_width + (right_width - wheel_width) / 2, widget_margin, wheel_width, wheel_height);

  SynthSection::resized();
}

void BendSection::sliderValueChanged(Slider* changed_slider) {
  SynthSection::sliderValueChanged(changed_slider);
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return;

  if (changed_slider == mod_wheel_.get())
    parent->getSynth()->modWheelGuiChanged(changed_slider->getValue());
  else if (changed_slider == pitch_wheel_.get())
    parent->getSynth()->pitchWheelGuiChanged(changed_slider->getValue());
}
