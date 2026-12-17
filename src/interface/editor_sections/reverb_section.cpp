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

#include "reverb_section.h"

#include "skin.h"
#include "fonts.h"
#include "effect_graph_style.h"
#include "synth_button.h"
#include "synth_slider.h"
#include "tab_selector.h"
#include "utils.h"

namespace {
  // Mirrors vital::Reverb::kFeedbackDelays (samples at 44.1 kHz) in network
  // order, so the plot's tap times are the ones the DSP actually reads.
  constexpr float kFeedbackDelays[ReverbTailViewer::kLines] = {
    6753.2f, 9278.4f, 7704.5f, 11328.5f,
    9701.12f, 5512.5f, 8480.45f, 5638.65f,
    3120.73f, 3429.5f, 3626.37f, 7713.52f,
    4521.54f, 6518.97f, 5265.56f, 5630.25f
  };
  constexpr float kReverbBaseSampleRate = 44100.0f;
  constexpr float kT60Amplitude = 0.001f;
  constexpr float kMinDecayTime = 0.1f;
  constexpr float kMaxDecayTime = 100.0f;
}

ReverbTailViewer::ReverbTailViewer() : BarRenderer(kResolution, true), decay_time_(nullptr),
                                       size_(nullptr), delay_(nullptr),
                                       chorus_amount_(nullptr), active_(true) {
  setBarWidth(0.55f);
  setScale(1.0f);
  setAdditiveBlending(false);
}

void ReverbTailViewer::drawEchoes(OpenGlWrapper& open_gl, bool animate) {
  float decay_seconds = decaySeconds();
  float span = spanSeconds();

  float size = size_ ? size_->getValue() : 0.5f;
  float pre_delay = delay_ ? delay_->getValue() : 0.0f;
  float chorus = chorus_amount_ ? chorus_amount_->getValue() : 0.0f;

  // Same size mapping as the DSP: 2 ^ (size * range + min_power).
  float size_mult = powf(2.0f, size * 4.0f - 3.0f);
  float chorus_drift = chorus * chorus * 2500.0f / kReverbBaseSampleRate;

  float peaks[kResolution];
  for (int i = 0; i < kResolution; ++i)
    peaks[i] = 0.0f;

  for (int line = 0; line < kLines; ++line) {
    float line_delay = size_mult * kFeedbackDelays[line] / kReverbBaseSampleRate;
    if (line_delay <= 0.0f)
      continue;

    // Wobble the tap times by the chorus drift so a modulated tail reads wider.
    float drift = chorus_drift * ((line & 1) ? 1.0f : -1.0f);
    for (int repeat = 1; repeat < 4096; ++repeat) {
      float time = pre_delay + repeat * line_delay + drift;
      if (time > span)
        break;
      if (time < 0.0f)
        continue;

      float amplitude = powf(kT60Amplitude, time / decay_seconds);
      int bin = roundToInt(time / span * (kResolution - 1));
      bin = std::max(0, std::min(kResolution - 1, bin));
      peaks[bin] = std::max(peaks[bin], amplitude);
    }
  }

  // The envelope itself, so the Decay Time reads as a slope across the whole
  // window even when the taps are bunched in the first few hundred ms.
  int start_bin = std::max(0, roundToInt(pre_delay / span * (kResolution - 1)));
  for (int i = start_bin; i < kResolution; ++i) {
    float time = i / (kResolution - 1.0f) * span;
    float envelope = powf(kT60Amplitude, std::max(0.0f, time - pre_delay) / decay_seconds);
    peaks[i] = std::max(peaks[i], envelope);
  }

  // 160 taps packed edge to edge read as a solid wedge, so each bar is drawn
  // narrower than its slot to keep the individual echoes visible.
  setBarWidth(1.4f / kResolution);

  for (int i = 0; i < kResolution; ++i) {
    float db = vital::utils::magnitudeToDb(peaks[i]);
    float height = (db - kMinDb) / -kMinDb;
    setX(i, 2.0f * i / (kResolution - 1.0f) - 1.0f);
    setY(i, 2.0f * height - 1.0f);
    setBottom(i, -1.0f);
  }

  BarRenderer::render(open_gl, animate);
}

float ReverbTailViewer::decaySeconds() const {
  // The decay knob is an exponential parameter, so the DSP sees 2^value seconds.
  float decay = decay_time_ ? powf(2.0f, decay_time_->getValue()) : 1.0f;
  return std::max(kMinDecayTime, std::min(kMaxDecayTime, decay));
}

float ReverbTailViewer::spanSeconds() const {
  static const float kSpans[] = { 0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f,
                                  12.0f, 16.0f, 24.0f, 32.0f };
  float pre_delay = delay_ ? delay_->getValue() : 0.0f;
  float span = pre_delay + decaySeconds() * 1.05f;
  for (float candidate : kSpans) {
    if (span <= candidate)
      return candidate;
  }
  return kSpans[sizeof(kSpans) / sizeof(float) - 1];
}

void ReverbTailViewer::render(OpenGlWrapper& open_gl, bool animate) {
  if (active_) {
    Colour color = findColour(Skin::kWidgetSecondary1, true);
    float alpha = color.getFloatAlpha();
    setColor(color.withAlpha(alpha + (1.0f - alpha) * alpha));
  }
  else
    setColor(findColour(Skin::kWidgetSecondaryDisabled, true));

  drawEchoes(open_gl, animate);
  renderCorners(open_gl, animate);
}

ReverbSection::ReverbSection(String name, const vital::output_map& mono_modulations,
                             int instance) : SynthSection(name), tail_span_(0.0f) {
  dry_wet_ = std::make_unique<SynthSlider>("reverb_dry_wet");
  addSlider(dry_wet_.get());
  dry_wet_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  high_pre_cutoff_ = std::make_unique<SynthSlider>("reverb_pre_high_cutoff");
  addSlider(high_pre_cutoff_.get());
  high_pre_cutoff_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  setSliderHasHzAlternateDisplay(high_pre_cutoff_.get());

  chorus_frequency_ = std::make_unique<SynthSlider>("reverb_chorus_frequency");
  addSlider(chorus_frequency_.get());
  chorus_frequency_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  low_gain_ = std::make_unique<SynthSlider>("reverb_low_shelf_gain");
  addSlider(low_gain_.get());
  low_gain_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  high_gain_ = std::make_unique<SynthSlider>("reverb_high_shelf_gain");
  addSlider(high_gain_.get());
  high_gain_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  decay_time_ = std::make_unique<SynthSlider>("reverb_decay_time");
  addSlider(decay_time_.get());
  decay_time_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  low_pre_cutoff_ = std::make_unique<SynthSlider>("reverb_pre_low_cutoff");
  addSlider(low_pre_cutoff_.get());
  low_pre_cutoff_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  setSliderHasHzAlternateDisplay(low_pre_cutoff_.get());

  low_cutoff_ = std::make_unique<SynthSlider>("reverb_low_shelf_cutoff");
  addSlider(low_cutoff_.get());
  low_cutoff_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  setSliderHasHzAlternateDisplay(low_cutoff_.get());

  high_cutoff_ = std::make_unique<SynthSlider>("reverb_high_shelf_cutoff");
  addSlider(high_cutoff_.get());
  high_cutoff_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  setSliderHasHzAlternateDisplay(high_cutoff_.get());

  chorus_amount_ = std::make_unique<SynthSlider>("reverb_chorus_amount");
  addSlider(chorus_amount_.get());
  chorus_amount_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  delay_ = std::make_unique<SynthSlider>("reverb_delay");
  addSlider(delay_.get());
  delay_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  size_ = std::make_unique<SynthSlider>("reverb_size");
  addSlider(size_.get());
  size_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  
  feedback_eq_response_ = std::make_unique<EqualizerResponse>();
  feedback_eq_response_->setDbBufferRatio(kFeedbackFilterBuffer);
  feedback_eq_response_->initReverb(mono_modulations);
  feedback_eq_response_->setLowSliders(low_cutoff_.get(), nullptr, low_gain_.get());
  feedback_eq_response_->setHighSliders(high_cutoff_.get(), nullptr, high_gain_.get());
  feedback_eq_response_->setDrawFrequencyLines(false);
  addAndMakeVisible(feedback_eq_response_.get());
  addOpenGlComponent(feedback_eq_response_.get());
  feedback_eq_response_->addListener(this);
  
  selected_eq_band_ = std::make_unique<TabSelector>("selected_band");
  addAndMakeVisible(selected_eq_band_.get());
  addOpenGlComponent(selected_eq_band_->getImageComponent());
  selected_eq_band_->setSliderStyle(Slider::LinearBar);
  selected_eq_band_->setRange(0, 1);
  selected_eq_band_->addListener(this);
  selected_eq_band_->setNames({"LOW", "HIGH"});
  selected_eq_band_->setFontHeightPercent(0.4f);
  selected_eq_band_->setScrollWheelEnabled(false);

  on_ = std::make_unique<SynthButton>("reverb_on");
  addButton(on_.get());
  setActivator(on_.get());

  tail_ = std::make_unique<ReverbTailViewer>();
  tail_->setSliders(decay_time_.get(), size_.get(), delay_.get(), chorus_amount_.get());
  addOpenGlComponent(tail_.get());

  expand_ = std::make_unique<OpenGlShapeButton>("reverb_expand");
  expand_->setShape(Paths::expandGraph());
  expand_->setClickingTogglesState(false);
  expand_->addListener(this);
  addAndMakeVisible(expand_.get());
  addOpenGlComponent(expand_->getGlComponent());

  setSkinOverride(Skin::kReverb);
  lowBandSelected();
  setControlInstance(instance);
}

ReverbSection::~ReverbSection() { }

void ReverbSection::paintBackground(Graphics& g) {
  SynthSection::paintBackground(g);

  g.setColour(findColour(Skin::kBodyText, true));
  g.setFont(Fonts::instance()->proportional_regular().withPointHeight(size_ratio_ * 10.0f));
  
  drawLabelForComponent(g, TRANS("TIME"), decay_time_.get());
  drawLabelForComponent(g, TRANS("PRE LOW CUT"), low_pre_cutoff_.get());
  drawLabelForComponent(g, TRANS("PRE HIGH CUT"), high_pre_cutoff_.get());
  drawLabelForComponent(g, TRANS("CUTOFF"), low_cutoff_.get());
  drawLabelForComponent(g, TRANS("GAIN"), low_gain_.get());
  drawLabelForComponent(g, TRANS("CHORUS AMT"), chorus_amount_.get());
  drawLabelForComponent(g, TRANS("CHORUS FRQ"), chorus_frequency_.get());
  drawLabelForComponent(g, TRANS("DELAY"), delay_.get());
  drawLabelForComponent(g, TRANS("SIZE"), size_.get());
  drawLabelForComponent(g, TRANS("MIX"), dry_wet_.get());

  paintGraphChrome(g);
}

void ReverbSection::paintGraphChrome(Graphics& g) {
  if (graph_area_.getWidth() <= 8 || graph_area_.getHeight() <= 8)
    return;

  Colour accent = findColour(Skin::kWidgetPrimary1, true);
  Colour text = findColour(Skin::kBodyText, true).withMultipliedAlpha(0.62f);
  Colour grid = findColour(Skin::kLightenScreen, true);

  effect_graph::paintFrame(g, graph_area_, findColour(Skin::kBackground, true), accent, isActive());

  Rectangle<int> plot = feedback_eq_response_->getBounds();
  effect_graph::AxisStyle axis(grid, text, findValue(Skin::kButtonFontSize), true);
  effect_graph::paintFrequencyAxis(g, graph_area_, plot, effect_graph::kFilterMinMidi,
                                   effect_graph::kFilterMaxMidi, axis);
  effect_graph::paintDbAxis(g, graph_area_, plot, feedback_eq_response_->minDb(),
                            feedback_eq_response_->maxDb(), axis);

  if (tail_area_.getWidth() > 8 && tail_area_.getHeight() > 8) {
    effect_graph::paintFrame(g, tail_area_, findColour(Skin::kBackground, true), accent, isActive());
    Rectangle<int> tail_plot = tail_->getBounds();
    float span = tail_->spanSeconds();
    effect_graph::paintTimeAxis(g, tail_area_, tail_plot, span,
                                { 0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f,
                                  12.0f, 16.0f, 24.0f, 32.0f },
                                "s", span < 1.0f ? 2 : (span >= 10.0f ? 0 : 1), axis);
    effect_graph::paintDbAxis(g, tail_area_, tail_plot, ReverbTailViewer::kMinDb, 0.0f, axis);
    effect_graph::paintCornerLabel(g, tail_plot, TRANS("TAIL"), text, true, false);
  }
}

void ReverbSection::resized() {
  int title_width = getTitleWidth();
  int widget_margin = findValue(Skin::kWidgetMargin);
  int section_height = getKnobSectionHeight();
  int widget_rounding = findValue(Skin::kWidgetRoundedCorner);
  int knob_y2 = section_height - widget_margin;

  Rectangle<int> bounds = getLocalBounds().withLeft(title_width);

  if (graphExpanded()) {
    int content_width = bounds.getWidth();
    int eq_size = std::min(roundToInt(getHeight() * 0.42f), roundToInt(content_width * 0.40f));
    eq_size = std::max(eq_size, 140);
    graph_area_ = Rectangle<int>(bounds.getX() + widget_margin, widget_margin, eq_size, eq_size);

    int band_height = kFeedbackFilterBuffer * 0.5f * eq_size;
    selected_eq_band_->setBounds(graph_area_.getX() + widget_rounding, graph_area_.getY(),
                                 eq_size - 2 * widget_rounding, band_height);

    // The tail sits beside the EQ at the same height, so the two graphs read as a
    // pair instead of the tail being squeezed into the leftover corner.
    int tail_x = graph_area_.getRight() + widget_margin;
    int tail_width = std::max(0, getWidth() - tail_x - widget_margin);
    tail_area_ = Rectangle<int>(tail_x, widget_margin, tail_width, eq_size);

    int knobs_y = graph_area_.getBottom() + widget_margin;
    int knobs_width = content_width - 2 * widget_margin;
    Rectangle<int> row1(bounds.getX() + widget_margin, knobs_y, knobs_width, section_height);
    Rectangle<int> row2(bounds.getX() + widget_margin, knobs_y + section_height,
                        knobs_width, section_height);
    Rectangle<int> row3(bounds.getX() + widget_margin, knobs_y + 2 * section_height,
                        knobs_width, section_height);

    placeKnobsInArea(row1, { low_cutoff_.get(), low_gain_.get(), chorus_amount_.get(),
                             chorus_frequency_.get() });
    placeKnobsInArea(row2, { delay_.get(), size_.get(), decay_time_.get(), dry_wet_.get() });
    placeKnobsInArea(row3, { low_pre_cutoff_.get(), high_pre_cutoff_.get() });
  }
  else {
    int eq_width = getHeight() - 2 * widget_margin;
    float feedback_widget_x = (getWidth() - title_width - eq_width - 2 * widget_margin) / 5.0f +
                              title_width + widget_margin;
    int band_height = kFeedbackFilterBuffer * 0.5f * eq_width;

    int selected_x = feedback_widget_x + widget_rounding;
    int selected_width = eq_width - 2 * widget_rounding;
    selected_eq_band_->setBounds(selected_x, widget_margin, selected_width, band_height);
    graph_area_ = Rectangle<int>(roundToInt(feedback_widget_x), widget_margin, eq_width, eq_width);

    int pre_cutoff_x = title_width + widget_margin;
    int pre_cutoff_width = roundToInt(feedback_widget_x) - pre_cutoff_x - widget_margin;

    low_pre_cutoff_->setBounds(pre_cutoff_x, 0, pre_cutoff_width, section_height - widget_margin);
    high_pre_cutoff_->setBounds(pre_cutoff_x, knob_y2, pre_cutoff_width,
                                section_height - widget_margin);

    int knobs_x = roundToInt(feedback_widget_x) + eq_width;
    int knobs_width = getWidth() - knobs_x;

    placeKnobsInArea(Rectangle<int>(knobs_x, 0, knobs_width, section_height),
                     { low_cutoff_.get(), chorus_amount_.get(), delay_.get(), dry_wet_.get() });

    placeKnobsInArea(Rectangle<int>(knobs_x, knob_y2, knobs_width, section_height),
                     { low_gain_.get(), chorus_frequency_.get(), size_.get(), decay_time_.get() });

    tail_area_ = Rectangle<int>();
  }

  feedback_eq_response_->setBounds(effect_graph::plotArea(graph_area_));
  bool tail_visible = tail_area_.getWidth() > 8 && tail_area_.getHeight() > 8;
  tail_->setVisible(tail_visible);
  if (tail_visible)
    tail_->setBounds(effect_graph::plotArea(tail_area_));
  high_cutoff_->setBounds(low_cutoff_->getBounds());
  high_gain_->setBounds(low_gain_->getBounds());
  expand_->setVisible(graphExpansionAvailable());
  expand_->setBounds(graph_area_.getRight() - 25, graph_area_.getY() + 4, 20, 20);

  SynthSection::resized();
}

void ReverbSection::buttonClicked(Button* button) {
  if (button == expand_.get()) {
    toggleGraphExpanded();
    return;
  }
  SynthSection::buttonClicked(button);
}

void ReverbSection::setActive(bool active) {
  feedback_eq_response_->setActive(active);
  if (tail_)
    tail_->setActive(active);
  selected_eq_band_->setActive(active);
  SynthSection::setActive(active);
}

void ReverbSection::lowBandSelected() {
  selected_eq_band_->setValue(0.0, dontSendNotification);
  selected_eq_band_->redoImage();
  low_cutoff_->setVisible(true);
  low_gain_->setVisible(true);

  high_cutoff_->setVisible(false);
  high_gain_->setVisible(false);
}

void ReverbSection::highBandSelected() {
  selected_eq_band_->setValue(1.0, dontSendNotification);
  selected_eq_band_->redoImage();
  low_cutoff_->setVisible(false);
  low_gain_->setVisible(false);
  
  high_cutoff_->setVisible(true);
  high_gain_->setVisible(true);
}

void ReverbSection::sliderValueChanged(Slider* slider) {
  if (slider == selected_eq_band_.get()) {
    if (selected_eq_band_->getValue() == 0.0f)
      lowBandSelected();
    else
      highBandSelected();
    
    feedback_eq_response_->setSelectedBand(selected_eq_band_->getValue() * 2.0f);
  }
  else
    SynthSection::sliderValueChanged(slider);

  // The tail axis follows Decay Time and pre-delay, so the background chrome has
  // to be re-baked when either of them crosses into a new span.
  if (tail_ && (slider == decay_time_.get() || slider == delay_.get())) {
    float span = tail_->spanSeconds();
    if (span != tail_span_) {
      tail_span_ = span;
      repaintBackground();
    }
  }
}
