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

#include "note_section.h"

#include "fonts.h"
#include "scale_lock.h"
#include "synth_button.h"
#include "synth_gui_interface.h"
#include "synth_slider.h"
#include "synth_strings.h"
#include "synthesis_interface.h"
#include "tempo_selector.h"
#include "text_look_and_feel.h"
#include "text_selector.h"

class ChordSection;
namespace {
  // White key names sit below centre so the black keys above them keep their
  // own labels clear of the white ones.
  constexpr float kWhiteKeyLabelOffset = 0.14f;

  // An off section is scrimmed at 80%, which is right for a row of knobs and
  // wrong for a row that is nothing but keys: it flattened the twelve faces to
  // three values off the panel and the row read as floating captions. The note
  // rows keep a quarter of the scrim so they still read as off without erasing
  // the keyboard.
  constexpr float kNoteSectionOffOverlayAmount = 0.40f;

  bool isBlackKey(int index) {
    return index == 1 || index == 3 || index == 6 || index == 8 || index == 10;
  }

  void layoutKeyboard(std::unique_ptr<SynthButton>* keys, Rectangle<int> bounds) {
    // Piano layout: seven white keys fill the row, the five black keys sit on
    // the seams between them. Spacing all twelve evenly put C# directly above C
    // and made the keyboard read like a grid instead of a keyboard.
    //
    // The black key names the white key it follows, and the group breaks after
    // E: C# D# then F# G# A#. Counting 0,1,2,3,4 put F# on the E-F seam and
    // slid G# and A# one white key left, so the row read as five evenly spaced
    // black keys and a lit F# landed between E and F.
    static constexpr int kWhiteForSemitone[vital::kNumNotes] =
        { 0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6 };
    static constexpr int kBlackAfterWhite[vital::kNumNotes] =
        { -1, 0, -1, 1, -1, -1, 3, -1, 4, -1, 5, -1 };
    static constexpr int kWhiteCount = 7;

    float white_width = 1.0f * bounds.getWidth() / kWhiteCount;
    int white_height = bounds.getHeight();
    int black_height = (int)(white_height * 0.62f);
    float black_width = white_width * 0.62f;

    for (int i = 0; i < vital::kNumNotes; ++i) {
      if (kWhiteForSemitone[i] >= 0) {
        // A key that fills its slot edge to edge leaves the next one touching it,
        // and twelve faces of the same colour read as one slab. The two pixels
        // are the seam, filled in by paintKeySeparators().
        int x = bounds.getX() + (int)std::round(kWhiteForSemitone[i] * white_width) + 1;
        int width = (int)std::ceil(white_width) - 3;
        keys[i]->setBounds(x, bounds.getY(), width, white_height);
      }
      else {
        float center = bounds.getX() + (kBlackAfterWhite[i] + 1) * white_width;
        int width = (int)std::ceil(black_width);
        int x = (int)std::round(center - width * 0.5f);
        keys[i]->setBounds(x, bounds.getY(), width, black_height);
      }
    }
  }

  void paintKeySeparators(Graphics& g, Colour seam, const std::unique_ptr<SynthButton>* keys) {
    static constexpr bool kIsWhiteKey[vital::kNumNotes] =
        { true, false, true, false, true, true, false, true, false, true, false, true };
    static constexpr int kSeamWidth = 3;

    g.setColour(seam);
    bool first_white = true;
    for (int i = 0; i < vital::kNumNotes; ++i) {
      if (!kIsWhiteKey[i] || keys[i] == nullptr || keys[i]->getWidth() <= 0)
        continue;
      if (first_white) {
        first_white = false;
        continue;
      }
      // Two pixels of seam sit left of the key; the third is hidden under it and
      // absorbs the rounding of layoutKeyboard()'s width.
      g.fillRect(keys[i]->getX() - (kSeamWidth - 1), keys[i]->getY(),
                 kSeamWidth, keys[i]->getHeight());
    }
  }
}

ArpSection::ArpSection() : SynthSection("arp"), display_key_(-1), pulse_(0.0f) {
  on_ = std::make_unique<SynthButton>("arp_1_on");
  addButton(on_.get());
  on_->setButtonText("ARP");
  setActivator(on_.get());
  setOffOverlayAmount(kNoteSectionOffOverlayAmount);

  // Black keys are created after the white keys so their GL components render
  // above them. Created in semitone order, the white key next to a black key was
  // drawn on top of it and clipped the black key's label.
  static constexpr int kWhiteKeys[7] = { 0, 2, 4, 5, 7, 9, 11 };
  static constexpr int kBlackKeys[5] = { 1, 3, 6, 8, 10 };

  for (int i : kWhiteKeys) {
    notes_[i] = std::make_unique<SynthButton>("arp_1_note_" + std::to_string(i));
    addButton(notes_[i].get());
    notes_[i]->setButtonText(strings::kNoteNames[i]);
    notes_[i]->setWhiteKeyButton();
    notes_[i]->setTextOffsetPercent(kWhiteKeyLabelOffset);
  }

  for (int i : kBlackKeys) {
    notes_[i] = std::make_unique<SynthButton>("arp_1_note_" + std::to_string(i));
    addButton(notes_[i].get());
    notes_[i]->setButtonText(strings::kNoteNames[i]);
    notes_[i]->setBlackKeyButton();
  }

  octaves_ = std::make_unique<SynthSlider>("arp_1_octaves");
  addSlider(octaves_.get());
  octaves_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  shape_ = std::make_unique<TextSelector>("arp_1_shape");
  addSlider(shape_.get());
  shape_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  shape_->setLookAndFeel(TextLookAndFeel::instance());
  shape_->setStringLookup(strings::kArpShapeNames);
  shape_->setLongStringLookup(strings::kArpShapeNames);

  // The rate is a tempo-synced selector like the LFOs: seconds, tempo, dotted,
  // triplets or keytrack, with the division chosen from the note values.
  rate_ = std::make_unique<SynthSlider>("arp_1_rate");
  addSlider(rate_.get());
  rate_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  rate_->setLookAndFeel(TextLookAndFeel::instance());

  rate_tempo_ = std::make_unique<SynthSlider>("arp_1_tempo");
  addSlider(rate_tempo_.get());
  rate_tempo_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  rate_tempo_->setLookAndFeel(TextLookAndFeel::instance());
  rate_tempo_->setSensitivity(0.5);
  rate_tempo_->setTextEntrySizePercent(1.0f, 0.7f);

  keytrack_transpose_ = std::make_unique<SynthSlider>("arp_1_keytrack_transpose");
  addSlider(keytrack_transpose_.get());
  keytrack_transpose_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  keytrack_transpose_->setLookAndFeel(TextLookAndFeel::instance());
  keytrack_transpose_->setBipolar();

  keytrack_tune_ = std::make_unique<SynthSlider>("arp_1_keytrack_tune");
  addSlider(keytrack_tune_.get());
  keytrack_tune_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  keytrack_tune_->setLookAndFeel(TextLookAndFeel::instance());
  keytrack_tune_->setBipolar();

  rate_sync_ = std::make_unique<TempoSelector>("arp_1_sync");
  addSlider(rate_sync_.get());
  rate_sync_->setSliderStyle(Slider::LinearBar);
  rate_sync_->setFreeSlider(rate_.get());
  rate_sync_->setTempoSlider(rate_tempo_.get());
  rate_sync_->setKeytrackTransposeSlider(keytrack_transpose_.get());
  rate_sync_->setKeytrackTuneSlider(keytrack_tune_.get());

  gate_ = std::make_unique<SynthSlider>("arp_1_gate");
  addSlider(gate_.get());
  gate_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  setSkinOverride(Skin::kAllEffects);
  startTimerHz(30);
}

ArpSection::~ArpSection() { stopTimer(); }

void ArpSection::timerCallback() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  int note = -1;
  if (parent && parent->getSynth())
    note = parent->getSynth()->getArpNote();

  int key = note >= 0 ? note % vital::kNumNotes : -1;
  if (key != display_key_) {
    setPlayGlow(display_key_, 0.0f);
    display_key_ = key;
    pulse_ = 1.0f;
    setPlayGlow(display_key_, pulse_);
  }
  else if (display_key_ >= 0 && pulse_ > 0.0f) {
    pulse_ = std::max(0.0f, pulse_ - 0.06f);
    setPlayGlow(display_key_, pulse_);
  }
}

void ArpSection::setPlayGlow(int key, float amount) {
  if (key < 0 || key >= vital::kNumNotes || notes_[key] == nullptr)
    return;

  // The light rides the key's own face instead of being a quad laid over it. A
  // quad had to live above the black keys to be visible on one, and above them
  // it also covered the caption and squared off the corner the key had just been
  // rounded to. Tinting the face keeps both, and it lights a white key under the
  // black keys the same way the main keyboard does.
  notes_[key]->setPlayGlow(amount);
}

void ArpSection::paintBackground(Graphics& g) {
  SynthSection::paintBackground(g);
  paintKeySeparators(g, findColour(Skin::kBody, true).darker(0.19f), notes_);
  setLabelFont(g);

  drawTextComponentBackground(g, shape_->getBounds(), true);
  const auto rate_cell = rate_->getBounds().withRight(rate_sync_->getRight());
  drawTextComponentBackground(g, rate_cell, true);
  drawTempoDivider(g, rate_sync_.get());
  if (rate_sync_->isKeytrack()) {
    auto divider = rate_->getModulationArea().translated(rate_->getX(), rate_->getY());
    divider = divider.reduced(divider.getHeight() / 4);
    g.setColour(findColour(Skin::kLightenScreen, true));
    g.fillRect(divider.getCentreX(), divider.getY(), 1, divider.getHeight());
  }
  drawLabelForComponent(g, TRANS("OCTAVES"), octaves_.get());
  drawLabelForComponent(g, TRANS("GATE"), gate_.get());
  drawLabelForComponent(g, TRANS("SHAPE"), shape_.get(), true);
  drawLabel(g, TRANS("RATE"), rate_cell, true);
}

void ArpSection::sliderValueChanged(Slider* changed_slider) {
  if (changed_slider == rate_sync_.get())
    repaintBackground();

  SynthSection::sliderValueChanged(changed_slider);
}

void ArpSection::resized() {
  int widget_margin = findValue(Skin::kWidgetMargin);
  int knob_height = getKnobSectionHeight();
  int title_width = getTitleWidth();

  Rectangle<int> area = getLocalBounds().withTrimmedLeft(title_width).reduced(widget_margin);
  int row_height = area.getHeight();
  int on_width = 36;
  int control_width = std::max(40, area.getWidth() / 10);
  int rate_width = control_width + control_width / 2;

  on_->setBounds(area.getX(), area.getY() + widget_margin, on_width, knob_height - 2 * widget_margin);

  int keyboard_x = area.getX() + on_width + widget_margin;
  int controls_width = 3 * control_width + rate_width + 4 * widget_margin;
  int keyboard_width = area.getRight() - keyboard_x - controls_width - widget_margin;
  static constexpr int kWhiteCount = 7;
  keyboard_width = (keyboard_width / kWhiteCount) * kWhiteCount;

  Rectangle<int> keyboard_bounds(keyboard_x, area.getY(), keyboard_width, row_height);
  layoutKeyboard(notes_, keyboard_bounds);

  int control_x = keyboard_bounds.getRight() + widget_margin;
  int control_y = area.getY() + widget_margin;
  int control_height = knob_height - 2 * widget_margin;

  octaves_->setBounds(control_x, control_y, control_width, control_height);
  control_x += control_width + widget_margin;
  shape_->setBounds(control_x, control_y, control_width, control_height);
  control_x += control_width + widget_margin;

  placeTempoControls(control_x, control_y, rate_width, control_height, rate_.get(), rate_sync_.get());

  const auto rate_bounds = rate_->getBounds();
  const auto modulation_area = rate_->getModulationArea();
  rate_tempo_->setBounds(rate_bounds);
  rate_tempo_->setModulationArea(modulation_area);

  keytrack_transpose_->setBounds(rate_bounds.withWidth(rate_bounds.getWidth() / 2));
  keytrack_tune_->setBounds(rate_bounds.withLeft(keytrack_transpose_->getRight()));
  keytrack_transpose_->setModulationArea(modulation_area.withWidth(keytrack_transpose_->getWidth()));
  keytrack_tune_->setModulationArea(modulation_area.withWidth(keytrack_tune_->getWidth()));

  control_x += rate_width + widget_margin;
  gate_->setBounds(control_x, control_y, control_width, control_height);

  SynthSection::resized();
  repaintBackground();
}

void ArpSection::buttonClicked(Button* clicked_button) {
  SynthSection::buttonClicked(clicked_button);

  // ARP and CHORD both rewrite incoming notes, so running them together made the
  // arp retrigger the chord stack and the result was unusable. Turning one on
  // clears the other.
  if (clicked_button == on_.get() && on_->getToggleState()) {
    SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
    if (parent) {
      // valueChangedInternal() only writes the control; the button on the other
      // section keeps its toggle state until the GUI is told as well.
      parent->getSynth()->valueChangedInternal("chord_1_on", 0.0);
      parent->updateGuiControl("chord_1_on", 0.0);
    }

    // The button repaints from the control, but the keyboard highlight follows
    // setActive(), which only runs on a real click. Clear it here.
    SynthesisInterface* synth_interface = findParentComponentOfClass<SynthesisInterface>();
    if (synth_interface && synth_interface->getChordSection())
      synth_interface->getChordSection()->setActive(false);
  }
}

ChordSection::ChordSection() : SynthSection("chord") {
  on_ = std::make_unique<SynthButton>("chord_1_on");
  addButton(on_.get());
  on_->setButtonText("CHORD");
  setActivator(on_.get());
  setOffOverlayAmount(kNoteSectionOffOverlayAmount);

  static constexpr int kChordKeyCreateOrder[vital::kNumNotes] = { 0, 2, 4, 5, 7, 9, 11, 1, 3, 6, 8, 10 };
  for (int i : kChordKeyCreateOrder) {
    notes_[i] = std::make_unique<SynthButton>("chord_1_note_" + std::to_string(i));
    addButton(notes_[i].get());
    notes_[i]->setButtonText(strings::kNoteNames[i]);
    if (isBlackKey(i)) {
      notes_[i]->setBlackKeyButton();
    }
    else {
      notes_[i]->setWhiteKeyButton();
      notes_[i]->setTextOffsetPercent(kWhiteKeyLabelOffset);
    }
  }

  setSkinOverride(Skin::kAllEffects);
}

ChordSection::~ChordSection() = default;

void ChordSection::paintBackground(Graphics& g) {
  SynthSection::paintBackground(g);
  paintKeySeparators(g, findColour(Skin::kBody, true).darker(0.19f), notes_);
  setLabelFont(g);
}

void ChordSection::resized() {
  int widget_margin = findValue(Skin::kWidgetMargin);
  int knob_height = getKnobSectionHeight();
  int title_width = getTitleWidth();

  Rectangle<int> area = getLocalBounds().withTrimmedLeft(title_width).reduced(widget_margin);
  int row_height = area.getHeight();
  int on_width = 56;

  on_->setBounds(area.getX(), area.getY() + widget_margin, on_width, knob_height - 2 * widget_margin);

  int keyboard_x = area.getX() + on_width + widget_margin;
  int keyboard_width = area.getRight() - keyboard_x;
  static constexpr int kWhiteCount = 7;
  keyboard_width = (keyboard_width / kWhiteCount) * kWhiteCount;

  Rectangle<int> keyboard_bounds(keyboard_x, area.getY(), keyboard_width, row_height);
  layoutKeyboard(notes_, keyboard_bounds);

  SynthSection::resized();
  repaintBackground();
}

void ChordSection::buttonClicked(Button* clicked_button) {
  SynthSection::buttonClicked(clicked_button);

  // See ArpSection::buttonClicked(): the two note processors are exclusive.
  if (clicked_button == on_.get() && on_->getToggleState()) {
    SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
    if (parent) {
      // valueChangedInternal() only writes the control; the button on the other
      // section keeps its toggle state until the GUI is told as well.
      parent->getSynth()->valueChangedInternal("arp_1_on", 0.0);
      parent->updateGuiControl("arp_1_on", 0.0);
    }

    // The button repaints from the control, but the keyboard highlight follows
    // setActive(), which only runs on a real click. Clear it here.
    SynthesisInterface* synth_interface = findParentComponentOfClass<SynthesisInterface>();
    if (synth_interface && synth_interface->getArpSection())
      synth_interface->getArpSection()->setActive(false);
  }
}

ScaleSection::ScaleSection() : SynthSection("scale") {
  on_ = std::make_unique<SynthButton>("scale_1_on");
  addButton(on_.get());
  on_->setButtonText("SCALE");
  setActivator(on_.get());

  root_ = std::make_unique<TextSelector>("scale_1_root");
  addSlider(root_.get());
  root_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  root_->setLookAndFeel(TextLookAndFeel::instance());
  root_->setStringLookup(strings::kNoteNames);
  root_->setLongStringLookup(strings::kNoteNames);

  type_ = std::make_unique<TextSelector>("scale_1_type");
  addSlider(type_.get());
  type_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  type_->setLookAndFeel(TextLookAndFeel::instance());
  type_->setStringLookup(strings::kScaleNames);
  type_->setLongStringLookup(strings::kScaleNames);

  setSkinOverride(Skin::kAllEffects);
}

ScaleSection::~ScaleSection() = default;

Rectangle<int> ScaleSection::getScaleDisplayBounds() {
  int widget_margin = findValue(Skin::kWidgetMargin);
  int title_width = getTitleWidth();
  Rectangle<int> area = getLocalBounds().withTrimmedLeft(title_width).reduced(widget_margin);
  int on_width = 56;
  int root_width = jmax(64, (int)(area.getWidth() * 0.14f));
  int type_width = jmax(110, (int)(area.getWidth() * 0.24f));
  int x = area.getX() + on_width + root_width + type_width + 3 * widget_margin;
  return Rectangle<int>(x, area.getY(), jmax(1, area.getRight() - x), area.getHeight());
}

void ScaleSection::paintBackground(Graphics& g) {
  SynthSection::paintBackground(g);
  setLabelFont(g);

  Rectangle<int> display = getScaleDisplayBounds();
  int root = (int)std::round(root_->getValue());
  int type = (int)std::round(type_->getValue());
  bool enabled = on_->getToggleState();

  Colour active_colour = findColour(Skin::kWidgetPrimary1, true);
  if (!enabled)
    active_colour = active_colour.withMultipliedAlpha(0.35f);
  Colour inactive_colour = findColour(Skin::kBackground, true).brighter(0.07f);
  Colour text_colour = findColour(Skin::kBodyText, true);

  float cell_width = 1.0f * display.getWidth() / vital::kNumNotes;
  Font font = Fonts::instance()->proportional_light().withPointHeight(size_ratio_ * 10.0f * getPixelMultiple());

  for (int i = 0; i < vital::kNumNotes; ++i) {
    int semitone = ((i - root) % 12 + 12) % 12;
    bool in_scale = vital::scale_lock::inScale(semitone, type);
    Rectangle<int> cell(display.getX() + (int)std::round(i * cell_width), display.getY(),
                        (int)std::ceil(cell_width) - 1, display.getHeight());
    g.setColour(in_scale ? active_colour : inactive_colour);
    g.fillRoundedRectangle(cell.toFloat(), 2.0f);

    g.setColour(text_colour);
    g.setFont(font);
    g.drawText(strings::kNoteNames[i], cell, Justification::centred, false);
  }
}

void ScaleSection::resized() {
  int widget_margin = findValue(Skin::kWidgetMargin);
  int title_width = getTitleWidth();
  Rectangle<int> area = getLocalBounds().withTrimmedLeft(title_width).reduced(widget_margin);
  int on_width = 56;
  int root_width = jmax(64, (int)(area.getWidth() * 0.14f));
  int type_width = jmax(110, (int)(area.getWidth() * 0.24f));
  int height = jmax(1, area.getHeight() - 2 * widget_margin);
  int y = area.getY() + widget_margin;

  on_->setBounds(area.getX(), y, on_width, height);

  int x = area.getX() + on_width + widget_margin;
  root_->setBounds(x, y, root_width, height);
  x += root_width + widget_margin;
  type_->setBounds(x, y, type_width, height);

  SynthSection::resized();
}
