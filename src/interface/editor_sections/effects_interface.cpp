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

#include "effects_interface.h"

#include "chorus_section.h"
#include "compressor_section.h"
#include "delay_section.h"
#include "distortion_section.h"
#include "effect_graph_style.h"
#include "equalizer_section.h"
#include "fonts.h"
#include "full_interface.h"
#include "filter_section.h"
#include "flanger_section.h"
#include "open_gl_line_renderer.h"
#include "phaser_section.h"
#include "rack_tone.h"
#include "reverb_section.h"
#include "synth_button.h"
#include "synth_gui_interface.h"
#include "synth_slider.h"
#include "synth_strings.h"
#include "text_look_and_feel.h"

#include <complex>

namespace {
  // The panels look their modulation readouts up under unnumbered names, so a
  // copy is handed a map where its own numbered entries have been folded down.
  // That keeps every effect section unaware that copies exist.
  void foldInstanceModulations(const vital::output_map& source, int instance,
                               vital::output_map& destination) {
    destination = source;
    if (instance <= 0)
      return;

    std::string token = "_" + std::to_string(instance + 1) + "_";
    for (auto& entry : source) {
      size_t position = entry.first.find(token);
      if (position == std::string::npos)
        continue;

      std::string base = entry.first.substr(0, position) + "_" +
                         entry.first.substr(position + token.size());
      destination[base] = entry.second;
    }
  }

  String panelName(int type, int instance) {
    String name;
    switch (type) {
      case vital::constants::kChorus: name = "CHORUS"; break;
      case vital::constants::kCompressor: name = "COMPRESSOR"; break;
      case vital::constants::kDelay: name = "DELAY"; break;
      case vital::constants::kDistortion: name = "DISTORTION"; break;
      case vital::constants::kEq: name = "EQ"; break;
      case vital::constants::kFilterFx: name = "FILTER"; break;
      case vital::constants::kFlanger: name = "FLANGER"; break;
      case vital::constants::kPhaser: name = "PHASER"; break;
      case vital::constants::kReverb: name = "REVERB"; break;
      case vital::constants::kFrequencyShift: name = "FREQ SHIFT"; break;
      case vital::constants::kColor: name = "COLOR"; break;
      case vital::constants::kGainPan: name = "GAIN / PAN"; break;
      case vital::constants::kWaveDrive: name = "WAVE DRIVE"; break;
      case vital::constants::kLimiter: name = "LIMITER"; break;
      case vital::constants::kGranular: name = "GRANULAR"; break;
      case vital::constants::kReverseReverb: name = "REVERSE REVERB"; break;
      case vital::constants::kAllpassPhase: name = "ALLPASS PHASE"; break;
      default: name = "EFFECT"; break;
    }

    if (instance > 0)
      name += " " + String(instance + 1);
    return name;
  }
}

class RackToneGraph : public OpenGlLineRenderer {
  public:
    RackToneGraph(int type, const std::vector<std::unique_ptr<SynthSlider>>& sliders,
                  const vital::output_map& modulations) : OpenGlLineRenderer(type == vital::constants::kColor ? 256 : 96), type_(type) {
      for (int i = 0; i < int(sliders.size()); ++i) {
        sliders_[i] = sliders[i].get();
        const auto modulation = modulations.find(sliders_[i]->getName().toStdString());
        outputs_[i] = modulation == modulations.end() ? nullptr : modulation->second;
      }
      setInterceptsMouseClicks(false, false);
    }

    void render(OpenGlWrapper& open_gl, bool animate) override {
      const float width = float(getWidth());
      const float height = float(getHeight());
      if (width <= 0.0f || height <= 0.0f)
        return;
      const float first = value(0);
      const float second = value(1);
      const float third = value(2);
      setLineWidth(findValue(Skin::kWidgetLineWidth));
      if (type_ == vital::constants::kColor) {
        drawColorResponse(open_gl, animate, width, height);
        return;
      }
      if (type_ == vital::constants::kGranular || type_ == vital::constants::kReverseReverb ||
          type_ == vital::constants::kAllpassPhase) {
        drawSpatialResponse(open_gl, animate, width, height);
        return;
      }
      if (type_ == vital::constants::kFrequencyShift) {
        drawCurve(open_gl, animate, width, height, Skin::kWidgetPrimaryDisabled,
                  [](float t) { const float x = (t - 0.5f) * 22.0f; return 0.8f * std::exp(-x * x); });
      }
      drawCurve(open_gl, animate, width, height, Skin::kWidgetPrimary1, [&](float t) {
        switch (type_) {
          case vital::constants::kFrequencyShift: {
            const float x = (t - 0.5f - first * 0.00021f) * 22.0f;
            return second * 0.8f * std::exp(-x * x);
          }
          case vital::constants::kGainPan: {
            const auto gains = vital::futils::panAmplitude(vital::poly_float(second));
            const float gain = gains[t < 0.5f ? 0 : 1];
            const float db = first + 20.0f * std::log10(std::max(0.001f, gain));
            return juce::jmap(juce::jlimit(-48.0f, 18.0f, db), -48.0f, 18.0f, 0.06f, 0.92f);
          }
          case vital::constants::kLimiter: {
            const float input_db = -48.0f + 60.0f * t;
            return (std::min(input_db + first, second) + 48.0f) / 60.0f;
          }
          default: {
            const float in = t * 2.0f - 1.0f;
            const float driven = in * std::pow(10.0f, second / 20.0f);
            const float wet = vital::waveDriveShape(int(first), driven);
            return 0.5f + 0.4f * (in + (wet - in) * third);
          }
        }
      });
    }

  private:
    void drawSpatialResponse(OpenGlWrapper& gl, bool animate, float width, float height) {
      if (type_ == vital::constants::kGranular) {
        const float duration = juce::jmap(value(1), 8.0f, 220.0f, 0.08f, 0.61f);
        const float spread = value(3);
        const float scatter = value(4);
        const float amount = value(0);
        auto window = [duration](float age) {
          const float t = juce::jlimit(0.0f, 1.0f, age / duration);
          const float envelope = 4.0f * t * (1.0f - t);
          return envelope * envelope;
        };
        drawCurve(gl, animate, width, height, Skin::kWidgetPrimaryDisabled, [&](float t) {
          return 0.08f + amount * scatter * 0.53f * window(t - 0.38f - 0.20f * spread);
        });
        drawCurve(gl, animate, width, height, Skin::kWidgetPrimary1, [&](float t) {
          const float left = window(t - 0.08f);
          const float right = window(t - 0.38f + spread * 0.20f);
          return 0.08f + 0.77f * amount * std::max(left, right * (0.62f + 0.32f * spread));
        });
      }
      else if (type_ == vital::constants::kReverseReverb) {
        const float amount = value(0);
        const float reverb = value(1);
        const float reverse = value(2);
        const float length = 0.18f + value(3) * 0.12f;
        const float room = 1.2f + (1.0f - value(4)) * 5.0f;
        drawCurve(gl, animate, width, height, Skin::kWidgetPrimaryDisabled, [&](float t) {
          const float x = t > length ? 0.0f : t / length;
          return 0.08f + amount * reverse * 0.8f * x * x;
        });
        drawCurve(gl, animate, width, height, Skin::kWidgetPrimary1, [&](float t) {
          const float x = t - length;
          return 0.08f + (x < 0.0f ? 0.0f : 0.8f * amount * reverb * std::exp(-x * room));
        });
      }
      else {
        const double theta = juce::MathConstants<double>::twoPi / 48000.0;
        const double angle = theta * value(0);
        const double denom = 1.0 + 2.0 * value(1) * std::sin(angle);
        const double a1 = -2.0 * std::cos(angle) / denom;
        const double a2 = 2.0 / denom - 1.0;
        const float amount = value(2) * value(3);
        drawCurve(gl, animate, width, height, Skin::kWidgetPrimary1, [&](float t) {
          const double frequency = 20.0 * std::pow(1000.0, t);
          const auto z = std::polar(1.0, -theta * frequency);
          const auto dz = std::complex<double>(0.0, -1.0) * (a1 * z + 2.0 * a2 * z * z);
          const auto filter = 1.0 + a1 * z + a2 * z * z;
          const double delay = 2.0 + 2.0 * std::imag(dz / filter);
          return float(0.08 + 0.82 * (1.0 - std::exp(-0.009 * std::max(0.0, delay) * amount)));
        });
      }
    }

    void drawColorResponse(OpenGlWrapper& open_gl, bool animate, float width, float height) {
      const int mask = vital::colorPitchClasses(int(std::round(value(0))), int(std::round(value(1))), int(value(6)));
      const float first_limit = value(3);
      const float second_limit = value(4);
      const float low = std::min(first_limit, second_limit);
      const float high = std::max(first_limit, second_limit);
      const float fine = value(5);
      const float amount = std::min(1.0f, value(2));
      drawCurve(open_gl, animate, width, height, Skin::kWidgetPrimaryDisabled, [](float) { return 0.5f; });
      drawCurve(open_gl, animate, width, height, Skin::kWidgetPrimary1, [&](float t) {
        const float frequency = 20.0f * std::pow(1000.0f, t);
        if (frequency < low || frequency > high)
          return 0.5f;
        const float target = vital::colorTargetFrequency(frequency, mask, fine);
        return 0.5f + 0.75f * amount * std::log2(target / frequency);
      });
    }

    float value(int index) const {
      const auto* slider = sliders_[index];
      if (!slider)
        return 0.0f;
      const auto* output = outputs_[index];
      const double value = output && output->owner && output->owner->enabled() ?
                           output->trigger_value[0] : slider->getValue();
      return float(juce::jlimit(slider->getMinimum(), slider->getMaximum(), value));
    }

    template <typename Curve>
    void drawCurve(OpenGlWrapper& open_gl, bool animate, float width, float height, int color, Curve curve) {
      setColor(findColour(color, true));
      for (int i = 0; i < numPoints(); ++i) {
        const float t = float(i) / float(numPoints() - 1);
        setXAt(i, t * width);
        setYAt(i, (1.0f - juce::jlimit(0.04f, 0.96f, curve(t))) * height);
      }
      OpenGlLineRenderer::render(open_gl, animate);
    }

    const int type_;
    std::array<SynthSlider*, 7> sliders_ {};
    std::array<const vital::Output*, 7> outputs_ {};
};

class RackToneSection : public SynthSection {
  public:
    RackToneSection(String name, int type, int instance, const vital::output_map& modulations) :
        SynthSection(name), type_(type),
        on_(strings::kEffectOrder[type] + "_on") {
      switch (type) {
        case vital::constants::kFrequencyShift:
          addKnob("shiftfx_shift", "SHIFT", true);
          addKnob("shiftfx_mix", "MIX");
          setSkinOverride(Skin::kPhaser);
          break;
        case vital::constants::kColor:
          addSelector("colorfx_note", "KEY", strings::kColorNotes);
          addSelector("colorfx_scale", "SCALE", strings::kColorScales);
          addKnob("colorfx_mix", "AMOUNT");
          sliders_.back()->setSkewFactorFromMidPoint(1.0);
          addKnob("colorfx_low", "LOW");
          sliders_.back()->setSkewFactorFromMidPoint(800.0);
          addKnob("colorfx_high", "HIGH");
          sliders_.back()->setSkewFactorFromMidPoint(2500.0);
          addKnob("colorfx_fine", "FINE", true);
          addKnob("colorfx_keys", "", false, false);
          for (int key = 0; key < int(color_keys_.size()); ++key) {
            auto button = std::make_unique<OpenGlToggleButton>(strings::kColorNotes[key]);
            button->setUiButton(false);
            button->onClick = [this, key] { toggleColorKey(key); };
            button->setTooltip("Include " + String(strings::kColorNotes[key]) + " in the target scale");
            addAndMakeVisible(button.get());
            addOpenGlComponent(button->getGlComponent());
            color_keys_[key] = std::move(button);
          }
          setSkinOverride(Skin::kEqualizer);
          break;
        case vital::constants::kGainPan:
          addKnob("gainfx_gain", "GAIN", true);
          addKnob("gainfx_pan", "PAN", true);
          setSkinOverride(Skin::kCompressor);
          break;
        case vital::constants::kLimiter:
          addKnob("limitfx_input", "INPUT", true);
          sliders_.back()->setTooltip("Gain before limiting");
          addKnob("limitfx_ceiling", "CEILING");
          sliders_.back()->setTooltip("Maximum sample peak at this rack stage");
          addKnob("limitfx_release", "RELEASE");
          sliders_.back()->setSkewFactorFromMidPoint(100.0);
          sliders_.back()->setTooltip("How quickly gain returns after a peak");
          setSkinOverride(Skin::kCompressor);
          break;
        case vital::constants::kGranular:
          addKnob("grainfx_mix", "MIX");
          addKnob("grainfx_grain", "GRAIN");
          addSelector("grainfx_rate", "RATE", strings::kGranularRates);
          addKnob("grainfx_spray", "SPRAY");
          addKnob("grainfx_scatter", "SCATTER");
          addKnob("grainfx_stereo", "STEREO");
          setSkinOverride(Skin::kDelay);
          break;
        case vital::constants::kReverseReverb:
          addKnob("reversefx_mix", "MIX");
          addKnob("reversefx_reverb", "FORWARD");
          addKnob("reversefx_reverse", "REVERSE");
          addSelector("reversefx_length", "LENGTH", strings::kReverseLengths);
          addKnob("reversefx_size", "ROOM SIZE");
          addKnob("reversefx_stereo", "STEREO");
          setSkinOverride(Skin::kReverb);
          break;
        case vital::constants::kAllpassPhase:
          addKnob("allpassfx_frequency", "FREQ");
          sliders_.back()->setSkewFactorFromMidPoint(700.0);
          addKnob("allpassfx_q", "Q");
          addKnob("allpassfx_intensity", "INTENSITY");
          addKnob("allpassfx_mix", "MIX");
          setSkinOverride(Skin::kPhaser);
          break;
        default: {
          addSelector("drivefx_shape", "SHAPE", strings::kWaveDriveNames);
          addKnob("drivefx_drive", "DRIVE");
          addKnob("drivefx_mix", "MIX");
          setSkinOverride(Skin::kDistortion);
          break;
        }
      }
      addButton(&on_);
      setActivator(&on_);
      graph_ = std::make_unique<RackToneGraph>(type, sliders_, modulations);
      addOpenGlComponent(graph_.get());
      addAndMakeVisible(graph_.get());
      setControlInstance(instance);
    }

    void setAllValues(vital::control_map& controls) override {
      SynthSection::setAllValues(controls);
      if (type_ == vital::constants::kColor)
        updateColorKeys();
    }

    void sliderValueChanged(Slider* slider) override {
      SynthSection::sliderValueChanged(slider);
      if (type_ == vital::constants::kColor)
        updateColorKeys();
    }

    void resized() override {
      auto content = getLocalBounds().withTrimmedLeft(getTitleWidth()).reduced(getPadding());
      const bool color = type_ == vital::constants::kColor;
      if (color) {
        auto strip = content.removeFromBottom(juce::jmax(15, content.getHeight() / 6));
        const int width = strip.getWidth();
        for (int key = 0; key < int(color_keys_.size()); ++key) {
          const int left = strip.getX() + width * key / int(color_keys_.size());
          const int right = strip.getX() + width * (key + 1) / int(color_keys_.size());
          color_keys_[key]->setBounds(left + 1, strip.getY(), juce::jmax(0, right - left - 2), strip.getHeight());
        }
        content.removeFromBottom(2);
        updateColorKeys();
      }
      const bool two_rows = color || type_ == vital::constants::kGranular || type_ == vital::constants::kReverseReverb;
      const int columns = two_rows ? 3 : int(sliders_.size());
      const int controls_width = std::min(content.getWidth() * 3 / 5, int(columns * getKnobSectionHeight()));
      auto controls = content.removeFromRight(controls_width);
      if (two_rows) {
        auto top = controls.removeFromTop(controls.getHeight() / 2);
        placeKnobsInArea(top, { sliders_[0].get(), sliders_[1].get(), sliders_[2].get() });
        placeKnobsInArea(controls, { sliders_[3].get(), sliders_[4].get(), sliders_[5].get() });
      }
      else {
        std::vector<Component*> knobs;
        for (auto& slider : sliders_)
          knobs.push_back(slider.get());
        placeKnobsInArea(controls.withSizeKeepingCentre(controls.getWidth(), getKnobSectionHeight()), knobs);
      }
      graph_area_ = content.withTrimmedRight(getPadding());
      graph_->setBounds(graph_area_.reduced(5));
      SynthSection::resized();
    }

    void paintBackground(Graphics& g) override {
      SynthSection::paintBackground(g);
      setLabelFont(g);
      for (int i = 0; i < int(sliders_.size()); ++i) {
        if (sliders_[i]->isVisible())
          drawLabelForComponent(g, labels_[i], sliders_[i].get());
      }
      const auto accent = findColour(Skin::kWidgetPrimary1, true);
      effect_graph::paintFrame(g, graph_area_, findColour(Skin::kBackground, true), accent, isActive());
      effect_graph::paintLinearGrid(g, graph_area_, 4, 4, effect_graph::gridTone(findColour(Skin::kLightenScreen, true)));
      const auto label_color = findColour(Skin::kBodyText, true).withMultipliedAlpha(0.62f);
      if (type_ == vital::constants::kGainPan) {
        effect_graph::paintCornerLabel(g, graph_area_, "L", label_color, false, true);
        effect_graph::paintCornerLabel(g, graph_area_, "R", label_color, true, true);
      }
      else {
        const char* label = type_ == vital::constants::kWaveDrive || type_ == vital::constants::kLimiter ? "TRANSFER" :
                            type_ == vital::constants::kColor ? "PITCH TARGETS" :
                            type_ == vital::constants::kGranular ? "GRAIN WINDOWS" :
                            type_ == vital::constants::kReverseReverb ? "REVERB ENVELOPE" :
                            type_ == vital::constants::kAllpassPhase ? "GROUP DELAY" : "FREQUENCY OFFSET";
        effect_graph::paintCornerLabel(g, graph_area_, label, label_color, false, false);
      }
    }

  private:
    void addSelector(const char* name, const char* label, const std::string* choices) {
      auto selector = std::make_unique<TextSelector>(name);
      selector->setLookAndFeel(TextLookAndFeel::instance());
      selector->setLongStringLookup(choices);
      addSlider(selector.get());
      labels_.push_back(label);
      sliders_.push_back(std::move(selector));
    }

    void updateColorKeys() {
      const auto mask = vital::colorPitchClasses(int(sliders_[0]->getValue()), int(sliders_[1]->getValue()),
                                                int(sliders_[6]->getValue()));
      sliders_[0]->setEnabled(int(sliders_[1]->getValue()) != vital::kColorCustomScale);
      for (int key = 0; key < int(color_keys_.size()); ++key)
        color_keys_[key]->setToggleState((mask & (1 << key)) != 0, dontSendNotification);
    }

    void toggleColorKey(int key) {
      const auto base = vital::colorPitchClasses(int(sliders_[0]->getValue()), int(sliders_[1]->getValue()),
                                                int(sliders_[6]->getValue()));
      const int updated = base ^ (1 << key);
      if (!updated)
        return;
      sliders_[6]->setValue(updated, sendNotificationSync);
      sliders_[1]->setValue(vital::kColorCustomScale, sendNotificationSync);
      updateColorKeys();
    }

    void addKnob(const char* name, const char* label, bool bipolar = false, bool visible = true) {
      auto slider = std::make_unique<SynthSlider>(name);
      slider->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
      if (bipolar)
        slider->setBipolar();
      addSlider(slider.get(), visible);
      labels_.push_back(label);
      sliders_.push_back(std::move(slider));
    }

    const int type_;
    SynthButton on_;
    std::array<std::unique_ptr<OpenGlToggleButton>, 12> color_keys_;
    std::vector<std::unique_ptr<SynthSlider>> sliders_;
    std::vector<String> labels_;
    std::unique_ptr<RackToneGraph> graph_;
    Rectangle<int> graph_area_;
};

class EffectsContainer : public SynthSection {
  public:
    EffectsContainer(String name) : SynthSection(name) {
      // Sub sections do not inherit the parent's skin override, so the scroll
      // area states it explicitly. Without this the panels float on the default
      // skin's black instead of the rack's background.
      setSkinOverride(Skin::kAllEffects);
    }
    void paintBackground(Graphics& g) override {
      g.fillAll(findColour(Skin::kBackground, true));
      paintChildrenShadows(g);
      paintChildrenBackgrounds(g);
    }
};

EffectsInterface::EffectsInterface(const vital::output_map& mono_modulations) : SynthSection("effects") {
  // One map per instance, built before any panel asks for a readout.
  instance_modulations_.reserve(vital::constants::kMaxEffectInstances);
  for (int instance = 0; instance < vital::constants::kMaxEffectInstances; ++instance) {
    instance_modulations_.push_back(std::make_unique<vital::output_map>());
    foldInstanceModulations(mono_modulations, instance, *instance_modulations_.back());
  }

  container_ = std::make_unique<EffectsContainer>("container");

  addAndMakeVisible(viewport_);
  viewport_.setViewedComponent(container_.get());
  viewport_.addListener(this);
  viewport_.setScrollBarsShown(false, false, true, false);

  // Every slot gets a panel up front. The parameter table is static so the host
  // can automate any copy, and building them once keeps the audio thread out of
  // component allocation entirely.
  panels_.resize(vital::constants::kMaxEffectSlots);
  panel_on_.assign(vital::constants::kMaxEffectSlots, false);
  for (int instance = 0; instance < vital::constants::kMaxEffectInstances; ++instance) {
    for (int type = 0; type < vital::constants::kNumEffects; ++type) {
      int slot = vital::constants::effectSlotId(type, instance) - 1;
      panels_[slot].reset(createPanel(type, instance));
      SynthSection* panel = panels_[slot].get();
      panel->setVisible(false);
      container_->addSubSection(panel, false);
      // addSubSection only records the section and links its parent pointer; the
      // component still has to enter the JUCE hierarchy, otherwise its sliders
      // cannot resolve FullInterface and the OpenGL viewport setup dereferences
      // a null top level the first time the panel is drawn.
      container_->addChildComponent(panel);
    }
  }

  effect_order_ = std::make_unique<DragDropEffectOrder>("effect_chain_order");
  addSubSection(effect_order_.get());
  effect_order_->addListener(this);

  addSubSection(container_.get(), false);

  scroll_bar_ = std::make_unique<OpenGlScrollBar>();
  scroll_bar_->setShrinkLeft(true);
  addAndMakeVisible(scroll_bar_.get());
  addOpenGlComponent(scroll_bar_->getGlComponent());
  scroll_bar_->addListener(this);

  setOpaque(false);
  setSkinOverride(Skin::kAllEffects);

  // Panels and the rack swallow their own mouse events, so listening to
  // children is the only way this interface can see a click outside the add
  // menu and close it.
  addMouseListener(this, true);

  // The rack pushes changes as they happen; the timer only exists to catch the
  // panel's own power button, which writes the parameter directly.
  startTimerHz(8);
}

EffectsInterface::~EffectsInterface() {
  stopTimer();
  panels_.clear();
  instance_modulations_.clear();
  effect_order_ = nullptr;
}

SynthSection* EffectsInterface::createPanel(int type, int instance) {
  const vital::output_map& modulations = *instance_modulations_[instance];
  String name = panelName(type, instance);

  switch (type) {
    case vital::constants::kChorus:
      return new ChorusSection(name, modulations, instance);
    case vital::constants::kCompressor:
      return new CompressorSection(name, instance);
    case vital::constants::kDelay:
      return new DelaySection(name, modulations, instance);
    case vital::constants::kDistortion:
      return new DistortionSection(name, modulations, instance);
    case vital::constants::kEq:
      return new EqualizerSection(name, modulations, instance);
    case vital::constants::kFlanger:
      return new FlangerSection(name, modulations, instance);
    case vital::constants::kPhaser:
      return new PhaserSection(name, modulations, instance);
    case vital::constants::kReverb:
      return new ReverbSection(name, modulations, instance);
    case vital::constants::kFrequencyShift:
    case vital::constants::kColor:
    case vital::constants::kGainPan:
    case vital::constants::kWaveDrive:
    case vital::constants::kLimiter:
    case vital::constants::kGranular:
    case vital::constants::kReverseReverb:
    case vital::constants::kAllpassPhase:
      return new RackToneSection(name, type, instance, modulations);
    case vital::constants::kFilterFx: {
      // The filter names its controls after the suffix it is handed.
      String suffix = instance == 0 ? "fx" : "fx_" + String(instance + 1);
      return new FilterSection(suffix, modulations);
    }
    default:
      return new SynthSection(name);
  }
}

SynthSection* EffectsInterface::panelForSlot(int slot_id) const {
  if (slot_id <= 0 || slot_id > vital::constants::kMaxEffectSlots)
    return nullptr;
  return panels_[slot_id - 1].get();
}

int EffectsInterface::slotEnabled(int slot_id) const {
  if (slot_id <= 0 || slot_id > vital::constants::kMaxEffectSlots)
    return false;

  SynthGuiInterface* parent = const_cast<EffectsInterface*>(this)
                                  ->findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return false;

  int type = vital::constants::effectSlotType(slot_id);
  int instance = vital::constants::effectSlotInstance(slot_id);
  std::string name = vital::controlInstanceName(
      strings::kEffectOrder[type] + "_on", instance);
  vital::control_map& controls = parent->getSynth()->getControls();
  auto control = controls.find(name);
  if (control == controls.end())
    return false;
  return control->second->value() > 0.5f;
}

void EffectsInterface::timerCallback() {
  // The rack is baked into this interface's background image, and that image is
  // produced during paint. When the window grows after the first paint the rack
  // gets taller while the image keeps the old footer, so the "+ ADD EFFECT" pill
  // was drawn tens of pixels above the rect its own mouse handler tests and the
  // footer went dead. Watch the height and ask for a rebake once it settles.
  if (effect_order_ && effect_order_->getHeight() != baked_rack_height_) {
    baked_rack_height_ = effect_order_->getHeight();
    repaintBackground();
  }

  syncPanelActivation();
}

void EffectsInterface::mouseDown(const MouseEvent& e) {
  if (effect_order_ == nullptr)
    return;

  if (!effect_order_->isAddMenuOpen()) {
    // The empty state draws a "+ ADD EFFECT" button straight into the baked
    // background, so there is no component to click. Catch the press by rect and
    // route it to the same menu the rack footer opens.
    Component* source = e.eventComponent ? e.eventComponent : this;
    if (effect_order_->chainEmpty()) {
      Point<int> local = getLocalPoint(source, e.getPosition());
      if (emptyStateButtonBounds().contains(local))
        effect_order_->showAddMenu();
      return;
    }

    // The rack footer button sits below the row viewport, and on a short window
    // the press lands on the interface instead of the rack, which left the add
    // menu unreachable once a chain existed. Test the pill by rect as well.
    Point<int> in_rack = effect_order_->getLocalPoint(source, e.getPosition());
    if (effect_order_->addButtonBounds().contains(in_rack))
      effect_order_->showAddMenu();
    return;
  }

  // The browser is parented to this interface, so a click outside it arrives
  // here with eventComponent pointing at whatever was under the pointer. The
  // panels swallow their own clicks, which is why this listener is registered
  // for children as well.
  Component* source = e.eventComponent;
  if (source) {
    // The rack handles its own presses: its footer opens the menu and its body
    // closes it. Reacting here as well would shut the menu on the very click
    // that opened it.
    for (Component* parent = source; parent; parent = parent->getParentComponent()) {
      if (parent == effect_order_.get())
        return;
    }

    Point<int> local = getLocalPoint(source, e.getPosition());
    if (effect_order_->addMenuBounds().contains(local))
      return;
  }

  effect_order_->closeAddMenu();
}

void EffectsInterface::syncPanelActivation() {
  bool changed = false;
  for (int index = 0; index < effect_order_->slotCount(); ++index) {
    int slot_id = effect_order_->slotAt(index);
    int slot = slot_id - 1;
    if (slot < 0 || slot >= vital::constants::kMaxEffectSlots)
      continue;

    bool on = slotEnabled(slot_id);
    SynthSection* panel = panels_[slot].get();
    // The cached flag goes stale when a slot is re-pointed at a different
    // effect while the panel behind it is rebuilt, and the rebuilt panel can
    // also be activated by its own activator before the timer runs. Compare
    // against the panel itself so a dimmed panel always gets corrected.
    if (on == panel_on_[slot] && on == panel->isActive())
      continue;

    panel_on_[slot] = on;
    if (panel->activator())
      panel->activator()->setToggleState(on, dontSendNotification);
    panel->setActive(on);
    changed = true;
  }

  if (changed) {
    setEffectPositions();
    effect_order_->repaint();
  }
}

void EffectsInterface::paintBackground(Graphics& g) {
  Colour background = findColour(Skin::kBackground, true);
  g.setColour(background);
  g.fillRect(getLocalBounds().withRight(getWidth() - findValue(Skin::kLargePadding) / 2));
  paintChildBackground(g, effect_order_.get());

  if (effect_order_ && effect_order_->chainEmpty())
    paintEmptyState(g);

  redoBackgroundImage();
  redoAddMenuImage();
}

void EffectsInterface::redoAddMenuImage() {
  Rectangle<int> area = effect_order_ ? effect_order_->addMenuBounds() : Rectangle<int>();
  if (area.isEmpty()) {
    add_menu_image_.setOwnImage(Image());
    repaint();
    return;
  }

  int mult = getPixelMultiple();
  Image menu_image = Image(Image::ARGB, area.getWidth() * mult, area.getHeight() * mult, true);

  Graphics menu_graphics(menu_image);
  menu_graphics.addTransform(AffineTransform::scale(mult));
  // The menu paints in its own local coordinates and the image is exactly the
  // menu's bounds, so the two origins already line up.
  effect_order_->paintAddMenu(menu_graphics);
  add_menu_image_.setOwnImage(menu_image);
  // The image lives outside the JUCE paint tree, so nothing would ask for a new
  // frame on its own; the menu would stay invisible until something else moved.
  repaint();
}

void EffectsInterface::paintEmptyState(Graphics& g) {
  Rectangle<int> area = viewport_.getBounds();
  if (area.getWidth() <= 0 || area.getHeight() <= 0)
    return;

  Rectangle<int> block = area.reduced(findValue(Skin::kLargePadding) * 2);
  int center_y = block.getCentreY();

  g.setColour(findColour(Skin::kBodyText, true).withAlpha(0.55f));
  g.setFont(Fonts::instance()->proportional_light().withPointHeight(size_ratio_ * 20.0f));
  g.drawText("No Effects Added", block.getX(), center_y - 34, block.getWidth(), 30,
             Justification::centred);

  g.setColour(findColour(Skin::kBodyText, true).withAlpha(0.35f));
  g.setFont(Fonts::instance()->proportional_light().withPointHeight(size_ratio_ * 12.0f));
  g.drawText("Use + ADD EFFECT on the left to build a chain.",
             block.getX(), center_y, block.getWidth(), 22, Justification::centred);

  Rectangle<int> button = emptyStateButtonBounds();
  // The palette slots behind kWidgetSecondary1/kWidgetAccent1 are unused in this
  // theme and resolve to the placeholder red, which put a bright red plate in the
  // middle of the rack. Body/border/text are the same three the rest of the rack
  // is built from, so the empty state reads as part of the instrument.
  g.setColour(findColour(Skin::kBody, true));
  g.fillRoundedRectangle(button.toFloat(), 5.0f);
  g.setColour(findColour(Skin::kBorder, true));
  g.drawRoundedRectangle(button.toFloat().reduced(0.5f), 5.0f, 1.2f);
  g.setColour(findColour(Skin::kBodyText, true).withAlpha(0.95f));
  g.setFont(Fonts::instance()->proportional_regular().withPointHeight(size_ratio_ * 11.0f));
  g.drawText("+  ADD EFFECT", button, Justification::centred);
}

Rectangle<int> EffectsInterface::emptyStateButtonBounds() const {
  Rectangle<int> area = viewport_.getBounds();
  if (area.getWidth() <= 0 || area.getHeight() <= 0)
    return Rectangle<int>();

  Rectangle<int> block = area.reduced(findValue(Skin::kLargePadding) * 2);
  int center_y = block.getCentreY();

  Rectangle<int> button(0, center_y + 30, 168, 34);
  button.setX(block.getCentreX() - button.getWidth() / 2);
  return button;
}

void EffectsInterface::redoBackgroundImage() {
  Colour background = findColour(Skin::kBackground, true);

  int container_width = container_->getWidth();
  int container_height = container_->getHeight();
  if (container_width <= 0 || container_height <= 0) {
    background_.setOwnImage(Image());
    return;
  }

  int height = std::max(container_height, getHeight());
  int mult = getPixelMultiple();
  Image background_image = Image(Image::ARGB, container_width * mult, height * mult, true);

  Graphics background_graphics(background_image);
  background_graphics.addTransform(AffineTransform::scale(mult));
  background_graphics.fillAll(background);
  container_->paintBackground(background_graphics);
  background_.setOwnImage(background_image);
}

void EffectsInterface::resized() {
  static constexpr float kEffectOrderWidthPercent = 0.28f;

  ScopedLock lock(open_gl_critical_section_);

  int large_padding = findValue(Skin::kLargePadding);
  int shadow_width = getComponentShadowWidth();

  if (expanded_panel_) {
    // The rack and the scroll bar step aside so the graph gets the whole tab.
    effect_order_->setVisible(false);
    scroll_bar_->setVisible(false);
    scroll_bar_->getGlComponent()->setVisible(false);
    viewport_.setBounds(0, 0, getWidth(), getHeight());
  }
  else {
    effect_order_->setVisible(true);
    scroll_bar_->setVisible(true);
    scroll_bar_->getGlComponent()->setVisible(true);

    const int order_width = std::min(int(getWidth() * 0.36f),
                                     std::max(roundToInt(180.0f * size_ratio_),
                                              roundToInt(getWidth() * kEffectOrderWidthPercent)));
    effect_order_->setSizeRatio(size_ratio_);
    effect_order_->setBounds(0, 0, order_width, getHeight());
    int viewport_x = order_width + large_padding - shadow_width;
    int viewport_width = getWidth() - viewport_x - large_padding + 2 * shadow_width;
    viewport_.setBounds(viewport_x, 0, viewport_width, getHeight());

    scroll_bar_->setBounds(getWidth() - large_padding + 1, 0, large_padding - 2, getHeight());
    scroll_bar_->setColor(findColour(Skin::kBodyText, true).withAlpha(0.45f));
    scroll_bar_->getGlComponent()->setBounds(scroll_bar_->getBounds());
  }

  setEffectPositions();

  // The viewport is placed from its left padding minus the shadow width, which
  // can reach back over the rack column. It paints nothing there but it would
  // still swallow the rack's clicks, so the rack stays in front.
  effect_order_->toFront(false);
  effect_order_->raiseAddMenu();

  SynthSection::resized();

  // The rack is not painted by JUCE: it is baked into this interface's
  // background image by paintBackground. That bake captured the rack's footer at
  // whatever height it had the last time the image was made, so after a layout
  // change the "+ ADD EFFECT" pill stayed drawn tens of pixels above the rect the
  // mouse actually tests, and the footer could not be clicked. Rebake here so the
  // pill and its hit area always come from the same layout pass.
  repaintBackground();
}

void EffectsInterface::rackChanged() {
  ScopedLock lock(open_gl_critical_section_);

  syncPanelActivation();
  setEffectPositions();
  repaintBackground();
}

void EffectsInterface::addMenuChanged() {
  ScopedLock lock(open_gl_critical_section_);
  redoAddMenuImage();
}

void EffectsInterface::rackControlsReset() {
  ScopedLock lock(open_gl_critical_section_);

  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent) {
    vital::control_map& controls = parent->getSynth()->getControls();
    SynthSection::setAllValues(controls);
  }

  syncPanelActivation();
  setEffectPositions();
  repaintBackground();
}

bool EffectsInterface::expandedPanelInChain() const {
  if (expanded_panel_ == nullptr)
    return false;

  for (int index = 0; index < effect_order_->slotCount(); ++index) {
    int slot_id = effect_order_->slotAt(index);
    if (panelForSlot(slot_id) != expanded_panel_)
      continue;
    if (slotEnabled(slot_id) && !effect_order_->slotFolded(slot_id))
      return true;
  }
  return false;
}

void EffectsInterface::collapseExpandedPanel() {
  if (expanded_panel_ == nullptr)
    return;

  expanded_panel_->setGraphExpanded(false);
  expanded_panel_ = nullptr;
}

void EffectsInterface::toggleExpandedPanel(SynthSection* panel) {
  if (panel == nullptr)
    return;

  ScopedLock lock(open_gl_critical_section_);

  if (expanded_panel_ == panel) {
    collapseExpandedPanel();
    resized();
    viewport_.setViewPosition(expanded_return_position_);
    repaintBackground();
    return;
  }

  expanded_return_position_ = viewport_.getViewPosition();
  collapseExpandedPanel();
  expanded_panel_ = panel;
  expanded_panel_->setGraphExpanded(true);

  resized();
  repaintBackground();
}

void EffectsInterface::setEffectPositions() {
  if (getWidth() <= 0 || getHeight() <= 0)
    return;

  int padding = getPadding();
  int large_padding = findValue(Skin::kLargePadding);
  int shadow_width = getComponentShadowWidth();
  Point<int> position = viewport_.getViewPosition();

  // Panels that just left the chain keep their bounds otherwise and land on top
  // of whichever effect moved up into their place.
  for (auto& panel : panels_)
    panel->setVisible(false);

  // A panel removed from the chain while it was blown up has nowhere to live.
  if (expanded_panel_ && !expandedPanelInChain())
    collapseExpandedPanel();

  int y = 0;
  if (expanded_panel_) {
    expanded_panel_->setVisible(true);
    expanded_panel_->setBounds(0, 0, viewport_.getWidth(), viewport_.getHeight());
    y = viewport_.getHeight();
  }
  else {
    int start_x = effect_order_->getRight() + large_padding;
    int effect_width = getWidth() - start_x - large_padding;
    int knob_section_height = getKnobSectionHeight();
    int widget_margin = findValue(Skin::kWidgetMargin);
    int effect_height = 2 * knob_section_height - widget_margin;

    for (int index = 0; index < effect_order_->slotCount(); ++index) {
      int slot_id = effect_order_->slotAt(index);
      SynthSection* panel = panelForSlot(slot_id);
      if (panel == nullptr)
        continue;

      bool folded = effect_order_->slotFolded(slot_id);
      bool enabled = slotEnabled(slot_id);
      if (folded || !enabled)
        continue;

      panel->setVisible(true);
      panel->setBounds(shadow_width, y, effect_width, effect_height);
      y += effect_height + padding;
    }
  }

  if (expanded_panel_) {
    container_->setBounds(0, 0, viewport_.getWidth(), std::max(0, y));
    viewport_.setViewPosition(Point<int>(0, 0));
  }
  else {
    container_->setBounds(0, 0, viewport_.getWidth(), std::max(0, y - padding));
    viewport_.setViewPosition(position);
  }

  for (Listener* listener : listeners_)
    listener->effectsMoved();

  container_->setScrollWheelEnabled(false);
  setScrollBarRange();
  repaintBackground();
}

void EffectsInterface::initOpenGlComponents(OpenGlWrapper& open_gl) {
  background_.init(open_gl);
  add_menu_image_.init(open_gl);
  SynthSection::initOpenGlComponents(open_gl);
}

void EffectsInterface::renderOpenGlComponents(OpenGlWrapper& open_gl, bool animate) {
  ScopedLock lock(open_gl_critical_section_);

  // An empty chain gives the container no height, so there is no background
  // texture to draw. That must not short-circuit the rest of the pass: the add
  // menu is exactly the thing that gets used while the chain is empty.
  bool has_background = background_.getImageWidth() > 0 && background_.getImageHeight() > 0;
  if (has_background) {
    OpenGlComponent::setViewPort(&viewport_, open_gl);

    float image_width = vital::utils::nextPowerOfTwo(background_.getImageWidth());
    float image_height = vital::utils::nextPowerOfTwo(background_.getImageHeight());
    int mult = getPixelMultiple();
    float width_ratio = image_width / (container_->getWidth() * mult);
    float height_ratio = image_height / (viewport_.getHeight() * mult);
    float y_offset = (2.0f * viewport_.getViewPositionY()) / getHeight();

    background_.setTopLeft(-1.0f, 1.0f + y_offset);
    background_.setTopRight(-1.0 + 2.0f * width_ratio, 1.0f + y_offset);
    background_.setBottomLeft(-1.0f, 1.0f - 2.0f * height_ratio + y_offset);
    background_.setBottomRight(-1.0 + 2.0f * width_ratio, 1.0f - 2.0f * height_ratio + y_offset);

    background_.setColor(Colours::white);
    background_.drawImage(open_gl);
  }

  SynthSection::renderOpenGlComponents(open_gl, animate);

  Rectangle<int> menu_area = effect_order_ ? effect_order_->addMenuBounds() : Rectangle<int>();
  if (menu_area.isEmpty() || add_menu_image_.getImageWidth() <= 0)
    return;

  if (!OpenGlComponent::setViewPort(this, menu_area, open_gl))
    return;

  // The texture is uploaded padded to the next power of two (512x512 for the
  // 372x452 menu), so texture coordinates 0..1 span the padding as well and the
  // menu would draw at 372/512 of its real width. Oversize the quad by the pad
  // ratio instead and let the viewport clip the padding -- same trick the
  // background layer above uses.
  float width_ratio = vital::utils::nextPowerOfTwo(add_menu_image_.getImageWidth()) /
                      (1.0f * add_menu_image_.getImageWidth());
  float height_ratio = vital::utils::nextPowerOfTwo(add_menu_image_.getImageHeight()) /
                       (1.0f * add_menu_image_.getImageHeight());

  add_menu_image_.setTopLeft(-1.0f, 1.0f);
  add_menu_image_.setBottomLeft(-1.0f, 1.0f - 2.0f * height_ratio);
  add_menu_image_.setBottomRight(-1.0f + 2.0f * width_ratio, 1.0f - 2.0f * height_ratio);
  add_menu_image_.setTopRight(-1.0f + 2.0f * width_ratio, 1.0f);
  add_menu_image_.setColor(Colours::white);
  add_menu_image_.drawImage(open_gl);
}

void EffectsInterface::destroyOpenGlComponents(OpenGlWrapper& open_gl) {
  background_.destroy(open_gl);
  add_menu_image_.destroy(open_gl);
  SynthSection::destroyOpenGlComponents(open_gl);
}

void EffectsInterface::scrollBarMoved(ScrollBar* scroll_bar, double range_start) {
  viewport_.setViewPosition(Point<int>(0, range_start));
}

void EffectsInterface::setScrollBarRange() {
  scroll_bar_->setRangeLimits(0.0, container_->getHeight());
  scroll_bar_->setCurrentRange(scroll_bar_->getCurrentRangeStart(), viewport_.getHeight(),
                               dontSendNotification);
}
