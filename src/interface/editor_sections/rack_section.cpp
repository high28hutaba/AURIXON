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

#include "rack_section.h"

#include "fonts.h"
#include "rack_module.h"
#include "synth_button.h"
#include "synth_slider.h"
#include "synth_strings.h"
#include "text_look_and_feel.h"
#include "text_selector.h"

namespace {
  constexpr int kRowNumberWidth = 18;
  constexpr int kOnWidth = 34;
  constexpr int kTypeWidth = 86;
  constexpr int kMeterWidth = 12;

  std::string rackParameter(int slot, const char* suffix) {
    return "rack_" + std::to_string(slot + 1) + "_" + suffix;
  }
}

RackSection::RackSection(std::function<float(int)> level_provider) : SynthSection("rack"),
                                                                     level_provider_(std::move(level_provider)) {
  for (int i = 0; i < vital::kNumRackSlots; ++i) {
    Slot& slot = slots_[i];

    slot.on = std::make_unique<SynthButton>(rackParameter(i, "on"));
    addButton(slot.on.get());
    slot.on->setButtonText("ON");
    slot.on->setToggleBodyButton();

    slot.type = std::make_unique<TextSelector>(rackParameter(i, "type"));
    addSlider(slot.type.get());
    slot.type->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
    slot.type->setLookAndFeel(TextLookAndFeel::instance());
    slot.type->setStringLookup(strings::kRackTypeNames);
    slot.type->setLongStringLookup(strings::kRackTypeNames);

    slot.a = std::make_unique<SynthSlider>(rackParameter(i, "a"));
    addSlider(slot.a.get());
    slot.a->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

    slot.b = std::make_unique<SynthSlider>(rackParameter(i, "b"));
    addSlider(slot.b.get());
    slot.b->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

    slot.c = std::make_unique<SynthSlider>(rackParameter(i, "c"));
    addSlider(slot.c.get());
    slot.c->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

    slot.d = std::make_unique<SynthSlider>(rackParameter(i, "d"));
    addSlider(slot.d.get());
    slot.d->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

    slot.meter = std::make_unique<RackLevelMeter>(i);
    addOpenGlComponent(slot.meter.get());
    int index = i;
    std::function<float(int)> provider = level_provider_;
    slot.meter->setLevelProvider([provider, index]() {
      return provider ? provider(index) : 0.0f;
    });
  }

  setSkinOverride(Skin::kAllEffects);
  setOpaque(false);
}

RackSection::~RackSection() = default;

String RackSection::legendForType(int type) {
  switch (type) {
    case vital::RackModule::kRingMod:
      return "FREQ / MIX / SHAPE / STEREO";
    case vital::RackModule::kFreqShift:
      return "SHIFT / MIX / SPREAD / TONE";
    case vital::RackModule::kStereoImage:
      return "WIDTH / BASS / MIX / ROTATE";
    case vital::RackModule::kWaveshaper:
      return "DRIVE / BEND / FOLD / MIX";
    default:
      return "SLOT OFF";
  }
}

void RackSection::paintBackground(Graphics& g) {
  SynthSection::paintBackground(g);
  setLabelFont(g);

  int widget_margin = findValue(Skin::kWidgetMargin);
  int title_width = getTitleWidth();
  int knob_height = knobHeight();
  int label_height = getTextComponentHeight();

  Colour text_color = findColour(Skin::kTextComponentText, true);
  Colour dim_color = findColour(Skin::kWidgetPrimaryDisabled, true);

  for (int i = 0; i < vital::kNumRackSlots; ++i) {
    Slot& slot = slots_[i];
    if (slot.a == nullptr)
      continue;

    int row_y = slot.a->getY();
    int row_height = rowHeight();
    Rectangle<int> number_bounds(title_width, row_y, kRowNumberWidth, row_height);

    g.setColour(isActive() ? text_color : dim_color);
    g.setFont(getLabelFont());
    g.drawText(String(i + 1), number_bounds, Justification::centred, false);

    int type = (int)std::round(slot.type->getValue());
    Rectangle<int> legend_bounds(slot.a->getX(), row_y + row_height - label_height - widget_margin,
                                 slot.d->getRight() - slot.a->getX(), label_height);
    bool active = isActive() && slot.on->getToggleState();
    Colour legend_color = active ? text_color : text_color.withMultipliedAlpha(0.5f);
    g.setColour(legend_color);
    g.drawText(legendForType(type), legend_bounds, Justification::centredLeft, false);
    drawTextComponentBackground(g, slot.type->getBounds(), true);
  }
}

void RackSection::resized() {
  int widget_margin = findValue(Skin::kWidgetMargin);
  int title_width = getTitleWidth();
  int knob_height = knobHeight();
  int row_height = rowHeight();

  Rectangle<int> area = getLocalBounds().withTrimmedLeft(title_width).reduced(widget_margin);
  int control_width = kRowNumberWidth + kOnWidth + kTypeWidth + 3 * widget_margin;
  int meter_x = area.getRight() - kMeterWidth;
  int knob_area_width = meter_x - area.getX() - control_width - widget_margin;

  for (int i = 0; i < vital::kNumRackSlots; ++i) {
    Slot& slot = slots_[i];
    int row_y = area.getY() + i * row_height;

    int x = area.getX() + kRowNumberWidth;
    slot.on->setBounds(x, row_y + widget_margin, kOnWidth, knob_height - 2 * widget_margin);
    x += kOnWidth + widget_margin;
    slot.type->setBounds(x, row_y + widget_margin, kTypeWidth, knob_height - 2 * widget_margin);
    x += kTypeWidth + widget_margin;

    Rectangle<int> knob_area(x, row_y, knob_area_width, knob_height);
    placeKnobsInArea(knob_area, { slot.a.get(), slot.b.get(), slot.c.get(), slot.d.get() });

    slot.meter->setBounds(meter_x, row_y + widget_margin, kMeterWidth, row_height - 2 * widget_margin);
  }

  SynthSection::resized();
}

void RackSection::sliderValueChanged(Slider* changed_slider) {
  for (int i = 0; i < vital::kNumRackSlots; ++i) {
    if (changed_slider == slots_[i].type.get()) {
      repaintBackground();
      break;
    }
  }

  SynthSection::sliderValueChanged(changed_slider);
}

void RackSection::setActive(bool active) {
  SynthSection::setActive(active);
  repaintBackground();
}
