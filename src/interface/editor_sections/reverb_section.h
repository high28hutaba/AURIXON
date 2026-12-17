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
#include "bar_renderer.h"
#include "equalizer_response.h"
#include "synth_section.h"

class SynthButton;

// Echo-density plot of the feedback network. Every bar is a real feedback tap:
// the line delays come from Reverb::kFeedbackDelays scaled by the Size control,
// the height is the tap's amplitude after the Decay Time T60 has been applied,
// and the silent run at the start is the pre-delay. Nothing here is decorative.
class ReverbTailViewer : public BarRenderer {
  public:
    static constexpr int kResolution = 160;
    static constexpr float kMinDb = -60.0f;
    static constexpr int kLines = 16;

    ReverbTailViewer();

    void render(OpenGlWrapper& open_gl, bool animate) override;
    void setSliders(SynthSlider* decay_time, SynthSlider* size, SynthSlider* delay,
                    SynthSlider* chorus_amount) {
      decay_time_ = decay_time;
      size_ = size;
      delay_ = delay;
      chorus_amount_ = chorus_amount;
    }
    void setActive(bool active) { active_ = active; }

    // Window the tail is drawn over. Follows the Decay Time so a short reverb
    // fills the graph instead of dying in the first tenth of a fixed 8 s span.
    float spanSeconds() const;
    float decaySeconds() const;

    void mouseDoubleClick(const MouseEvent& e) override {
      if (SynthSection* section = findParentComponentOfClass<SynthSection>())
        section->toggleGraphExpanded();
    }

  private:
    void drawEchoes(OpenGlWrapper& open_gl, bool animate);

    SynthSlider* decay_time_;
    SynthSlider* size_;
    SynthSlider* delay_;
    SynthSlider* chorus_amount_;
    bool active_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ReverbTailViewer)
};

class ReverbSection : public SynthSection, public EqualizerResponse::Listener {
  public:
    static constexpr float kFeedbackFilterBuffer = 0.4f;

    ReverbSection(String name, const vital::output_map& mono_modulations, int instance = 0);
    ~ReverbSection();

    void paintBackground(Graphics& g) override;
    void paintBackgroundShadow(Graphics& g) override { if (isActive()) paintTabShadow(g); }
    void resized() override;
    void setActive(bool active) override;
    void sliderValueChanged(Slider* slider) override;
    void buttonClicked(Button* button) override;

    void lowBandSelected() override;
    void midBandSelected() override { }
    void highBandSelected() override;
  
  private:
    void paintGraphChrome(Graphics& g);

    std::unique_ptr<SynthButton> on_;
    std::unique_ptr<OpenGlShapeButton> expand_;
    std::unique_ptr<EqualizerResponse> feedback_eq_response_;
    std::unique_ptr<TabSelector> selected_eq_band_;
    std::unique_ptr<SynthSlider> decay_time_;
    std::unique_ptr<SynthSlider> low_pre_cutoff_;
    std::unique_ptr<SynthSlider> high_pre_cutoff_;
    std::unique_ptr<SynthSlider> low_cutoff_;
    std::unique_ptr<SynthSlider> low_gain_;
    std::unique_ptr<SynthSlider> high_cutoff_;
    std::unique_ptr<SynthSlider> high_gain_;
    std::unique_ptr<SynthSlider> chorus_amount_;
    std::unique_ptr<SynthSlider> chorus_frequency_;
    std::unique_ptr<SynthSlider> size_;
    std::unique_ptr<SynthSlider> delay_;
    std::unique_ptr<SynthSlider> dry_wet_;
    std::unique_ptr<ReverbTailViewer> tail_;

    Rectangle<int> graph_area_;
    Rectangle<int> tail_area_;
    float tail_span_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ReverbSection)
};

