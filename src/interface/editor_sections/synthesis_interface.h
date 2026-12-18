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
#include "filter_section.h"
#include "open_gl_image.h"
#include "open_gl_multi_quad.h"
#include "oscillator_section.h"
#include "sample_section.h"
#include "synth_section.h"

class ArpSection;
class ChordSection;
class ScaleSection;
class SoundFontSection;
class SynthesisContainer;
class SynthesisViewport;

class SynthesisInterface : public SynthSection, public OscillatorSection::Listener,
                           public SampleSection::Listener, public FilterSection::Listener,
                           public ScrollBar::Listener {
  public:
    SynthesisInterface(Authentication* auth,
                       const vital::output_map& mono_modulations,
                       const vital::output_map& poly_modulations);
    virtual ~SynthesisInterface();

    void paintBackground(Graphics& g) override;
    void paintChildrenShadows(Graphics& g) override { }
    void resized() override;
    void setAllValues(vital::control_map& controls) override;
    void visibilityChanged() override;

    void initOpenGlComponents(OpenGlWrapper& open_gl) override;
    void renderOpenGlComponents(OpenGlWrapper& open_gl, bool animate) override;
    void destroyOpenGlComponents(OpenGlWrapper& open_gl) override;

    void scrollBarMoved(ScrollBar* scroll_bar, double range_start) override;
    void mouseDown(const MouseEvent& e) override;
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel) override;
    void setScrollBarRange();
    void redoBackgroundImage();

    void setFocus() { grabKeyboardFocus(); }
    void distortionTypeChanged(OscillatorSection* section, int type) override;
    void oscillatorDestinationChanged(OscillatorSection* section, int destination) override;

    void sampleDestinationChanged(SampleSection* section, int destination) override;

    bool filterSerialInputSelected(FilterSection* section, int source) override;
    void oscInputToggled(FilterSection* section, int index, bool on) override;
    void sampleInputToggled(FilterSection* section, int index, bool on) override;

    Slider* getWaveFrameSlider(int index) { return oscillators_[index]->getWaveFrameSlider(); }
    Rectangle<int> getOscillatorBounds(int index);
    const OscillatorSection* getOscillatorSection(int index) const { return oscillators_[index].get(); }

    void setWavetableName(int index, String name) { oscillators_[index]->setName(name); }

    FilterSection* getFilterSection1() { return filters_[0].get(); }
    FilterSection* getFilterSection2() { return filters_[1].get(); }
    OscillatorSection* getOscillatorSection(int index) { return oscillators_[index].get(); }

    // ARP and CHORD are mutually exclusive, so each section needs to reach the
    // other to clear its active state when the user flips one on.
    ArpSection* getArpSection() { return arp_section_.get(); }
    ChordSection* getChordSection() { return chord_section_.get(); }

    bool hasOscillator(int index) const { return modulePresent(index); }
    bool hasSampler(int index) const { return modulePresent(vital::kNumOscillators + index); }
    bool hasSoundFont() const;

    // Scroll the synthesis view by a delta in pixels. Clamped to the content.
    void scrollBy(int delta);
    void scrollToTop();

  private:
    int contentHeight() const;
    void showAddModule();
    void showRemoveModule();
    void setModuleSlot(int slot, bool present);
    void updateRack();
    bool modulePresent(int index) const { return rack_slots_ & (1 << index); }
    SynthSection* moduleAt(int slot) const;
    std::string moduleControl(int slot) const;
    int rack_slots_ = 1;
    std::unique_ptr<OpenGlToggleButton> add_module_;

    std::unique_ptr<FilterSection> filters_[vital::kNumFilters];
    std::unique_ptr<OscillatorSection> oscillators_[vital::kNumOscillators];
    std::unique_ptr<SampleSection> samplers_[vital::kNumSamplers];
    std::unique_ptr<SoundFontSection> soundfont_;
    std::unique_ptr<ArpSection> arp_section_;
    std::unique_ptr<ChordSection> chord_section_;
    std::unique_ptr<ScaleSection> scale_section_;
    std::unique_ptr<SynthesisContainer> container_;
    std::unique_ptr<SynthesisViewport> viewport_;
    std::unique_ptr<OpenGlScrollBar> scroll_bar_;
    OpenGlImage background_;
    CriticalSection open_gl_critical_section_;
    int content_height_;
    int last_background_width_ = 0;
    int last_background_height_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SynthesisInterface)
};
