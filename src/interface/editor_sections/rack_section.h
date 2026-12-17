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

#pragma once

#include "JuceHeader.h"
#include "open_gl_multi_quad.h"
#include "synth_constants.h"
#include "synth_section.h"

#include <functional>

class SynthButton;
class SynthSlider;
class TextSelector;

// Vertical peak bar for one rack slot. Reads the DSP peak from the audio
// thread and decays it so the meter falls instead of flickering.
class RackLevelMeter : public OpenGlQuad {
  public:
    RackLevelMeter(int index) : OpenGlQuad(Shaders::kColorFragment), index_(index), level_(0.0f) { }

    void setLevelProvider(std::function<float()> provider) { provider_ = std::move(provider); }
    void reset() { level_ = 0.0f; }

    void render(OpenGlWrapper& open_gl, bool animate) override {
      float target = 0.0f;
      if (provider_)
        target = provider_();

      level_ = std::max(target, level_ * 0.88f);
      float height = std::min(1.0f, level_ * 1.6f);

      setQuad(0, -1.0f, -1.0f, 2.0f, 2.0f * height);
      setColor(findColour(Skin::kWidgetPrimary1, true));
      OpenGlQuad::render(open_gl, animate);
    }

  private:
    int index_;
    std::function<float()> provider_;
    float level_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(RackLevelMeter)
};

// AURIXON effect rack editor. Eight rows, each one serial slot of the rack
// module. The row controls are generic (on, type, A, B, C, D) because the
// meaning of each knob depends on the selected effect type.
class RackSection : public SynthSection {
  public:
    RackSection(std::function<float(int)> level_provider);
    virtual ~RackSection();

    void paintBackground(Graphics& g) override;
    void paintBackgroundShadow(Graphics& g) override { if (isActive()) paintTabShadow(g); }
    void resized() override;
    void sliderValueChanged(Slider* changed_slider) override;
    void setActive(bool active) override;

    static String legendForType(int type);
    int knobHeight() {
      return (int)(0.68f * getKnobSectionHeight());
    }
    int rowHeight() {
      return knobHeight() + (int)getTextComponentHeight() +
             (int)findValue(Skin::kWidgetMargin);
    }

  private:
    struct Slot {
      std::unique_ptr<SynthButton> on;
      std::unique_ptr<TextSelector> type;
      std::unique_ptr<SynthSlider> a;
      std::unique_ptr<SynthSlider> b;
      std::unique_ptr<SynthSlider> c;
      std::unique_ptr<SynthSlider> d;
      std::unique_ptr<RackLevelMeter> meter;
    };

    std::function<float(int)> level_provider_;
    Slot slots_[vital::kNumRackSlots];

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(RackSection)
};
