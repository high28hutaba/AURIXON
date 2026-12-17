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
#include "synth_constants.h"
#include "synth_section.h"

#include <set>
#include <string>
#include <vector>

class DragDropEffectOrder;
class EffectBrowser;

// One row of the rack. Painted with plain JUCE drawing rather than OpenGL so the
// list can live inside a scroll viewport: the tab renders its panels through a
// single OpenGL viewport pass, and a second one would fight it.
class RackRow : public Component {
  public:
    enum ButtonHit {
      kNoButton,
      kPowerButton,
      kFoldButton,
      kDuplicateButton,
      kDeleteButton
    };

    RackRow(DragDropEffectOrder* owner, int slot_id);

    void paint(Graphics& g) override;
    void mouseDown(const MouseEvent& e) override;
    void mouseDrag(const MouseEvent& e) override;
    void mouseUp(const MouseEvent& e) override;
    void mouseMove(const MouseEvent& e) override;
    void mouseExit(const MouseEvent& e) override;

    int slotId() const { return slot_id_; }
    void setRowHeight(int height) { row_height_ = height; }
    void setDragging(bool dragging) { dragging_ = dragging; refresh(); }
    void refresh();
    bool isDragging() const { return dragging_; }
    bool isHovered() const { return hover_; }
    int hoverButton() const { return hover_button_; }

  private:
    ButtonHit buttonAt(int x, int y) const;
    Rectangle<int> buttonBounds(ButtonHit button) const;

    DragDropEffectOrder* owner_;
    int slot_id_;
    int row_height_;
    int hover_button_;
    bool hover_;
    bool dragging_;
    bool pressed_;
    ButtonHit pressed_button_;
};

// The left column of the effects tab: the chain itself. Rows are added and
// removed by the user, any number of copies of one effect can sit in the chain,
// and the order is the order the audio runs through.
class DragDropEffectOrder : public SynthSection {
  public:
    class Listener {
      public:
        virtual ~Listener() { }
        virtual void rackChanged() = 0;
        // Parameters were rewritten behind the panels (a reset or a duplicate),
        // so they need to re-read every control.
        virtual void rackControlsReset() { }
        // Only the add menu's own pixels changed (hover, scroll, search), so the
        // panel column does not have to be rebaked.
        virtual void addMenuChanged() { }
    };

    static constexpr int kHeaderHeight = 52;
    static constexpr int kRowHeight = 34;
    static constexpr int kRowSpacing = 3;
    static constexpr int kFooterHeight = 30;

    DragDropEffectOrder(String name);
    ~DragDropEffectOrder() override;

    void resized() override;
    void paintBackground(Graphics& g) override;
    void setAllValues(vital::control_map& controls) override;

    // Rows are drawn by the rack's background bake, so a row that changes its
    // look asks the rack for a fresh bake instead of repainting itself.
    void refreshRack();
    void refreshAddMenu();

    void addListener(Listener* listener) { listeners_.push_back(listener); }

    int slotCount() const { return (int)chain_.size(); }
    int slotAt(int index) const;
    int slotType(int slot_id) const;
    int slotInstance(int slot_id) const;
    int rowIndex(int slot_id) const { return indexOfSlot(slot_id); }
    bool slotEnabled(int slot_id) const;
    bool slotFolded(int slot_id) const;
    bool slotSelected(int slot_id) const;
    int enabledCount() const;
    bool chainEmpty() const { return chain_.empty(); }

    void mouseDown(const MouseEvent& e) override;
    void mouseDrag(const MouseEvent& e) override;
    void mouseUp(const MouseEvent& e) override;
    bool keyPressed(const KeyPress& key) override;

    void toggleSlotEnabled(int slot_id);
    void toggleSlotFolded(int slot_id);
    void duplicateSlot(int slot_id);
    void deleteSlot(int slot_id);
    void deleteSelected();
    void moveSlotUp(int slot_id);
    void moveSlotDown(int slot_id);
    void selectSlot(int slot_id, bool additive);

    void showAddMenu();
    void closeAddMenu();
    bool isAddMenuOpen() const;
    Rectangle<int> addMenuBounds() const;
    void addEffect(int type);

    // The browser has no JUCE paint of its own; the interface bakes it into the
    // OpenGL background alongside the rack.
    void paintAddMenu(Graphics& g);
    void raiseAddMenu();

    // The footer pill's rect, in this component's space. The interface hit-tests
    // it too: a press on the footer can land above the rack's own mouse handler.
    Rectangle<int> addButtonBounds() const;

    void setBypass(bool bypass);
    void setGlobalMix(float mix);

    // Right click on a row: reset, reorder, duplicate, delete.
    enum RowMenu {
      kRowMenuReset = 1,
      kRowMenuMoveUp,
      kRowMenuMoveDown,
      kRowMenuDuplicate,
      kRowMenuDelete,
      kRowMenuDeleteSelected
    };
    void showRowMenu(int slot_id, Point<int> position);
    void resetSlot(int slot_id);

    // Row gesture hand-off. Rows live in the scroll viewport, so the list does
    // the reordering with coordinates already translated into its own space.
    void beginRowDrag(int slot_id, int y);
    void rowDragTo(int y);
    void endRowDrag();
    void rowClicked(int slot_id, bool additive);

  private:
    void layoutRows();
    void writeChainToSynth();
    void writeFoldToSynth(int slot_id);
    void notifyChanged();
    int indexOfSlot(int slot_id) const;
    int freeInstanceForType(int type) const;
    bool rowAreaContains(int y) const;
    int indexFromY(int y) const;
    Rectangle<int> bypassBounds() const;
    Rectangle<int> mixBarBounds() const;
    float mixValueForX(int x) const;

    std::vector<Listener*> listeners_;
    std::vector<int> chain_;
    std::set<int> selected_;
    std::set<int> folded_;
    std::vector<std::unique_ptr<RackRow>> rows_;
    std::unique_ptr<Viewport> viewport_;
    std::unique_ptr<Component> row_holder_;
    std::unique_ptr<EffectBrowser> browser_;

    bool bypass_;
    float global_mix_;
    bool dragging_mix_;
    int drag_slot_;
    int drag_from_index_;
    int drag_mouse_down_y_;
    int drag_start_y_;
    int hover_index_;
    int drop_index_;
    bool updating_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DragDropEffectOrder)
};
