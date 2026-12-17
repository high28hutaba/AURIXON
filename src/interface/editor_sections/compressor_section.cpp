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

#include "compressor_section.h"

#include "compressor.h"
#include "compressor_editor.h"
#include "effect_graph_style.h"
#include "skin.h"
#include "fonts.h"
#include "synth_button.h"
#include "synth_slider.h"
#include "text_look_and_feel.h"

CompressorSection::CompressorSection(const String& name, int instance) : SynthSection(name) {
  release_ = std::make_unique<SynthSlider>("compressor_release");
  addSlider(release_.get());
  release_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  mix_ = std::make_unique<SynthSlider>("compressor_mix");
  addSlider(mix_.get());
  mix_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  attack_ = std::make_unique<SynthSlider>("compressor_attack");
  addSlider(attack_.get());
  attack_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  low_gain_ = std::make_unique<SynthSlider>("compressor_low_gain");
  addSlider(low_gain_.get());
  low_gain_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  low_gain_->setBipolar(true);

  band_gain_ = std::make_unique<SynthSlider>("compressor_band_gain");
  addSlider(band_gain_.get());
  band_gain_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  band_gain_->setBipolar(true);

  high_gain_ = std::make_unique<SynthSlider>("compressor_high_gain");
  addSlider(high_gain_.get());
  high_gain_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  high_gain_->setBipolar(true);

  enabled_bands_ = std::make_unique<TextSelector>("compressor_enabled_bands");
  addSlider(enabled_bands_.get());
  enabled_bands_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  enabled_bands_->setLookAndFeel(TextLookAndFeel::instance());
  enabled_bands_->setLongStringLookup(strings::kCompressorBandNames);

  compressor_editor_ = std::make_unique<CompressorEditor>();
  compressor_editor_->setStatusPrefix(vital::controlInstanceName("compressor", instance));
  compressor_editor_->setBallisticsSliders(attack_.get(), release_.get());
  addAndMakeVisible(compressor_editor_.get());
  addOpenGlComponent(compressor_editor_.get());

  on_ = std::make_unique<SynthButton>("compressor_on");
  addButton(on_.get());
  setActivator(on_.get());

  expand_ = std::make_unique<OpenGlShapeButton>("compressor_expand");
  expand_->setShape(Paths::expandGraph());
  expand_->setClickingTogglesState(false);
  expand_->addListener(this);
  addAndMakeVisible(expand_.get());
  addOpenGlComponent(expand_->getGlComponent());

  setSkinOverride(Skin::kCompressor);
  setControlInstance(instance);
}

CompressorSection::~CompressorSection() = default;

void CompressorSection::paintBackground(Graphics& g) {
  SynthSection::paintBackground(g);
  setLabelFont(g);
  
  drawTextComponentBackground(g, enabled_bands_->getBounds(), true);
  drawLabelForComponent(g, TRANS("MODE"), enabled_bands_.get(), true);
  drawLabelForComponent(g, TRANS("ATTACK"), attack_.get());
  drawLabelForComponent(g, TRANS("RELEASE"), release_.get());
  drawLabelForComponent(g, TRANS("MIX"), mix_.get());
  drawLabelForComponent(g, TRANS("LOW"), low_gain_.get());
  drawLabelForComponent(g, TRANS("BAND"), band_gain_.get());
  drawLabelForComponent(g, TRANS("HIGH"), high_gain_.get());

  paintGraphChrome(g);
}

void CompressorSection::paintGraphChrome(Graphics& g) {
  if (graph_area_.getWidth() <= 8 || graph_area_.getHeight() <= 8)
    return;

  Colour accent = findColour(Skin::kWidgetPrimary1, true);
  Colour text = findColour(Skin::kBodyText, true).withMultipliedAlpha(0.62f);
  Colour grid = findColour(Skin::kLightenScreen, true);

  effect_graph::paintFrame(g, graph_area_, findColour(Skin::kBackground, true), accent, isActive());

  Rectangle<int> plot = compressor_editor_->getBounds();
  if (plot.getWidth() <= 4 || plot.getHeight() <= 4)
    return;

  effect_graph::AxisStyle axis(grid, text, findValue(Skin::kButtonFontSize), true);
  effect_graph::paintDbAxis(g, graph_area_, plot, CompressorEditor::kMinDb,
                            CompressorEditor::kMaxDb, axis);

  // Band boundaries, drawn from the same division the level bars use.
  int enabled_bands = enabled_bands_->getValue();
  bool low_enabled = enabled_bands == vital::MultibandCompressor::kLowBand ||
                     enabled_bands == vital::MultibandCompressor::kMultiband;
  bool high_enabled = enabled_bands == vital::MultibandCompressor::kHighBand ||
                      enabled_bands == vital::MultibandCompressor::kMultiband;

  int low_start, low_end, band_start, band_end, high_start, high_end;
  CompressorEditor::getBandDivisions(plot.getWidth(), low_enabled, high_enabled,
                                     low_start, low_end, band_start, band_end,
                                     high_start, high_end);

  g.setColour(grid.withMultipliedAlpha(0.9f));
  if (low_enabled)
    g.fillRect(plot.getX() + low_end, plot.getY(), 1, plot.getHeight());
  if (high_enabled)
    g.fillRect(plot.getX() + high_start, plot.getY(), 1, plot.getHeight());

  g.setFont(effect_graph::axisFont(findValue(Skin::kButtonFontSize)));
  g.setColour(text.withMultipliedAlpha(0.85f));
  // The band names sit in the gutter below the plot; inside it they landed on
  // top of the level bars and became unreadable.
  int label_y = plot.getBottom() + 1;
  struct BandLabel { int start; int end; const char* text; };
  BandLabel labels[] = { { low_start, low_end, "LOW" }, { band_start, band_end, "BAND" },
                         { high_start, high_end, "HIGH" } };
  for (const BandLabel& label : labels) {
    if (label.start < 0 || label.end <= label.start)
      continue;
    Rectangle<int> area(plot.getX() + label.start, label_y, label.end - label.start, 11);
    if (area.getWidth() < 24)
      continue;
    g.drawText(label.text, area, Justification::centred, false);
  }
}

void CompressorSection::resized() {
  int widget_margin = findValue(Skin::kWidgetMargin);
  int title_width = getTitleWidth();
  int section_height = getKnobSectionHeight();

  Rectangle<int> bounds = getLocalBounds().withLeft(title_width);

  if (graphExpanded()) {
    int controls_height = 2 * section_height + 2 * widget_margin;
    graph_area_ = bounds.removeFromTop(std::max(0, bounds.getHeight() - controls_height))
                        .reduced(widget_margin);
    Rectangle<int> row1 = bounds.removeFromTop(section_height);
    Rectangle<int> row2 = bounds.removeFromTop(section_height);

    int text_width = std::min(180, row1.getWidth() / 5);
    enabled_bands_->setBounds(row1.getX() + widget_margin, row1.getY() + widget_margin,
                              text_width, section_height - 2 * widget_margin);

    int knob_x = enabled_bands_->getRight() + widget_margin;
    placeKnobsInArea(Rectangle<int>(knob_x, row1.getY(), row1.getRight() - knob_x, section_height),
                     { mix_.get(), attack_.get(), release_.get() });
    placeKnobsInArea(Rectangle<int>(row2.getX(), row2.getY(), row2.getWidth(), section_height),
                     { low_gain_.get(), band_gain_.get(), high_gain_.get() });
  }
  else {
    Rectangle<int> knobs_area = getDividedAreaBuffered(bounds, 3, 0, widget_margin);
    Rectangle<int> time_area = getDividedAreaUnbuffered(bounds, 6, 5, widget_margin);
    Rectangle<int> settings_area = getDividedAreaUnbuffered(bounds, 3, 0, widget_margin);

    int editor_x = knobs_area.getRight();
    int editor_width = time_area.getX() - editor_x - widget_margin;
    int knob_y2 = section_height - widget_margin;

    placeKnobsInArea(Rectangle<int>(knobs_area.getX(), knob_y2, knobs_area.getWidth(), section_height),
                     { low_gain_.get(), band_gain_.get(), high_gain_.get() });

    int bands_width = band_gain_->getRight() - low_gain_->getX();
    enabled_bands_->setBounds(settings_area.getX(), widget_margin, bands_width,
                              section_height - 2 * widget_margin);
    int mix_x = enabled_bands_->getRight();
    placeKnobsInArea(Rectangle<int>(mix_x, 0, knobs_area.getRight() - mix_x, section_height),
                     { mix_.get() });

    attack_->setBounds(time_area.getX(), 0, time_area.getWidth(), section_height - widget_margin);
    release_->setBounds(time_area.getX(), knob_y2, time_area.getWidth(),
                        section_height - widget_margin);

    graph_area_ = Rectangle<int>(editor_x, widget_margin, editor_width,
                                 getHeight() - 2 * widget_margin);
  }

  compressor_editor_->setBounds(effect_graph::plotArea(graph_area_));
  expand_->setVisible(graphExpansionAvailable());
  expand_->setBounds(graph_area_.getRight() - 25, graph_area_.getY() + 4, 20, 20);

  SynthSection::resized();
}

void CompressorSection::buttonClicked(Button* button) {
  if (button == expand_.get()) {
    toggleGraphExpanded();
    return;
  }
  SynthSection::buttonClicked(button);
}

void CompressorSection::setAllValues(vital::control_map& controls) {
  SynthSection::setAllValues(controls);
  compressor_editor_->setAllValues(controls);
  setCompressorActiveBands();
}

void CompressorSection::setActive(bool active) {
  SynthSection::setActive(active);
  compressor_editor_->setActive(active);
}

void CompressorSection::sliderValueChanged(Slider* changed_slider) {
  if (changed_slider == enabled_bands_.get())
    setCompressorActiveBands();
  SynthSection::sliderValueChanged(changed_slider);
}

void CompressorSection::setCompressorActiveBands() {
  int enabled_bands = enabled_bands_->getValue();
  bool low_enabled = enabled_bands == vital::MultibandCompressor::kLowBand ||
                     enabled_bands == vital::MultibandCompressor::kMultiband;
  bool high_enabled = enabled_bands == vital::MultibandCompressor::kHighBand ||
                      enabled_bands == vital::MultibandCompressor::kMultiband;
  compressor_editor_->setLowBandActive(low_enabled);
  compressor_editor_->setHighBandActive(high_enabled);
  low_gain_->setActive(low_enabled);
  high_gain_->setActive(high_enabled);
  repaintBackground();
}
