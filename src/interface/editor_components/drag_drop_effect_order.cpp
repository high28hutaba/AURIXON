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

#include "drag_drop_effect_order.h"

#include "fonts.h"
#include "full_interface.h"
#include "paths.h"
#include "skin.h"
#include "synth_base.h"
#include "synth_gui_interface.h"
#include "synth_strings.h"
#include "utils.h"

#include <algorithm>


namespace {
  // One palette for the whole rack. The panels pick theirs up from the skin
  // override, so these have to agree with Skin::loadDefaultSkin.
  const Colour kRackBackground(0xff17191d);
  const Colour kRackPanel(0xff22252b);
  const Colour kRackPanelAlt(0xff2a2e35);
  const Colour kRackAccent(0xff42dcc6);
  const Colour kRackText(0xfff0f2f5);
  const Colour kRackTextDim(0xff9299a5);
  const Colour kRackBorder(0xff383e47);

  // Row geometry. One set of numbers so every row lines up: the dot sits at a
  // fixed inset, the index column is a fixed width, and the label starts at the
  // same x on every row regardless of how many digits the index has.
  constexpr int kRowInset = 10;
  constexpr int kIndicatorSize = 9;
  constexpr int kIndicatorHitWidth = 26;
  constexpr int kLabelGap = 8;
  constexpr int kIndexWidth = 18;

  String effectDisplayName(int type) {
    switch (type) {
      case vital::constants::kChorus: return "Chorus";
      case vital::constants::kCompressor: return "Compressor";
      case vital::constants::kDelay: return "Delay";
      case vital::constants::kDistortion: return "Distortion";
      case vital::constants::kEq: return "EQ";
      case vital::constants::kFilterFx: return "Filter";
      case vital::constants::kFlanger: return "Flanger";
      case vital::constants::kPhaser: return "Phaser";
      case vital::constants::kReverb: return "Reverb";
      case vital::constants::kFrequencyShift: return "Frequency Shifter";
      case vital::constants::kColor: return "Color";
      case vital::constants::kGainPan: return "Gain / Pan";
      case vital::constants::kWaveDrive: return "Wave Drive";
      case vital::constants::kLimiter: return "Limiter";
      case vital::constants::kGranular: return "Granular";
      case vital::constants::kReverseReverb: return "Reverse Reverb";
      case vital::constants::kAllpassPhase: return "Allpass Phase";
      default: return "";
    }
  }

  Path effectIcon(int type) {
    switch (type) {
      case vital::constants::kChorus: return Paths::chorus();
      case vital::constants::kCompressor: return Paths::compressor();
      case vital::constants::kDelay: return Paths::delay();
      case vital::constants::kDistortion: return Paths::distortion();
      case vital::constants::kEq: return Paths::equalizer();
      case vital::constants::kFilterFx: return Paths::effectsFilter();
      case vital::constants::kFlanger: return Paths::flanger();
      case vital::constants::kPhaser: return Paths::phaser();
      case vital::constants::kReverb: return Paths::reverb();
      case vital::constants::kLimiter: {
        Path curve;
        curve.startNewSubPath(0.0f, 1.0f);
        curve.lineTo(0.55f, 0.17f);
        curve.lineTo(1.0f, 0.17f);
        return curve;
      }
      case vital::constants::kGranular: {
        Path grains;
        for (int i = 0; i < 3; ++i) {
          const float center = 0.17f + 0.33f * i;
          grains.startNewSubPath(center - 0.16f, 0.85f);
          grains.quadraticTo(center, i == 1 ? -0.48f : 0.07f, center + 0.16f, 0.85f);
        }
        return grains;
      }
      case vital::constants::kReverseReverb: {
        Path envelope;
        envelope.startNewSubPath(0.0f, 0.83f);
        envelope.quadraticTo(0.44f, 0.77f, 0.59f, 0.12f);
        envelope.quadraticTo(0.66f, 0.81f, 1.0f, 0.83f);
        return envelope;
      }
      case vital::constants::kAllpassPhase: {
        Path phase;
        phase.startNewSubPath(0.0f, 0.78f);
        phase.cubicTo(0.19f, 0.76f, 0.30f, 0.12f, 0.46f, 0.11f);
        phase.cubicTo(0.65f, 0.10f, 0.59f, 0.82f, 1.0f, 0.81f);
        return phase;
      }
      default: return Path();
    }
  }

  // Categories are a table, not code, so adding an effect later means one line.
  struct EffectCategory {
    const char* name;
    std::vector<int> effects;
  };

  const std::vector<EffectCategory>& effectCategories() {
    using namespace vital::constants;
    static const std::vector<EffectCategory> categories = {
      { "DYNAMICS", { kCompressor, kLimiter, kGainPan } },
      { "DISTORTION", { kDistortion, kWaveDrive } },
      { "EQUALIZATION", { kEq, kFilterFx, kColor } },
      { "MODULATION", { kChorus, kFlanger, kPhaser, kFrequencyShift, kAllpassPhase } },
      { "TIME", { kDelay, kReverb, kGranular, kReverseReverb } },
    };
    return categories;
  }

  void drawChevron(Graphics& g, Rectangle<float> area, bool folded, const Colour& colour) {
    Path path;
    if (folded) {
      path.startNewSubPath(area.getX() + area.getWidth() * 0.35f, area.getY() + area.getHeight() * 0.2f);
      path.lineTo(area.getRight() - area.getWidth() * 0.3f, area.getCentreY());
      path.lineTo(area.getX() + area.getWidth() * 0.35f, area.getBottom() - area.getHeight() * 0.2f);
    }
    else {
      path.startNewSubPath(area.getX() + area.getWidth() * 0.2f, area.getY() + area.getHeight() * 0.35f);
      path.lineTo(area.getCentreX(), area.getBottom() - area.getHeight() * 0.3f);
      path.lineTo(area.getRight() - area.getWidth() * 0.2f, area.getY() + area.getHeight() * 0.35f);
    }
    g.setColour(colour);
    g.strokePath(path, PathStrokeType(1.6f, PathStrokeType::curved, PathStrokeType::rounded));
  }
}

// The add-effect browser. It is a SynthSection so the interface bakes it into the
// same OpenGL background as the rest of the rack -- a plain Component would be
// drawn underneath that layer and never appear. It stays open after an add so
// several effects can be dropped in without reopening it.
class EffectBrowser : public SynthSection, public TextEditor::Listener {
  public:
    static constexpr int kWidth = 372;
    // Tall enough for every category and effect in one look. At 452 the last
    // entries fell off the bottom edge with no scroll bar to reach them.
    static constexpr int kHeight = 566;
    static constexpr int kRowHeight = 30;
    static constexpr int kHeaderRowHeight = 24;

    EffectBrowser(std::function<void(int)> on_add, std::function<bool(int)> can_add,
                  std::function<void()> on_close, std::function<void()> on_change) :
        SynthSection("effect_browser"),
        on_add_(std::move(on_add)), can_add_(std::move(can_add)), on_close_(std::move(on_close)),
        on_change_(std::move(on_change)),
        hover_index_(-1), scroll_(0), pressed_index_(-1) {
      setWantsKeyboardFocus(true);
      setSkinOverride(Skin::kAllEffects);

      search_ = std::make_unique<TextEditor>("effect_search");
      search_->setFont(Fonts::instance()->proportional_regular().withPointHeight(13.0f));
      search_->setColour(TextEditor::backgroundColourId, kRackPanelAlt);
      search_->setColour(TextEditor::textColourId, kRackText);
      search_->setColour(TextEditor::outlineColourId, kRackBorder);
      search_->setColour(TextEditor::focusedOutlineColourId, kRackAccent);
      search_->setColour(TextEditor::highlightColourId, kRackAccent.withAlpha(0.25f));
      search_->setColour(CaretComponent::caretColourId, kRackAccent);
      search_->setTextToShowWhenEmpty("Search effects", kRackTextDim);
      search_->addListener(this);
      addAndMakeVisible(search_.get());

      rebuild();
    }

    void resized() override {
      search_->setBounds(12, 40, getWidth() - 24, 26);
      updateScrollBounds();
    }

    void paintBackground(Graphics& g) override {
      g.setColour(kRackPanel);
      g.fillRoundedRectangle(getLocalBounds().toFloat(), 8.0f);
      g.setColour(kRackBorder);
      g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 8.0f, 1.0f);

      g.setColour(kRackText);
      g.setFont(Fonts::instance()->proportional_regular().withPointHeight(13.0f));
      g.drawText("ADD EFFECT", 12, 12, getWidth() - 24, 20, Justification::centredLeft);

      paintSearchField(g);

      int row_y = kHeaderArea - scroll_;
      for (int i = 0; i < (int)items_.size(); ++i) {
        const Item& item = items_[i];
        int height = item.header ? kHeaderRowHeight : kRowHeight;
        if (row_y + height > kHeaderArea && row_y < getHeight() - 12) {
          if (item.header)
            paintHeader(g, item, row_y, height);
          else
            paintRow(g, item, i, row_y, height);
        }
        row_y += height;
      }

      if (items_.empty()) {
        g.setColour(kRackTextDim);
        g.setFont(Fonts::instance()->proportional_light().withPointHeight(12.0f));
        g.drawText("No effect matches that search", 12, kHeaderArea, getWidth() - 24, 60,
                   Justification::centred);
      }
    }

    void mouseMove(const MouseEvent& e) override {
      int index = itemAt(e.getPosition());
      if (index != hover_index_) {
        hover_index_ = index;
        refresh();
      }
    }

    void mouseExit(const MouseEvent& e) override {
      hover_index_ = -1;
      refresh();
    }

    void mouseDown(const MouseEvent& e) override {
      pressed_index_ = itemAt(e.getPosition());
      // Clicking a row pulls focus off the search field. Without focus here the
      // browser never receives Escape, so take it back on every click.
      grabKeyboardFocus();
    }

    void mouseUp(const MouseEvent& e) override {
      int index = itemAt(e.getPosition());
      if (index >= 0 && index == pressed_index_ && !items_[index].header && on_add_) {
        if (!can_add_ || can_add_(items_[index].type))
          on_add_(items_[index].type);
      }
      pressed_index_ = -1;
    }

    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel) override {
      if (content_height_ <= getHeight() - kHeaderArea - 12)
        return;

      scroll_ = vital::utils::iclamp(scroll_ - (int)std::round(wheel.deltaY * 40.0f), 0, maxScroll());
      refresh();
    }

    bool keyPressed(const KeyPress& key) override {
      if (key == KeyPress::escapeKey) {
        if (on_close_)
          on_close_();
        return true;
      }
      return false;
    }

    void textEditorTextChanged(TextEditor& editor) override { rebuild(); }
    void textEditorReturnKeyPressed(TextEditor& editor) override { }
    void textEditorEscapeKeyPressed(TextEditor& editor) override {
      if (on_close_)
        on_close_();
    }

    void focusSearch() { search_->grabKeyboardFocus(); }

  private:
    static constexpr int kHeaderArea = 76;

    struct Item {
      int type;
      bool header;
      std::string label;
    };

    void paintHeader(Graphics& g, const Item& item, int y, int height) {
      g.setColour(kRackTextDim);
      g.setFont(Fonts::instance()->proportional_regular().withPointHeight(9.5f));
      g.drawText(String(item.label).toUpperCase(), 14, y, getWidth() - 28, height,
                 Justification::bottomLeft);
    }

    void paintRow(Graphics& g, const Item& item, int index, int y, int height) {
      Rectangle<int> bounds(10, y + 1, getWidth() - 20, height - 2);
      bool hover = index == hover_index_;
      bool available = !can_add_ || can_add_(item.type);
      Colour accent = Skin::effectAccentColor(item.type);

      g.setColour(hover && available ? kRackPanelAlt.brighter(0.08f) : kRackPanelAlt);
      g.fillRoundedRectangle(bounds.toFloat(), 5.0f);
      if (hover && available) {
        g.setColour(accent.withAlpha(0.5f));
        g.drawRoundedRectangle(bounds.toFloat().reduced(0.5f), 5.0f, 1.0f);
      }

      Path icon = effectIcon(item.type);
      Rectangle<float> icon_bounds(bounds.getX() + 10.0f, bounds.getCentreY() - 7.0f, 14.0f, 14.0f);
      g.setColour(available ? (hover ? accent : kRackTextDim) : kRackTextDim.withAlpha(0.35f));
      g.fillPath(icon, icon.getTransformToScaleToFit(icon_bounds, true));

      g.setColour(available ? (hover ? accent : kRackText) : kRackTextDim.withAlpha(0.5f));
      g.setFont(Fonts::instance()->proportional_regular().withPointHeight(12.5f));
      g.drawText(item.label, bounds.getX() + 34, bounds.getY(), bounds.getWidth() - 44,
                 bounds.getHeight(), Justification::centredLeft);

      // Every slot of that type is already in the chain. The pool is fixed so the
      // parameter table can stay static; say so instead of silently doing nothing.
      if (!available) {
        g.setColour(kRackTextDim.withAlpha(0.55f));
        g.setFont(Fonts::instance()->proportional_regular().withPointHeight(9.0f));
        g.drawText("ALL IN USE", bounds.getRight() - 78, bounds.getY(), 68, bounds.getHeight(),
                   Justification::centredRight);
      }
    }

    void rebuild() {
      String query = search_ ? search_->getText().trim().toLowerCase() : String();
      items_.clear();

      for (const EffectCategory& category : effectCategories()) {
        std::vector<int> matches;
        for (int type : category.effects) {
          String name = effectDisplayName(type);
          if (query.isNotEmpty() && !name.toLowerCase().contains(query) &&
              !String(category.name).toLowerCase().contains(query)) {
            continue;
          }
          matches.push_back(type);
        }
        if (matches.empty())
          continue;

        items_.push_back({ 0, true, category.name });
        for (int type : matches)
          items_.push_back({ type, false, effectDisplayName(type).toStdString() });
      }

      updateScrollBounds();
      refresh();
    }

    // Nothing here is painted by JUCE: the whole interface is baked into images,
    // so a visual change has to reach the interface, not this component.
    void refresh() {
      if (on_change_)
        on_change_();
      else
        repaint();
    }

    void paintSearchField(Graphics& g) {
      Rectangle<int> field(12, 40, getWidth() - 24, 26);
      g.setColour(kRackPanelAlt);
      g.fillRoundedRectangle(field.toFloat(), 4.0f);
      bool focused = search_ && search_->hasKeyboardFocus(true);
      g.setColour(focused ? kRackAccent : kRackBorder);
      g.drawRoundedRectangle(field.toFloat().reduced(0.5f), 4.0f, 1.0f);

      g.setFont(Fonts::instance()->proportional_regular().withPointHeight(13.0f));
      String query = search_ ? search_->getText() : String();
      if (query.isEmpty()) {
        g.setColour(kRackTextDim);
        g.drawText("Search effects", field.reduced(8, 0), Justification::centredLeft, false);
      }
      else {
        g.setColour(kRackText);
        g.drawText(query, field.reduced(8, 0), Justification::centredLeft, false);
      }
    }

    void updateScrollBounds() {
      content_height_ = 0;
      for (const Item& item : items_)
        content_height_ += item.header ? kHeaderRowHeight : kRowHeight;
      scroll_ = vital::utils::iclamp(scroll_, 0, maxScroll());
    }

    int maxScroll() const {
      return std::max(0, content_height_ - (getHeight() - kHeaderArea - 12));
    }

    int itemAt(Point<int> position) const {
      if (position.y < kHeaderArea || position.x < 10 || position.x > getWidth() - 10)
        return -1;

      int row_y = kHeaderArea - scroll_;
      for (int i = 0; i < (int)items_.size(); ++i) {
        int height = items_[i].header ? kHeaderRowHeight : kRowHeight;
        if (position.y >= row_y && position.y < row_y + height)
          return i;
        row_y += height;
      }
      return -1;
    }

    std::function<void(int)> on_add_;
    std::function<bool(int)> can_add_;
    std::function<void()> on_close_;
    std::function<void()> on_change_;
    std::unique_ptr<TextEditor> search_;
    std::vector<Item> items_;
    int hover_index_;
    int scroll_;
    int pressed_index_;
    int content_height_ = 0;
};

RackRow::RackRow(DragDropEffectOrder* owner, int slot_id) : owner_(owner), slot_id_(slot_id),
    row_height_(DragDropEffectOrder::kRowHeight), hover_button_(kNoButton), hover_(false),
    dragging_(false), pressed_(false), pressed_button_(kNoButton) {
  setInterceptsMouseClicks(true, false);
}

Rectangle<int> RackRow::buttonBounds(ButtonHit button) const {
  int size = std::min(18, row_height_ - 12);
  int right = getWidth() - 6;
  int y = (getHeight() - size) / 2;
  switch (button) {
    case kDeleteButton: return Rectangle<int>(right - size, y, size, size);
    case kDuplicateButton: return Rectangle<int>(right - 2 * size - 2, y, size, size);
    case kFoldButton: return Rectangle<int>(right - 3 * size - 4, y, size, size);
    // The dot is drawn at nine pixels but the hit area stays wide enough to be
    // comfortable; a nine pixel click target is not a control.
    case kPowerButton: return Rectangle<int>(0, 0, kIndicatorHitWidth, getHeight());
    default: return Rectangle<int>();
  }
}

RackRow::ButtonHit RackRow::buttonAt(int x, int y) const {
  static const ButtonHit kButtons[] = { kPowerButton, kFoldButton, kDuplicateButton, kDeleteButton };
  for (ButtonHit button : kButtons) {
    if (buttonBounds(button).contains(x, y))
      return button;
  }
  return kNoButton;
}

void RackRow::paint(Graphics& g) {

  bool on = owner_ && owner_->slotEnabled(slot_id_);
  bool folded = owner_ && owner_->slotFolded(slot_id_);
  bool selected = owner_ && owner_->slotSelected(slot_id_);
  int type = owner_ ? owner_->slotType(slot_id_) : -1;
  int instance = owner_ ? owner_->slotInstance(slot_id_) : 0;

  // The row wears the effect's own colour. A chorus row is violet, a distortion
  // row red; the dot, the selection frame, the label and the drag marker all
  // pull from the same value the panel's knobs use.
  Colour accent = Skin::effectAccentColor(type);

  const float rounding = 5.0f;
  Rectangle<float> row_bounds = getLocalBounds().toFloat();

  Colour fill = kRackPanel;
  if (dragging_)
    fill = kRackPanelAlt.brighter(0.12f);
  else if (selected)
    fill = kRackPanel.interpolatedWith(accent, 0.14f);

  g.setColour(fill);
  g.fillRoundedRectangle(row_bounds, rounding);

  g.setColour(selected ? accent.withAlpha(0.9f) : kRackBorder);
  g.drawRoundedRectangle(row_bounds.reduced(0.5f), rounding, selected ? 1.2f : 1.0f);

  // Fixed nine pixel dot, centred on the row, same size whether the effect is on,
  // off, selected or not. Selection is carried by the fill and the frame, never
  // by growing the dot.
  float centre_x = kRowInset + kIndicatorSize * 0.5f;
  float centre_y = getHeight() * 0.5f;
  Rectangle<float> dot(centre_x - kIndicatorSize * 0.5f, centre_y - kIndicatorSize * 0.5f,
                       (float)kIndicatorSize, (float)kIndicatorSize);
  g.setColour(on ? accent : kRackBorder.brighter(0.25f));
  g.fillEllipse(dot);

  int index = owner_ ? owner_->rowIndex(slot_id_) : -1;
  int text_left = kRowInset + kIndicatorSize + kLabelGap;
  if (index >= 0) {
    g.setColour(kRackTextDim.withAlpha(0.6f));
    g.setFont(Fonts::instance()->proportional_regular().withPointHeight(9.0f));
    g.drawText(String(index + 1), text_left, 0, kIndexWidth, getHeight(),
               Justification::centredLeft);
    text_left += kIndexWidth;
  }

  String label = effectDisplayName(type);
  if (instance > 0)
    label += " " + String(instance + 1);

  int text_right = buttonBounds(kFoldButton).getX() - 6;
  Colour label_colour = kRackText;
  if (!on)
    label_colour = kRackText.withAlpha(0.5f);
  if (selected)
    label_colour = accent;

  g.setColour(label_colour);
  g.setFont(Fonts::instance()->proportional_regular().withPointHeight(12.0f));
  g.drawFittedText(label, text_left, 0, std::max(1, text_right - text_left), getHeight(),
                   Justification::centredLeft, 1, 0.75f);

  float alpha = (hover_ || hover_button_ != kNoButton) ? 1.0f : 0.45f;
  drawChevron(g, buttonBounds(kFoldButton).toFloat(), folded, kRackTextDim.withAlpha(alpha));

  // While a row is being dragged it is the drop indicator: it follows the
  // pointer and the chain reorders live, so the line marks where it will land.
  if (dragging_) {
    g.setColour(accent);
    g.fillRect(0, 0, getWidth(), 2);
  }

  Rectangle<int> duplicate = buttonBounds(kDuplicateButton);
  g.setColour(kRackTextDim.withAlpha(alpha));
  g.drawRect(duplicate.getX() + 3, duplicate.getY() + 4, 7, 7, 1);
  g.drawRect(duplicate.getX() + 6, duplicate.getY() + 7, 7, 7, 1);

  Rectangle<int> remove = buttonBounds(kDeleteButton);
  g.setColour(hover_button_ == kDeleteButton ? Colour(0xffe06c6c) : kRackTextDim.withAlpha(alpha));
  g.drawLine((float)remove.getX() + 4.0f, (float)remove.getY() + 4.0f,
             (float)remove.getRight() - 4.0f, (float)remove.getBottom() - 4.0f, 1.4f);
  g.drawLine((float)remove.getRight() - 4.0f, (float)remove.getY() + 4.0f,
             (float)remove.getX() + 4.0f, (float)remove.getBottom() - 4.0f, 1.4f);
}

void RackRow::refresh() {
  if (owner_)
    owner_->refreshRack();
  else
    repaint();
}

void RackRow::mouseMove(const MouseEvent& e) {
  ButtonHit button = buttonAt(e.x, e.y);
  bool hover = true;
  if (button != hover_button_ || hover != hover_) {
    hover_button_ = button;
    hover_ = hover;
    refresh();
  }
}

void RackRow::mouseExit(const MouseEvent& e) {
  if (hover_ || hover_button_ != kNoButton) {
    hover_ = false;
    hover_button_ = kNoButton;
    refresh();
  }
}

void RackRow::mouseDown(const MouseEvent& e) {
  if (e.mods.isPopupMenu()) {
    if (owner_)
      owner_->showRowMenu(slot_id_, e.getEventRelativeTo(owner_).getPosition());
    return;
  }

  ButtonHit button = buttonAt(e.x, e.y);
  if (button != kNoButton) {
    pressed_ = true;
    pressed_button_ = button;
    return;
  }

  if (owner_) {
    owner_->rowClicked(slot_id_, e.mods.isCommandDown() || e.mods.isShiftDown());
    owner_->beginRowDrag(slot_id_, e.getEventRelativeTo(owner_).y);
    dragging_ = true;
    setAlwaysOnTop(true);
    refresh();
  }
}

void RackRow::mouseDrag(const MouseEvent& e) {
  if (dragging_ && owner_)
    owner_->rowDragTo(e.getEventRelativeTo(owner_).y);
}

void RackRow::mouseUp(const MouseEvent& e) {
  if (pressed_) {
    ButtonHit button = buttonAt(e.x, e.y);
    pressed_ = false;
    if (button == pressed_button_ && owner_) {
      switch (button) {
        case kPowerButton: owner_->toggleSlotEnabled(slot_id_); break;
        case kFoldButton: owner_->toggleSlotFolded(slot_id_); break;
        case kDuplicateButton: owner_->duplicateSlot(slot_id_); break;
        case kDeleteButton: owner_->deleteSlot(slot_id_); break;
        default: break;
      }
    }
    pressed_button_ = kNoButton;
    refresh();
  }

  if (dragging_) {
    dragging_ = false;
    setAlwaysOnTop(false);
    if (owner_)
      owner_->endRowDrag();
    refresh();
  }
}

DragDropEffectOrder::DragDropEffectOrder(String name) : SynthSection(name), bypass_(false),
    global_mix_(1.0f), dragging_mix_(false), drag_slot_(0), drag_from_index_(-1),
    drag_mouse_down_y_(0), drag_start_y_(0), hover_index_(-1), drop_index_(-1), updating_(false) {
  row_holder_ = std::make_unique<Component>();
  viewport_ = std::make_unique<Viewport>();
  viewport_->setViewedComponent(row_holder_.get(), false);
  viewport_->setScrollBarsShown(false, false, true, false);
  viewport_->setScrollOnDragEnabled(false);
  addAndMakeVisible(viewport_.get());

  for (int slot = 0; slot < vital::constants::kMaxEffectSlots; ++slot) {
    rows_.push_back(std::make_unique<RackRow>(this, slot + 1));
    rows_.back()->setVisible(false);
    row_holder_->addAndMakeVisible(rows_.back().get());
  }

  setInterceptsMouseClicks(true, true);
  setWantsKeyboardFocus(true);
  setSkinOverride(Skin::kAllEffects);
}

DragDropEffectOrder::~DragDropEffectOrder() {
  rows_.clear();
  browser_ = nullptr;
}

int DragDropEffectOrder::slotAt(int index) const {
  if (index < 0 || index >= (int)chain_.size())
    return 0;
  return chain_[index];
}

int DragDropEffectOrder::indexOfSlot(int slot_id) const {
  auto found = std::find(chain_.begin(), chain_.end(), slot_id);
  if (found == chain_.end())
    return -1;
  return (int)(found - chain_.begin());
}

int DragDropEffectOrder::slotType(int slot_id) const {
  if (slot_id <= 0 || slot_id > vital::constants::kMaxEffectSlots)
    return -1;
  return vital::constants::effectSlotType(slot_id);
}

int DragDropEffectOrder::slotInstance(int slot_id) const {
  if (slot_id <= 0 || slot_id > vital::constants::kMaxEffectSlots)
    return 0;
  return vital::constants::effectSlotInstance(slot_id);
}

bool DragDropEffectOrder::slotEnabled(int slot_id) const {
  int type = slotType(slot_id);
  if (type < 0)
    return false;

  // The engine control is the single source of truth: a panel's power button and
  // a row's power dot both write there, and the row reads it back.
  SynthGuiInterface* parent = const_cast<DragDropEffectOrder*>(this)
                                  ->findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return false;

  std::string name = vital::controlInstanceName(
      strings::kEffectOrder[type] + "_on", slotInstance(slot_id));
  vital::control_map& controls = parent->getSynth()->getControls();
  auto control = controls.find(name);
  return control != controls.end() && control->second->value() > 0.5f;
}

bool DragDropEffectOrder::slotFolded(int slot_id) const {
  return folded_.count(slot_id) > 0;
}

bool DragDropEffectOrder::slotSelected(int slot_id) const {
  return selected_.count(slot_id) > 0;
}

int DragDropEffectOrder::enabledCount() const {
  int count = 0;
  for (int slot_id : chain_) {
    if (slotEnabled(slot_id))
      count++;
  }
  return count;
}

void DragDropEffectOrder::resized() {
  int footer = kFooterHeight;
  viewport_->setBounds(0, kHeaderHeight, getWidth(), std::max(0, getHeight() - kHeaderHeight - footer));
  layoutRows();
  SynthSection::resized();
}

void DragDropEffectOrder::layoutRows() {
  int row_height = (int)std::round(kRowHeight * size_ratio_);
  int spacing = (int)std::round(kRowSpacing * size_ratio_);
  int width = std::max(0, viewport_->getWidth() - (viewport_->isVerticalScrollBarShown() ? 10 : 0));

  for (auto& row : rows_)
    row->setVisible(false);

  for (int i = 0; i < (int)chain_.size(); ++i) {
    RackRow* row = rows_[chain_[i] - 1].get();
    row->setRowHeight(row_height);
    row->setVisible(true);
    row->setBounds(0, i * (row_height + spacing), width, row_height);
  }

  int content_height = (int)chain_.size() * (row_height + spacing);
  row_holder_->setSize(viewport_->getWidth(), std::max(content_height, viewport_->getHeight()));
  refreshRack();
}

void DragDropEffectOrder::paintBackground(Graphics& g) {
  g.fillAll(kRackBackground);

  int padding = 12;
  int width = getWidth();

  g.setColour(kRackText);
  g.setFont(Fonts::instance()->proportional_regular().withPointHeight(12.0f));
  String title = "EFFECTS";
  const int header_width = std::max(0, bypassBounds().getX() - 2 * padding);
  const auto title_bounds = Rectangle<int>(padding, 8, header_width, 18);
  g.drawFittedText(title, title_bounds, Justification::centredLeft, 1);
  const int title_width = g.getCurrentFont().getStringWidth(title);
  if (header_width >= title_width + 30) {
    g.setColour(kRackAccent);
    g.drawText("(" + String(int(chain_.size())) + ")", padding + title_width + 6, 8,
               header_width - title_width - 6, 18, Justification::centredLeft);
  }

  // Chain-wide bypass and mix sit above the rows: they are part of the rack, not
  // of any single effect.
  Rectangle<int> bypass_bounds = bypassBounds();
  g.setColour(bypass_ ? kRackAccent : kRackPanelAlt);
  g.fillRoundedRectangle(bypass_bounds.toFloat(), 4.0f);
  g.setColour(bypass_ ? kRackAccent : kRackBorder);
  g.drawRoundedRectangle(bypass_bounds.toFloat().reduced(0.5f), 4.0f, 1.0f);
  g.setColour(bypass_ ? kRackBackground : kRackTextDim);
  g.setFont(Fonts::instance()->proportional_regular().withPointHeight(8.5f));
  g.drawText("BYPASS", bypass_bounds, Justification::centred);

  int mix_y = 30;
  g.setColour(kRackTextDim);
  g.setFont(Fonts::instance()->proportional_regular().withPointHeight(8.5f));
  g.drawText("MIX", padding, mix_y, 26, 14, Justification::centredLeft);

  Rectangle<int> mix_bar = mixBarBounds().withHeight(4).translated(0, 3);
  g.setColour(kRackPanelAlt);
  g.fillRoundedRectangle(mix_bar.toFloat(), 2.0f);
  int filled = (int)std::round(mix_bar.getWidth() * global_mix_);
  g.setColour(kRackAccent.withAlpha(0.75f));
  g.fillRoundedRectangle(mix_bar.toFloat().withWidth((float)filled), 2.0f);
  g.setColour(kRackText);
  g.fillEllipse((float)(mix_bar.getX() + filled) - 4.0f, (float)mix_bar.getCentreY() - 4.0f,
                8.0f, 8.0f);

  // Nothing in this window is painted through JUCE: the interface is baked into
  // background images. The rows therefore have to be drawn by the rack itself,
  // and anything that changes how a row looks asks the rack to rebake.
  Rectangle<int> view_area = viewport_->getBounds();
  if (!view_area.isEmpty()) {
    g.saveState();
    g.reduceClipRegion(view_area);
    for (auto& row : rows_) {
      if (!row->isVisible())
        continue;

      Rectangle<int> row_bounds = row->getBounds()
          .translated(viewport_->getX() - viewport_->getViewPositionX(),
                      viewport_->getY() - viewport_->getViewPositionY());
      if (!row_bounds.intersects(view_area))
        continue;

      g.saveState();
      g.setOrigin(row_bounds.getTopLeft());
      row->paint(g);
      g.restoreState();
    }
    g.restoreState();
  }

  // The panel column draws the empty state. Repeating it here would fight with
  // it, so the rack only shows its own header and footer when the chain is empty.

  // With an empty chain the panel column already shows a full width "ADD EFFECT"
  // button. Drawing the footer one as well put two of them on screen.
  if (!chain_.empty()) {
    Rectangle<int> add_bounds = addButtonBounds();
    g.setColour(kRackPanelAlt);
    g.fillRoundedRectangle(add_bounds.toFloat(), 4.0f);
    g.setColour(kRackBorder);
    g.drawRoundedRectangle(add_bounds.toFloat().reduced(0.5f), 4.0f, 1.0f);
    g.setColour(kRackAccent);
    g.setFont(Fonts::instance()->proportional_regular().withPointHeight(10.0f));
    g.drawText("+  ADD EFFECT", add_bounds, Justification::centred);
  }
}

void DragDropEffectOrder::setAllValues(vital::control_map& controls) {
  updating_ = true;
  SynthSection::setAllValues(controls);
  updating_ = false;

  chain_.clear();
  folded_.clear();
  for (int index = 0; index < vital::constants::kMaxEffectSlots; ++index) {
    std::string name = vital::constants::effectSlotControlName(index);
    auto slot = controls.find(name);
    if (slot == controls.end())
      continue;

    int slot_id = (int)std::round(slot->second->value());
    if (slot_id <= 0 || slot_id > vital::constants::kMaxEffectSlots)
      continue;
    if (indexOfSlot(slot_id) >= 0)
      continue;
    chain_.push_back(slot_id);

    auto folded = controls.find(vital::constants::effectCollapsedControlName(slot_id - 1));
    if (folded != controls.end() && folded->second->value() > 0.5f)
      folded_.insert(slot_id);
  }

  auto bypass = controls.find("effect_chain_bypass");
  if (bypass != controls.end())
    bypass_ = bypass->second->value() > 0.5f;

  auto mix = controls.find("effect_chain_mix");
  if (mix != controls.end())
    global_mix_ = mix->second->value();

  selected_.clear();
  layoutRows();
  notifyChanged();
}

void DragDropEffectOrder::refreshRack() {
  repaintBackground();
}

void DragDropEffectOrder::refreshAddMenu() {
  for (Listener* listener : listeners_)
    listener->addMenuChanged();
}

void DragDropEffectOrder::notifyChanged() {
  refreshRack();
  for (Listener* listener : listeners_)
    listener->rackChanged();
}

int DragDropEffectOrder::freeInstanceForType(int type) const {
  for (int instance = 0; instance < vital::constants::kMaxEffectInstances; ++instance) {
    int slot_id = vital::constants::effectSlotId(type, instance);
    if (indexOfSlot(slot_id) < 0)
      return instance;
  }
  return -1;
}

void DragDropEffectOrder::addEffect(int type) {

  if (type < 0 || type >= vital::constants::kNumEffects)
    return;

  int instance = freeInstanceForType(type);

  if (instance < 0)
    return;

  int slot_id = vital::constants::effectSlotId(type, instance);
  chain_.push_back(slot_id);
  selected_.clear();
  selected_.insert(slot_id);

  // A freshly added effect starts switched on; its parameters are already at
  // their defaults because the slot was never in the chain before.
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent) {
    std::string on_name = vital::controlInstanceName(
        strings::kEffectOrder[type] + "_on", instance);
    parent->getSynth()->valueChangedInternal(on_name, 1.0f);
  }

  writeChainToSynth();
  layoutRows();
  notifyChanged();
}

void DragDropEffectOrder::deleteSlot(int slot_id) {
  int index = indexOfSlot(slot_id);
  if (index < 0)
    return;

  chain_.erase(chain_.begin() + index);
  selected_.erase(slot_id);
  folded_.erase(slot_id);

  // Switching the slot off keeps its settings intact for the undo of a re-add
  // and stops it from touching the audio while it sits outside the chain.
  int type = vital::constants::effectSlotType(slot_id);
  int instance = vital::constants::effectSlotInstance(slot_id);
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent) {
    std::string on_name = vital::controlInstanceName(
        strings::kEffectOrder[type] + "_on", instance);
    parent->getSynth()->valueChangedInternal(on_name, 0.0f);
  }

  writeChainToSynth();
  layoutRows();
  notifyChanged();
}

void DragDropEffectOrder::deleteSelected() {
  if (selected_.empty())
    return;

  std::vector<int> remove(selected_.begin(), selected_.end());
  for (int slot_id : remove)
    deleteSlot(slot_id);
  selected_.clear();
  refreshRack();
}

void DragDropEffectOrder::duplicateSlot(int slot_id) {
  int index = indexOfSlot(slot_id);
  if (index < 0)
    return;

  int type = vital::constants::effectSlotType(slot_id);
  int from_instance = vital::constants::effectSlotInstance(slot_id);
  int to_instance = freeInstanceForType(type);
  if (to_instance < 0)
    return;

  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent)
    parent->getSynth()->copyEffectInstance(type, from_instance, to_instance);

  int new_slot = vital::constants::effectSlotId(type, to_instance);
  chain_.insert(chain_.begin() + index + 1, new_slot);
  selected_.clear();
  selected_.insert(new_slot);

  if (parent) {
    std::string on_name = vital::controlInstanceName(
        strings::kEffectOrder[type] + "_on", to_instance);
    parent->getSynth()->valueChangedInternal(on_name, 1.0f);
  }

  writeChainToSynth();
  layoutRows();
  notifyChanged();
}

void DragDropEffectOrder::toggleSlotEnabled(int slot_id) {
  int type = vital::constants::effectSlotType(slot_id);
  int instance = vital::constants::effectSlotInstance(slot_id);
  std::string name = vital::controlInstanceName(
      strings::kEffectOrder[type] + "_on", instance);

  bool enabled = !slotEnabled(slot_id);
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent)
    parent->getSynth()->valueChangedInternal(name, enabled ? 1.0f : 0.0f);

  notifyChanged();
}

void DragDropEffectOrder::toggleSlotFolded(int slot_id) {
  if (folded_.count(slot_id))
    folded_.erase(slot_id);
  else
    folded_.insert(slot_id);

  writeFoldToSynth(slot_id);
  notifyChanged();
}

void DragDropEffectOrder::writeFoldToSynth(int slot_id) {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent) {
    parent->getSynth()->valueChangedInternal(
        vital::constants::effectCollapsedControlName(slot_id - 1),
        folded_.count(slot_id) ? 1.0f : 0.0f);
  }
}

void DragDropEffectOrder::writeChainToSynth() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return;

  for (int index = 0; index < vital::constants::kMaxEffectSlots; ++index) {
    float value = index < (int)chain_.size() ? (float)chain_[index] : 0.0f;
    parent->getSynth()->valueChangedInternal(
        vital::constants::effectSlotControlName(index), value);
  }
}

void DragDropEffectOrder::moveSlotUp(int slot_id) {
  int index = indexOfSlot(slot_id);
  if (index <= 0)
    return;

  std::swap(chain_[index], chain_[index - 1]);
  writeChainToSynth();
  layoutRows();
  notifyChanged();
}

void DragDropEffectOrder::moveSlotDown(int slot_id) {
  int index = indexOfSlot(slot_id);
  if (index < 0 || index >= (int)chain_.size() - 1)
    return;

  std::swap(chain_[index], chain_[index + 1]);
  writeChainToSynth();
  layoutRows();
  notifyChanged();
}

void DragDropEffectOrder::selectSlot(int slot_id, bool additive) {
  if (!additive)
    selected_.clear();

  if (selected_.count(slot_id))
    selected_.erase(slot_id);
  else
    selected_.insert(slot_id);

  refreshRack();
}

void DragDropEffectOrder::rowClicked(int slot_id, bool additive) {
  selectSlot(slot_id, additive);
}

bool DragDropEffectOrder::rowAreaContains(int y) const {
  return y >= kHeaderHeight && y < getHeight() - kFooterHeight;
}

int DragDropEffectOrder::indexFromY(int y) const {
  if (chain_.empty())
    return -1;

  int local = y - kHeaderHeight + viewport_->getViewPositionY();
  int row_height = (int)std::round(kRowHeight * size_ratio_);
  int spacing = (int)std::round(kRowSpacing * size_ratio_);
  int index = local / std::max(1, row_height + spacing);
  return vital::utils::iclamp(index, 0, (int)chain_.size() - 1);
}

void DragDropEffectOrder::beginRowDrag(int slot_id, int y) {
  drag_slot_ = slot_id;
  drag_from_index_ = indexOfSlot(slot_id);
  drag_mouse_down_y_ = y;
  if (drag_from_index_ >= 0)
    drag_start_y_ = rows_[slot_id - 1]->getY();
}

void DragDropEffectOrder::rowDragTo(int y) {
  if (drag_from_index_ < 0 || drag_slot_ <= 0)
    return;

  RackRow* row = rows_[drag_slot_ - 1].get();
  int delta = y - drag_mouse_down_y_;
  int limit = std::max(0, row_holder_->getHeight() - row->getHeight());
  row->setTopLeftPosition(0, vital::utils::iclamp(drag_start_y_ + delta, 0, limit));

  int target = indexFromY(y);
  if (target < 0 || target == drag_from_index_)
    return;

  int moving = chain_[drag_from_index_];
  chain_.erase(chain_.begin() + drag_from_index_);
  chain_.insert(chain_.begin() + target, moving);
  drag_from_index_ = target;

  int row_y = row->getY();
  layoutRows();
  row->setTopLeftPosition(0, row_y);
  refreshRack();
}

void DragDropEffectOrder::endRowDrag() {
  if (drag_from_index_ < 0)
    return;

  drag_from_index_ = -1;
  drag_slot_ = 0;
  layoutRows();
  writeChainToSynth();
  notifyChanged();
}

Rectangle<int> DragDropEffectOrder::bypassBounds() const {
  return Rectangle<int>(getWidth() - 12 - 62, 6, 62, 20);
}

Rectangle<int> DragDropEffectOrder::mixBarBounds() const {
  return Rectangle<int>(12 + 30, 35, getWidth() - 2 * 12 - 30, 10);
}

Rectangle<int> DragDropEffectOrder::addButtonBounds() const {
  return Rectangle<int>(12, getHeight() - kFooterHeight + 2, getWidth() - 24, kFooterHeight - 8);
}

float DragDropEffectOrder::mixValueForX(int x) const {
  Rectangle<int> bar = mixBarBounds();
  return vital::utils::clamp((x - bar.getX()) / (float)std::max(1, bar.getWidth()), 0.0f, 1.0f);
}

void DragDropEffectOrder::mouseDown(const MouseEvent& e) {
  grabKeyboardFocus();

  // A press anywhere in the rack body dismisses the add menu. The interface
  // level listener skips this component entirely, so the rack stays the only
  // owner of that gesture and the menu cannot close on the click that opened it.
  if (browser_ && e.y < getHeight() - kFooterHeight)
    closeAddMenu();

  if (e.y < kHeaderHeight) {
    if (bypassBounds().contains(e.getPosition())) {
      setBypass(!bypass_);
      return;
    }
    if (mixBarBounds().expanded(0, 6).contains(e.getPosition())) {
      dragging_mix_ = true;
      setGlobalMix(mixValueForX(e.x));
      return;
    }
    return;
  }

  if (e.y >= getHeight() - kFooterHeight) {
    showAddMenu();
    return;
  }
}

void DragDropEffectOrder::mouseDrag(const MouseEvent& e) {
  if (dragging_mix_)
    setGlobalMix(mixValueForX(e.x));
}

void DragDropEffectOrder::mouseUp(const MouseEvent& e) {
  dragging_mix_ = false;
}

bool DragDropEffectOrder::keyPressed(const KeyPress& key) {
  // Multi-select exists so a block of the chain can go at once; Delete is the
  // gesture that makes it worth having.
  if (key == KeyPress::deleteKey || key == KeyPress::backspaceKey) {
    if (!selected_.empty()) {
      deleteSelected();
      return true;
    }
  }
  return false;
}

void DragDropEffectOrder::setBypass(bool bypass) {
  bypass_ = bypass;
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent)
    parent->getSynth()->valueChangedInternal("effect_chain_bypass", bypass ? 1.0f : 0.0f);
  // SynthSection::paint is empty by design; the visible rack is baked into the
  // parent's background image, so repaint() alone changes nothing.
  repaintBackground();
}

void DragDropEffectOrder::setGlobalMix(float mix) {
  global_mix_ = vital::utils::clamp(mix, 0.0f, 1.0f);
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent)
    parent->getSynth()->valueChangedInternal("effect_chain_mix", global_mix_);
  repaintBackground();
}

void DragDropEffectOrder::showRowMenu(int slot_id, Point<int> position) {
  if (indexOfSlot(slot_id) < 0)
    return;

  PopupItems menu;
  menu.addItem(kRowMenuReset, "Reset Parameters");
  menu.addItem(kRowMenuMoveUp, "Move Up");
  menu.addItem(kRowMenuMoveDown, "Move Down");
  menu.addItem(kRowMenuDuplicate, "Duplicate");
  menu.addItem(kRowMenuDelete, "Delete");
  if (selected_.size() > 1) {
    String label = "Delete Selected (" + String((int)selected_.size()) + ")";
    menu.addItem(kRowMenuDeleteSelected, label.toStdString());
  }

  auto* full = findParentComponentOfClass<FullInterface>();
  if (full == nullptr)
    return;
  full->showRackMenu("Effect actions", menu, [this, slot_id](int choice) {
    switch (choice) {
      case kRowMenuReset: resetSlot(slot_id); break;
      case kRowMenuMoveUp: moveSlotUp(slot_id); break;
      case kRowMenuMoveDown: moveSlotDown(slot_id); break;
      case kRowMenuDuplicate: duplicateSlot(slot_id); break;
      case kRowMenuDelete: deleteSlot(slot_id); break;
      case kRowMenuDeleteSelected: deleteSelected(); break;
      default: break;
    }
  });
}

void DragDropEffectOrder::resetSlot(int slot_id) {
  int type = slotType(slot_id);
  int instance = slotInstance(slot_id);
  if (type < 0)
    return;

  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent)
    parent->getSynth()->resetEffectInstance(type, instance);

  // The panels re-read every control on the next rackChanged.
  for (Listener* listener : listeners_)
    listener->rackControlsReset();
  notifyChanged();
}

void DragDropEffectOrder::showAddMenu() {
  auto* full = findParentComponentOfClass<FullInterface>();
  if (full == nullptr)
    return;
  PopupItems effects;
  for (const auto& category : effectCategories()) {
    for (int type : category.effects) {
      if (freeInstanceForType(type) >= 0)
        effects.addItem(type, effectDisplayName(type).toStdString());
    }
  }
  full->showRackMenu("Add effect", effects, [this](int type) { addEffect(type); });
}

void DragDropEffectOrder::paintAddMenu(Graphics& g) {
  if (browser_ == nullptr)
    return;

  // The menu paints in its own local coordinates; the caller has already put the
  // graphics origin at the browser's top left.
  g.saveState();
  browser_->paintBackground(g);
  g.restoreState();
}

void DragDropEffectOrder::raiseAddMenu() {
  if (browser_)
    browser_->toFront(false);
}

void DragDropEffectOrder::closeAddMenu() {
  if (browser_ == nullptr)
    return;

  if (Component* parent = browser_->getParentComponent())
    parent->removeChildComponent(browser_.get());
  browser_ = nullptr;
  grabKeyboardFocus();
  repaintBackground();
  // The menu layer has to be cleared on screen as well as in the bake.
  refreshAddMenu();
}

bool DragDropEffectOrder::isAddMenuOpen() const {
  return browser_ != nullptr;
}

Rectangle<int> DragDropEffectOrder::addMenuBounds() const {
  return browser_ ? browser_->getBounds() : Rectangle<int>();
}
