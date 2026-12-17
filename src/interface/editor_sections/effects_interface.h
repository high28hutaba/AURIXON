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
#include "default_look_and_feel.h"
#include "drag_drop_effect_order.h"
#include "open_gl_image.h"
#include "open_gl_multi_quad.h"
#include "synth_constants.h"
#include "synth_section.h"

#include <functional>
#include <memory>
#include <vector>

class EffectsContainer;
class ChorusSection;
class CompressorSection;
class DelaySection;
class DistortionSection;
class DragDropEffectOrder;
class EqualizerSection;
class FilterSection;
class FlangerSection;
class PhaserSection;
class ReverbSection;

class EffectsViewport : public Viewport {
  public:
    class Listener {
      public:
        virtual ~Listener() { }
        virtual void effectsScrolled(int position) = 0;
    };

    void addListener(Listener* listener) { listeners_.push_back(listener); }
    void visibleAreaChanged(const Rectangle<int>& visible_area) override {
      for (Listener* listener : listeners_)
        listener->effectsScrolled(visible_area.getY());

      Viewport::visibleAreaChanged(visible_area);
    }

  private:
    std::vector<Listener*> listeners_;
};

// The right hand side of the effects tab. One panel exists for every slot the
// rack can hold; the chain decides which of them are laid out and in what order.
// Panels are built once at startup because the parameter table is static, which
// is what lets the host automate the third copy of a chorus as easily as the
// first.
class EffectsInterface : public SynthSection, public DragDropEffectOrder::Listener,
                         public ScrollBar::Listener, EffectsViewport::Listener,
                         public Timer {
  public:
    class Listener {
      public:
        virtual ~Listener() { }
        virtual void effectsMoved() = 0;
    };

    EffectsInterface(const vital::output_map& mono_modulations);
    virtual ~EffectsInterface();

    void paintBackground(Graphics& g) override;
    void paintChildrenShadows(Graphics& g) override { }
    void resized() override;
    void redoBackgroundImage();

    // The rack calls this whenever the chain, the fold state or a power switch
    // changes, so the panel column follows without knowing who moved.
    void rackChanged() override;
    void rackControlsReset() override;
    void addMenuChanged() override;

    void setFocus() { grabKeyboardFocus(); }
    void setEffectPositions();

    // One panel at a time can be blown up to fill the tab. The panel keeps its
    // component and its parameter bindings, so expanding never disturbs the DSP
    // or the stored settings.
    void toggleExpandedPanel(SynthSection* panel);
    bool isPanelExpanded(const SynthSection* panel) const { return expanded_panel_ == panel; }

    // Clicking anywhere on the tab that is not the browser closes it, which is
    // what "click outside to dismiss" means when the popup lives on this panel.
    void mouseDown(const MouseEvent& e) override;

    void initOpenGlComponents(OpenGlWrapper& open_gl) override;
    void renderOpenGlComponents(OpenGlWrapper& open_gl, bool animate) override;
    void destroyOpenGlComponents(OpenGlWrapper& open_gl) override;

    void scrollBarMoved(ScrollBar* scroll_bar, double range_start) override;
    void setScrollBarRange();

    void timerCallback() override;

    void addListener(Listener* listener) { listeners_.push_back(listener); }
    void effectsScrolled(int position) override {
      setScrollBarRange();
      scroll_bar_->setCurrentRange(position, viewport_.getHeight());

      for (Listener* listener : listeners_)
        listener->effectsMoved();
    }

  private:
    SynthSection* createPanel(int type, int instance);
    SynthSection* panelForSlot(int slot_id) const;
    int slotEnabled(int slot_id) const;
    void syncPanelActivation();
    void paintEmptyState(Graphics& g);
    Rectangle<int> emptyStateButtonBounds() const;
    void redoAddMenuImage();
    bool expandedPanelInChain() const;
    void collapseExpandedPanel();

    std::vector<Listener*> listeners_;
    EffectsViewport viewport_;
    std::unique_ptr<EffectsContainer> container_;
    OpenGlImage background_;
    // The add menu is wider than the rack column and has to sit over the panel
    // column, which is drawn as a texture. Baking it into the background image
    // would put it underneath that texture, so it gets its own layer on top.
    OpenGlImage add_menu_image_;
    CriticalSection open_gl_critical_section_;

    // One modulation map per instance. The panels look their readouts up by the
    // unnumbered name, so a copy is handed the same map with its own entries
    // folded down onto the base names.
    std::vector<std::unique_ptr<vital::output_map>> instance_modulations_;
    std::vector<std::unique_ptr<SynthSection>> panels_;
    std::vector<bool> panel_on_;
    std::unique_ptr<DragDropEffectOrder> effect_order_;
    std::unique_ptr<OpenGlScrollBar> scroll_bar_;
    // Height of the rack the current background bake was made from. The footer's
    // pill is painted from this, so a mismatch means the image is stale.
    int baked_rack_height_ = 0;
    SynthSection* expanded_panel_ = nullptr;
    Point<int> expanded_return_position_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(EffectsInterface)
};
