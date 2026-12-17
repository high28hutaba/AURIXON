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

class SynthButton;
class SynthSlider;
class TempoSelector;
class TextSelector;

// AURIXON note stage editors. Both sections lay out twelve semitone keys like
// a piano: white keys full height, black keys half height on the top edge, so
// the selected intervals read at a glance.
class ArpSection : public SynthSection, private juce::Timer {
  public:
    ArpSection();
    virtual ~ArpSection();

    void paintBackground(Graphics& g) override;
    void paintBackgroundShadow(Graphics& g) override { if (isActive()) paintTabShadow(g); }
    void resized() override;
    void sliderValueChanged(Slider* changed_slider) override;
    void buttonClicked(Button* clicked_button) override;

  private:
    void timerCallback() override;
    void setPlayGlow(int key, float amount);

    std::unique_ptr<SynthButton> on_;
    std::unique_ptr<SynthButton> notes_[vital::kNumNotes];
    std::unique_ptr<SynthSlider> octaves_;
    std::unique_ptr<TextSelector> shape_;
    std::unique_ptr<SynthSlider> rate_;
    std::unique_ptr<SynthSlider> rate_tempo_;
    std::unique_ptr<SynthSlider> keytrack_transpose_;
    std::unique_ptr<SynthSlider> keytrack_tune_;
    std::unique_ptr<TempoSelector> rate_sync_;
    std::unique_ptr<SynthSlider> gate_;

    int display_key_;
    float pulse_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ArpSection)
};

class ChordSection : public SynthSection {
  public:
    ChordSection();
    virtual ~ChordSection();

    void paintBackground(Graphics& g) override;
    void paintBackgroundShadow(Graphics& g) override { if (isActive()) paintTabShadow(g); }
    void resized() override;
    void buttonClicked(Button* clicked_button) override;

  private:
    std::unique_ptr<SynthButton> on_;
    std::unique_ptr<SynthButton> notes_[vital::kNumNotes];

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChordSection)
};

// Scale lock sits after the chord row. The twelve keys are a display, not a
// control: they show which semitones the current root and scale type allow, so
// the mask can be read at a glance while playing.
class ScaleSection : public SynthSection {
  public:
    ScaleSection();
    virtual ~ScaleSection();

    void paintBackground(Graphics& g) override;
    void paintBackgroundShadow(Graphics& g) override { if (isActive()) paintTabShadow(g); }
    void resized() override;

  private:
    Rectangle<int> getScaleDisplayBounds();

    std::unique_ptr<SynthButton> on_;
    std::unique_ptr<TextSelector> root_;
    std::unique_ptr<TextSelector> type_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ScaleSection)
};

