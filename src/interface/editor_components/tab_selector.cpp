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

#include "tab_selector.h"

#include "fonts.h"
#include "skin.h"

TabSelector::TabSelector(String name) : Slider(name), font_height_percent_(kDefaultFontHeightPercent),
                                         font_size_(0.0f), active_(true) {
  image_component_.setComponent(this);
  image_component_.setScissor(true);

  setTextBoxStyle(Slider::NoTextBox, true, 0, 0);
  setColour(Slider::backgroundColourId, Colour(0xff303030));
  setColour(Slider::textBoxOutlineColourId, Colour(0x00000000));
  setRange(0, 1, 1);
}

void TabSelector::paint(Graphics& g) {
  // 1.6.4 runs a 3 px bar along the top of a 48 px strip -- 6.25% -- and lights
  // only the selected tab's segment in Tab Selector Primary. 1.0.6 painted the
  // whole strip in Lighten Screen first, which laid a pale band across every
  // theme's header; on the reference the unselected part of the strip is simply
  // the header background.
  static constexpr float kLightHeightPercent = 0.0625f;
  int selected = getValue();
  int num_types = getMaximum() - getMinimum() + 1;
  int from_highlight = getTabX(selected);
  int to_highlight = getTabX(selected + 1);
  int light_height = std::max<int>(std::round(getHeight() * kLightHeightPercent), 2);

  Colour highlight_color = findColour(Skin::kTabSelectorPrimary, true);
  Colour unselected_text = findColour(Skin::kTabSelectorSecondary, true);
  if (!active_) {
    highlight_color = highlight_color.withSaturation(0.0f);
    unselected_text = unselected_text.withSaturation(0.0f);
  }

  const Colour light = findColour(Skin::kTabGlow, true);
  if (active_ && !light.isTransparent()) {
    const float falloff = static_cast<float>(jmax(6, 4 * light_height));
    ColourGradient glow(light.withMultipliedAlpha(0.65f), 0.0f, 0.0f,
                        light.withAlpha(0.0f), 0.0f, falloff, false);
    glow.addColour(0.35, light.withMultipliedAlpha(0.30f));
    g.setGradientFill(glow);
    g.fillRect(static_cast<float>(from_highlight), 0.0f,
               static_cast<float>(to_highlight - from_highlight), falloff);
  }
  g.setColour(highlight_color);
  g.fillRect(from_highlight, 0, to_highlight - from_highlight, light_height);

  float point_height = font_size_;
  if (point_height <= 0.0f)
    point_height = getHeight() * font_height_percent_;
  Font base_font = Fonts::instance()->proportional_light().withPointHeight(point_height);
  for (int i = 0; i < num_types && i < names_.size(); ++i) {
    std::string name = names_[i];
    int from_x = getTabX(i);
    int to_x = getTabX(i + 1);
    g.setColour(i == selected ? highlight_color : unselected_text);

    // Vital 1.6.4 never truncates a tab; 1.0.6 lets JUCE drop an ellipsis in
    // ("ADVAN..." for ADVANCED) whenever the strip is a few pixels short. Fit
    // the one tab that does not fit instead, and keep the string whole.
    Font tab_font = base_font;
    float available = to_x - from_x - 4.0f;
    float text_width = tab_font.getStringWidthFloat(String(name));
    if (text_width > available && text_width > 0.0f)
      tab_font = tab_font.withPointHeight(tab_font.getHeight() * available / text_width);
    g.setFont(tab_font);

    g.drawText(name, from_x, 0, to_x - from_x, getHeight(), Justification::centred, false);
  }
}

void TabSelector::mouseEvent(const juce::MouseEvent &e) {
  float x = e.getPosition().getX();
  int index = x * (getMaximum() + 1) / getWidth();
  setValue(index);
}

void TabSelector::mouseDown(const juce::MouseEvent &e) {
  mouseEvent(e);
}

void TabSelector::mouseDrag(const juce::MouseEvent &e) {
  mouseEvent(e);
}

void TabSelector::mouseUp(const juce::MouseEvent &e) {
  mouseEvent(e);
}

int TabSelector::getTabX(int position) {
  int num_types = getMaximum() - getMinimum() + 1;
  return std::round(float((getWidth() + 1) * position) / num_types);
}

