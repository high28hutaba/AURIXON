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

#include "macro_knob_section.h"

#include "fonts.h"
#include "modulation_button.h"
#include "synth_slider.h"
#include "synth_gui_interface.h"

class MacroLabel : public OpenGlImageComponent {
  public:
    MacroLabel(String name, String text) : OpenGlImageComponent(name), text_(std::move(text)), text_size_(1.0f) {
      setInterceptsMouseClicks(false, false);
    }

    void setText(String text) { text_ = text; redrawImage(true); }
    void setTextSize(float size) { text_size_ = size; redrawImage(true); }
    String getText() { return text_; }

    void paint(Graphics& g) override {
      g.setColour(findColour(Skin::kBodyText, true));
      g.setFont(Fonts::instance()->proportional_regular().withPointHeight(text_size_));
      // The name is drawn under the knob on a row a few pixels shorter than
      // Vital's, so it shrinks to fit instead of being clipped to "MA..".
      g.drawFittedText(text_, 0, 0, getWidth(), getHeight(), Justification::centred, 1, 0.85f);
    }

  private:
    String text_;
    float text_size_;
};

// The macro handle exists to take modulation drops, not to be looked at. Vital
// draws nothing where it sits, so neither does this: it keeps the hit area and
// the drop target but paints no cell of its own. When a source hovers, though,
// the whole plate lights up instead of an arrow glyph stretched over it.
class MacroModulationButton : public ModulationButton {
  public:
    explicit MacroModulationButton(String name) : ModulationButton(std::move(name)) {
      // ModulationButton points its cached image at drag_drop_area_ so the arrow
      // glyph stays inside the inset hit rect. This button has no glyph: it
      // floods the whole plate white and tints that in render(), so the image
      // has to cover the button instead of the inset rectangle. Without this the
      // hover highlight was a 33 px block floating inside a 59 px plate.
      setComponent(this);
    }

    void paint(Graphics& g) override { }
    void paintBackground(Graphics& g) override { }

    void paintToImage(Graphics& g) override {
      float rounding = 4.0f;
      SynthSection* parent = findParentComponentOfClass<SynthSection>();
      if (parent)
        rounding = jmax(4.0f, parent->findValue(Skin::kBodyRounding));

      g.setColour(Colours::white);
      g.fillRoundedRectangle(getLocalBounds().toFloat(), rounding);
    }
};

namespace {
  // The row is one rounded card holding both the knob and its caption. The
  // stock rounding is 2 px on this skin, which reads as a square tile, so the
  // card keeps a visible corner regardless of what the theme asks for.
  constexpr float kMacroCardMinRounding = 4.0f;

  // The row splits into two plates across its width: the left carries the knob
  // and its caption, a thin gutter shows the panel behind, and the right is the
  // modulation drop target. Ratios are measured off the reference layout, where
  // the plates sit at 89 / 7 / 62 of a 158 px column.
  constexpr float kMacroLeftPlateRatio = 0.5633f;
  constexpr float kMacroPlateSplitRatio = 0.6076f;

  // Drag affordance in the bottom-right corner: the diagonal that marks a row
  // as a modulation source. The reference build puts it at the bottom-right of
  // the macro card, just under the knob; the row here splits into two plates, so
  // the corner that reads as "the row's corner" is the bottom-right of the drop
  // plate, where it never crosses the arc.
  constexpr float kMacroGripLengthRatio = 0.20f;
  constexpr float kMacroGripThickness = 5.0f;
  constexpr float kMacroGripInsetRight = 6.0f;
  constexpr float kMacroGripInsetBottom = 6.0f;
  constexpr float kMacroGripAlpha = 0.26f;
  constexpr float kDiagonal = 0.70710678119f;

  int macroLeftPlate(SynthSection* section) {
    return static_cast<int>(std::round(section->getWidth() * kMacroLeftPlateRatio));
  }

  int macroPlateEnd(SynthSection* section) {
    return static_cast<int>(std::round(section->getWidth() * kMacroPlateSplitRatio));
  }

  void layoutMacroControls(SynthSection& section, SynthSlider& knob, MacroLabel& label) {
    const int inset = std::round(section.getHeight() * 0.08f);
    const float label_height = section.findValue(Skin::kLabelHeight);
    Rectangle<int> content(0, 0, macroLeftPlate(&section), section.getHeight());
    content.reduce(inset, inset);
    label.setBounds(content.removeFromBottom(std::round(label_height) + 4));
    label.setTextSize(label_height * 0.9f);
    content.removeFromBottom(inset / 2);

    // Centre the rotary in its own area and leave room for the arc's halo.
    knob.overrideValue(Skin::kKnobOffset, 0.0f);
    const float full_diameter = std::max({
      1.0f,
      knob.findValue(Skin::kKnobArcSize) + knob.findValue(Skin::kKnobArcThickness),
      knob.findValue(Skin::kKnobBodySize),
      knob.findValue(Skin::kKnobModMeterArcSize)
    });
    const float diameter = 0.82f * std::min(content.getWidth(), content.getHeight());
    knob.setKnobSizeScale(jlimit(0.0f, 1.0f, diameter / full_diameter));
    knob.setBounds(content);
    knob.redoImage();
  }

  float macroCardRounding(SynthSection* section) {
    return jmax(kMacroCardMinRounding, section->findValue(Skin::kBodyRounding));
  }

  // A skin can point the modulation button colour at the panel colour itself,
  // which leaves the drop plate invisible. The reference layout puts the drop
  // surface under the knob plate, so derive it from the card colour instead: a
  // step darker keeps the hierarchy (panel < drop < card) whatever the skin is.
  Colour macroDropColour(SynthSection* section) {
    Colour colour = section->findColour(Skin::kModulationButtonUnselected, true);
    Colour background = section->findColour(Skin::kBackground, true);
    Colour body = section->findColour(Skin::kBody, true);
    if (colour.isTransparent() || colour == background || colour == body)
      colour = body.darker(0.15f);
    return colour;
  }

  void paintMacroPlateBorder(Graphics& g, SynthSection* section, Rectangle<int> plate, float rounding) {
    if (plate.isEmpty())
      return;
    g.setColour(section->findColour(Skin::kBorder, true));
    g.drawRoundedRectangle(plate.toFloat().reduced(0.5f), rounding, 1.0f);
  }

  void paintMacroGrip(Graphics& g, SynthSection* section, Rectangle<int> card) {
    float length = card.getWidth() * kMacroGripLengthRatio;
    float step = length * kDiagonal;
    float right = card.getRight() - kMacroGripInsetRight;
    float bottom = card.getBottom() - kMacroGripInsetBottom;

    Path grip;
    grip.startNewSubPath(right - step, bottom);
    grip.lineTo(right, bottom - step);

    g.setColour(section->findColour(Skin::kBodyText, true).withMultipliedAlpha(kMacroGripAlpha));
    g.strokePath(grip, PathStrokeType(kMacroGripThickness, PathStrokeType::curved,
                                      PathStrokeType::rounded));
  }
}

class SingleMacroSection : public SynthSection, public TextEditor::Listener {
  public:
    SingleMacroSection(String name, int index) : SynthSection(name), index_(index) {
      std::string number = std::to_string(index_ + 1);
      std::string control_name = "macro_control_" + number;

      macro_knob_ = std::make_unique<SynthSlider>(control_name);
      addSlider(macro_knob_.get());
      macro_knob_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
      macro_knob_->setPopupPlacement(BubbleComponent::right);

      macro_source_ = std::make_unique<MacroModulationButton>(control_name);
      addModulationButton(macro_source_.get());
      macro_source_->overrideText("");

      macro_label_ = std::make_unique<MacroLabel>("Macro Label " + number, "MACRO " + number);
      addOpenGlComponent(macro_label_.get());

      setSkinOverride(Skin::kMacro);

#if !defined(NO_TEXT_ENTRY)
      macro_label_editor_ = std::make_unique<OpenGlTextEditor>("Search");
      macro_label_editor_->addListener(this);
      macro_label_editor_->setSelectAllWhenFocused(true);
      macro_label_editor_->setMultiLine(false, false);
      macro_label_editor_->setJustification(Justification::centred);
      addChildComponent(macro_label_editor_.get());
      addOpenGlComponent(macro_label_editor_->getImageComponent());
#endif
    }

    void resized() override {
      layoutMacroControls(*this, *macro_knob_, *macro_label_);
      int plate_end = macroPlateEnd(this);
      macro_source_->setBounds(plate_end, 0, getWidth() - plate_end, getHeight());
      macro_source_->setFontSize(0);
    }

    void setMacroValue(double value) {
      macro_knob_->setValue(value, juce::sendNotificationSync);
    }

    void paintBackground(Graphics& g) override {
      // The row reads as two surfaces. The left plate holds the knob and its
      // caption; the right is the modulation drop target; the gutter between
      // them shows the panel, so the column no longer reads as one long card.
      int left_plate = macroLeftPlate(this);
      int plate_end = macroPlateEnd(this);

      g.setColour(findColour(Skin::kBackground, true));
      g.fillRect(getLocalBounds());

      float rounding = macroCardRounding(this);
      Rectangle<int> left_card(0, 0, left_plate, getHeight());
      g.setColour(findColour(Skin::kBody, true));
      g.fillRoundedRectangle(left_card.toFloat(), rounding);

      Rectangle<int> drop_card(plate_end, 0, getWidth() - plate_end, getHeight());
      if (!drop_card.isEmpty()) {
        g.setColour(macroDropColour(this));
        g.fillRoundedRectangle(drop_card.toFloat(), rounding);
      }

      setLabelFont(g);
      paintKnobShadows(g);
      paintChildrenBackgrounds(g);
      if (!drop_card.isEmpty())
        paintMacroGrip(g, this, drop_card);

      paintMacroPlateBorder(g, this, left_card, rounding);
      paintMacroPlateBorder(g, this, drop_card, rounding);
    }

    void paintBackgroundShadow(Graphics& g) override { paintTabShadow(g); }

    void mouseDoubleClick(const MouseEvent& e) override {
      startEditingLabel();
    }

    void startEditingLabel() {
      if (macro_label_editor_ == nullptr)
        return;

      if (macro_label_editor_->isVisible()) {
        saveMacroLabel();
        return;
      }

      Rectangle<int> bounds = macro_label_->getBounds();
      float text_height = findValue(Skin::kLabelHeight);
      macro_label_editor_->setFont(Fonts::instance()->proportional_regular().withPointHeight(text_height));
      macro_label_editor_->setText(macro_label_->getText());
      macro_label_editor_->setBounds(bounds.translated(0, -1));
      macro_label_editor_->setVisible(true);
      macro_label_editor_->grabKeyboardFocus();
    }

    void saveMacroLabel() {
      macro_label_editor_->setVisible(false);
      String text = macro_label_editor_->getText().trim().toUpperCase();
      if (text.isEmpty())
        return;

      macro_label_->setText(text);

      SynthGuiInterface* synth_gui_interface = findParentComponentOfClass<SynthGuiInterface>();
      if (synth_gui_interface)
        synth_gui_interface->getSynth()->setMacroName(index_, text);
    }

    void textEditorReturnKeyPressed(TextEditor& text_editor) override {
      saveMacroLabel();
    }

    void textEditorFocusLost(TextEditor& text_editor) override {
      saveMacroLabel();
    }

    void textEditorEscapeKeyPressed(TextEditor& editor) override {
      macro_label_editor_->setVisible(false);
    }

    void reset() override {
      SynthGuiInterface* synth_gui_interface = findParentComponentOfClass<SynthGuiInterface>();
      if (synth_gui_interface == nullptr)
        return;

      macro_label_->setText(synth_gui_interface->getSynth()->getMacroName(index_));
    }

  private:
    int index_;
    std::unique_ptr<SynthSlider> macro_knob_;
    std::unique_ptr<MacroModulationButton> macro_source_;
    std::unique_ptr<MacroLabel> macro_label_;
    std::unique_ptr<OpenGlTextEditor> macro_label_editor_;
};

// The ALL handle writes one value to every macro at once. It carries the
// macro_all control so it can be dropped onto a parameter (and can take an LFO
// of its own), and it has no pencil: it is a handle, not a macro you can rename.
class AllMacroSection : public SynthSection {
  public:
    AllMacroSection(String name) : SynthSection(name) {
      all_knob_ = std::make_unique<SynthSlider>("macro_all");
      addSlider(all_knob_.get());
      all_knob_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
      all_knob_->setValue(0.0, dontSendNotification);

      // Same source handle as the eight macros, so ALL can be dragged onto a
      // parameter and can take an LFO of its own.
      all_source_ = std::make_unique<MacroModulationButton>("macro_all");
      addModulationButton(all_source_.get());
      all_source_->overrideText("");

      all_label_ = std::make_unique<MacroLabel>("All Label", "ALL");
      addOpenGlComponent(all_label_.get());

      setSkinOverride(Skin::kMacro);
    }

    void setAllCallback(std::function<void(double)> callback) { on_all_changed_ = std::move(callback); }

    void resized() override {
      layoutMacroControls(*this, *all_knob_, *all_label_);
      int plate_end = macroPlateEnd(this);
      all_source_->setBounds(plate_end, 0, getWidth() - plate_end, getHeight());
      all_source_->setFontSize(0);
    }

    void paintBackground(Graphics& g) override {
      // Same two plates as the eight macros, minus the drag grip: ALL is a
      // handle on the whole column, not a modulation source you can drop.
      int left_plate = macroLeftPlate(this);
      int plate_end = macroPlateEnd(this);

      g.setColour(findColour(Skin::kBackground, true));
      g.fillRect(getLocalBounds());

      float rounding = macroCardRounding(this);
      Rectangle<int> left_card(0, 0, left_plate, getHeight());
      g.setColour(findColour(Skin::kBody, true));
      g.fillRoundedRectangle(left_card.toFloat(), rounding);

      Rectangle<int> drop_card(plate_end, 0, getWidth() - plate_end, getHeight());
      if (!drop_card.isEmpty()) {
        g.setColour(macroDropColour(this));
        g.fillRoundedRectangle(drop_card.toFloat(), rounding);
      }

      setLabelFont(g);
      paintKnobShadows(g);
      paintChildrenBackgrounds(g);

      paintMacroPlateBorder(g, this, left_card, rounding);
      paintMacroPlateBorder(g, this, drop_card, rounding);
    }

    void paintBackgroundShadow(Graphics& g) override { paintTabShadow(g); }

    void sliderValueChanged(Slider* changed_slider) override {
      if (changed_slider != all_knob_.get())
        return;

      // SynthSlider only informs its slider_listeners. The synth value is pushed
      // from SynthSection::sliderValueChanged, so skipping the base call left
      // macro_all frozen at its default in the engine: ALL could be dropped onto a
      // parameter and still do nothing. Push first, then fan out.
      SynthSection::sliderValueChanged(changed_slider);

      // Only a user edit broadcasts to the eight macros. Loading a preset moves
      // this slider too, and rewriting them from a stored ALL value would flatten
      // the preset the moment it opened.
      bool user_edit = changed_slider->isMouseButtonDown() || changed_slider->isMouseOverOrDragging();
      if (on_all_changed_ && user_edit)
        on_all_changed_(changed_slider->getValue());
    }

  private:
    std::unique_ptr<SynthSlider> all_knob_;
    std::unique_ptr<MacroModulationButton> all_source_;
    std::unique_ptr<MacroLabel> all_label_;
    std::function<void(double)> on_all_changed_;
};

MacroKnobSection::MacroKnobSection(String name) : SynthSection(name) {
  setWantsKeyboardFocus(true);

  all_macro_ = std::make_unique<AllMacroSection>(name + "All");
  addSubSection(all_macro_.get());
  AllMacroSection* all_section = static_cast<AllMacroSection*>(all_macro_.get());
  all_section->setAllCallback([this](double value) {
    for (int i = 0; i < vital::kNumMacros; ++i)
      macros_[i]->setMacroValue(value);
  });

  for (int i = 0; i < vital::kNumMacros; ++i) {
    macros_[i] = std::make_unique<SingleMacroSection>(name + String(i), i);
    addSubSection(macros_[i].get());
  }

  setSkinOverride(Skin::kMacro);
}

MacroKnobSection::~MacroKnobSection() { }

void MacroKnobSection::paintBackground(Graphics& g) {
  paintChildrenBackgrounds(g);
}

void MacroKnobSection::resized() {
  int padding = getPadding();
  int width = getWidth();

  // One column: the ALL handle on top, then the eight macros. Nine rows fit
  // because each row lays its knob and its modulation source out side by side.
  constexpr int rows = vital::kNumMacros + 1;
  const int content_height = jmax(0, getHeight() - (rows - 1) * padding);
  auto rowBounds = [content_height, padding, width, rows](int row) {
    const int top = row * content_height / rows;
    const int bottom = (row + 1) * content_height / rows;
    return Rectangle<int>(0, top + row * padding, width, bottom - top);
  };

  all_macro_->setBounds(rowBounds(0));
  for (int i = 0; i < vital::kNumMacros; ++i)
    macros_[i]->setBounds(rowBounds(i + 1));

  reset();
  SynthSection::resized();
}
