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

#include "modulation_meter.h"

#include "open_gl_multi_quad.h"
#include "synth_gui_interface.h"
#include "shaders.h"
#include "synth_section.h"
#include "synth_slider.h"
#include "text_look_and_feel.h"

ModulationMeter::ModulationMeter(const vital::Output* mono_total, const vital::Output* poly_total,
                                 const SynthSlider* slider, OpenGlMultiQuad* quads, int index) :
        mono_total_(mono_total), poly_total_(poly_total), destination_(slider),
        quads_(quads), index_(index), mod_percent_(0.0), modulated_(false),
        rotary_(slider->isRotary() && !slider->isTextOrCurve()),
        vertical_(!rotary_ && (slider->getSliderStyle() == Slider::LinearBarVertical || slider->isTextOrCurve())) {

  if (vertical_)
    quads->setRotatedCoordinates(index, -1.0f, -1.0f, 2.0f, 2.0f);

  setInterceptsMouseClicks(false, false);
  updateDrawing(false);
}

ModulationMeter::~ModulationMeter() { }

void ModulationMeter::resized() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent) {
    // The meter is named after its destination slider, so the connection list that
    // decides whether it draws is the destination one. Asking for the source list
    // left every ring permanently collapsed.
    std::vector<vital::ModulationConnection*> connections;
    connections = parent->getSynth()->getDestinationConnections(getName().toStdString());
    setModulated(!connections.empty());
  }

  if (isVisible())
    setVertices();
  else
    collapseVertices();
}

void ModulationMeter::setActive(bool active) {
  if (active)
    setVertices();
  else
    collapseVertices();
}

Rectangle<float> ModulationMeter::getMeterBounds(Rectangle<float> bounds) const {
  if (rotary_) {
    const float scale = destination_->getKnobSizeScale();
    const float diameter = destination_->findValue(Skin::kKnobModMeterArcSize) * scale +
                           destination_->findValue(Skin::kKnobModMeterArcThickness) * (1.0f - scale);
    return bounds.withSizeKeepingCentre(diameter, diameter)
                 .translated(0.0f, destination_->findValue(Skin::kKnobOffset));
  }

  if (destination_->isTextOrCurve())
    return bounds;

  const float cross_size = vertical_ ? bounds.getWidth() : bounds.getHeight();
  const float meter_width = std::min(cross_size, jlimit(1.0f, 3.0f, cross_size * 0.26f));
  const float slider_width = std::max<float>(SynthSlider::kMinimumLinearWidth,
                                            SynthSlider::kLinearWidthPercent * cross_size);
  const float side_room = (cross_size - slider_width) * 0.5f;
  // Narrow controls can share the slider track when there is no room beside it.
  const float inset = side_room >= meter_width + 1.0f ? side_room - meter_width - 1.0f
                                                     : (cross_size - meter_width) * 0.5f;
  if (vertical_)
    return bounds.withX(bounds.getX() + inset).withWidth(meter_width);
  return bounds.withY(bounds.getY() + inset).withHeight(meter_width);
}

void ModulationMeter::setVertices() {
  Component* parent = getParentComponent();
  if (parent == nullptr || parent->getWidth() <= 0 || parent->getHeight() <= 0)
    return;

  // Resolve the position again after a viewport scroll or an EQ band switch.
  const auto bounds = parent->getLocalArea(destination_, destination_->getModulationMeterBounds()).toFloat();
  if (bounds.isEmpty()) {
    collapseVertices();
    return;
  }

  const auto meter = getMeterBounds(bounds);
  const float x_scale = 2.0f / parent->getWidth();
  const float y_scale = 2.0f / parent->getHeight();
  quads_->setQuad(index_, meter.getX() * x_scale - 1.0f, 1.0f - meter.getBottom() * y_scale,
                 meter.getWidth() * x_scale, meter.getHeight() * y_scale);
}

void ModulationMeter::collapseVertices() {
  quads_->setQuad(index_, 0.0f, 0.0f, 0.0f, 0.0f);
  mod_percent_ = 0.0f;
}

void ModulationMeter::setAmountQuadVertices(OpenGlQuad& quad) {
  Rectangle<float> meter_bounds = getMeterBounds(getLocalBounds().toFloat());
  if (rotary_)
    meter_bounds.expand(2.0f, 2.0f);

  float width = getWidth();
  float height = getHeight();
  float left = 2.0f * meter_bounds.getX() / width - 1.0f;
  float bottom = 1.0f - 2.0f * meter_bounds.getBottom() / height;

  bool vertical_bar = destination_->getSliderStyle() == Slider::LinearBarVertical || destination_->isTextOrCurve();
  if (vertical_bar)
    quad.setRotatedCoordinates(0, -1.0f, -1.0f, 2.0f, 2.0f);
  else
    quad.setCoordinates(0, -1.0f, -1.0f, 2.0f, 2.0f);

  if (rotary_)
    quad.setQuad(0, left, bottom, 2.0f * meter_bounds.getWidth() / width, 2.0f * meter_bounds.getHeight() / height);
  else if (vertical_bar) {
    float thickness = 2.0f / width;
    quad.setQuad(0, left, bottom, thickness, 2.0f * meter_bounds.getHeight() / height);
  }
  else {
    float thickness = 2.0f / height;
    quad.setQuad(0, left, bottom + 2.0f * meter_bounds.getHeight() / height - thickness,
                 2.0f * meter_bounds.getWidth() / width, thickness);
  }
}

void ModulationMeter::updateDrawing(bool use_poly) {
  const float minimum = destination_->getMinimum();
  const float range = destination_->getMaximum() - minimum;
  if (range <= 0.0f) {
    collapseVertices();
    return;
  }

  const float base = destination_->getValue();
  vital::poly_float value = base;
  if (mono_total_ && mono_total_->owner->enabled())
    value = mono_total_->trigger_value;
  if (use_poly && poly_total_ && poly_total_->owner->enabled())
    value += poly_total_->trigger_value;

  setVertices();
  mod_percent_ = vital::utils::clamp((value - minimum) * (1.0f / range), 0.0f, 1.0f);
  quads_->setShaderValue(index_, jlimit(0.0f, 1.0f, (base - minimum) / range), 0);
  quads_->setShaderValue(index_, mod_percent_[0], 1);
  quads_->setShaderValue(index_, mod_percent_[1], 2);
  quads_->setShaderValue(index_, vertical_ ? 1.0f : 0.0f, 3);
}

void ModulationMeter::setModulationAmountQuad(OpenGlQuad& quad, float amount, bool bipolar) {
  float range = destination_->getMaximum() - destination_->getMinimum();
  float knob_percent = (destination_->getValue() - destination_->getMinimum()) / range;

  float min_percent = std::min(knob_percent + amount, knob_percent);
  float max_percent = std::max(knob_percent + amount, knob_percent);
  if (bipolar) {
    min_percent = std::min(knob_percent + amount * 0.5f, knob_percent - amount * 0.5f);
    max_percent = std::max(knob_percent + amount * 0.5f, knob_percent - amount * 0.5f);
  }

  if (rotary_) {
    if (&destination_->getLookAndFeel() == TextLookAndFeel::instance()) {
      min_percent = vital::utils::interpolate(-vital::kPi, 0.0f, min_percent);
      max_percent = vital::utils::interpolate(-vital::kPi, 0.0f, max_percent);
    }
    else {
      float angle = SynthSlider::kRotaryAngle;
      min_percent = vital::utils::interpolate(-angle, angle, min_percent);
      max_percent = vital::utils::interpolate(-angle, angle, max_percent);
      min_percent = std::max(-angle, min_percent);
      max_percent = std::min(angle, max_percent);
    }
  }

  quad.setShaderValue(0, min_percent, 0);
  quad.setShaderValue(0, max_percent, 1);
  quad.setShaderValue(0, min_percent, 2);
  quad.setShaderValue(0, max_percent, 3);
}
