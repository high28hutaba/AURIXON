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

#include "midi_keyboard.h"
#include "sound_engine.h"

const float MidiKeyboard::kBlackKeyOffsets[kNumBlackKeysPerOctave] = {
  1.0f - 0.6f * kBlackKeyWidthRatio,
  2.0f - 0.4f * kBlackKeyWidthRatio,
  4.0f - 0.7f * kBlackKeyWidthRatio,
  5.0f - 0.5f * kBlackKeyWidthRatio,
  6.0f - 0.3f * kBlackKeyWidthRatio,
};

const bool MidiKeyboard::kWhiteKeys[vital::kNotesPerOctave] = {
  true, false, true, false, true, true, false, true, false, true, false, true
};

namespace {
  int getBlackKeyOctaveOffset(int black_key_index) {
    for (int i = 0; i < vital::kNotesPerOctave; ++i) {
      if (!MidiKeyboard::kWhiteKeys[i]) {
        if (black_key_index == 0)
          return i;

        black_key_index--;
      }
    }
    return -1;
  }

  int getWhiteKeyOctaveOffset(int white_key_index) {
    for (int i = 0; i < vital::kNotesPerOctave; ++i) {
      if (MidiKeyboard::kWhiteKeys[i]) {
        if (white_key_index == 0)
          return i;

        white_key_index--;
      }
    }
    return -1;
  }

  int getBlackKeyIndexFromOffset(int note_offset) {
    int black_key_index = 0;
    for (int i = 0; i < note_offset; ++i) {
      if (!MidiKeyboard::kWhiteKeys[i])
        black_key_index++;
    }
    return black_key_index;
  }

  int getWhiteKeyIndexFromOffset(int note_offset) {
    int white_key_index = 0;
    for (int i = 0; i < note_offset; ++i) {
      if (MidiKeyboard::kWhiteKeys[i])
        white_key_index++;
    }
    return white_key_index;
  }
}

MidiKeyboard::MidiKeyboard(MidiKeyboardState& state, const vital::SoundEngine& engine) :
    OpenGlComponent("keyboard"), state_(state), engine_(engine), midi_channel_(1), hover_note_(-1),
    hidden_white_keys_(kNumWhiteKeys, Shaders::kColorFragment),
    black_notes_(kNumBlackKeys, Shaders::kRoundedRectangleFragment),
    white_highlights_(kNumWhiteKeys, Shaders::kKeyboardHighlightFragment),
    black_highlights_(kNumBlackKeys, Shaders::kKeyboardHighlightFragment),
    hover_note_quad_(Shaders::kRoundedRectangleFragment) {
  hidden_white_keys_.setTargetComponent(this);
  black_notes_.setTargetComponent(this);
  for (auto* highlights : { &white_highlights_, &black_highlights_ }) {
    highlights->setTargetComponent(this);
    highlights->setColor(Colour(0xff94f4ca));
    highlights->setAltColor(Colour(0xffffb967));
    highlights->setModColor(Colour(0xff78aaff));
  }
  white_highlights_.setRounding(1.5f);
  hover_note_quad_.setTargetComponent(this);
  hover_note_quad_.setQuad(0, -2.0f, -2.0f, 0.0f, 0.0f);

  int num_children = getNumChildComponents();

  for (int i = 0; i < num_children; ++i) {
    Component* child = getChildComponent(i);
    child->setWantsKeyboardFocus(false);
  }
}

void MidiKeyboard::paintBackground(Graphics& g) {
  float width = getWidth();
  int height = getHeight();
  g.setColour(white_key_separator_color_);
  for (int i = 1; i < kNumWhiteKeys; ++i) {
    int x = i * width / kNumWhiteKeys;
    g.fillRect(x, 0, 1, height);
  }
}

void MidiKeyboard::parentHierarchyChanged() {
  setColors();
}

void MidiKeyboard::setColors() {
  if (findParentComponentOfClass<SynthGuiInterface>() == nullptr)
    return;
  
  empty_key_color_ = findColour(Skin::kBackground, true);
  hover_color_ = findColour(Skin::kWidgetAccent2, true);
  black_key_color_ = findColour(Skin::kWidgetSecondary2, true);
  // Measured off 1.6.4: the white key face is #242D36 and the seam is #1D262E,
  // a 19% cut from the face. The face is the section body, so the seam follows
  // the skin instead of being pinned to a literal.
  white_key_separator_color_ = findColour(Skin::kBody, true).darker(0.19f);
}

void MidiKeyboard::resized() {
  OpenGlComponent::resized();
  setColors();

  float width = getWidth();
  float height = getHeight();
  if (width <= 0.0f || height <= 0.0f)
    return;

  key_layout_dirty_ = true;
  float black_key_height = 2.0f * ((int)(height * kBlackKeyHeightRatio)) / height;
  float black_key_y = 1.0f - black_key_height;
  float white_key_width = 2.0f / kNumWhiteKeys;
  float black_key_width = (((int)(kBlackKeyWidthRatio * white_key_width * width / 4.0f)) * 4.0f + 2.0f) / width;
  float octave_width = kNumWhiteKeysPerOctave * white_key_width;
  
  for (int i = 0; i < kNumBlackKeys; ++i) {
    int octave = i / kNumBlackKeysPerOctave;
    int index = i % kNumBlackKeysPerOctave;

    float x = -1.0f + octave_width * octave + kBlackKeyOffsets[index] * white_key_width;
    x = ((int)((x + 1.0f) * width / 2.0f)) * 2.0f / width - 1.0f;
    black_key_bounds_[i] = { x, black_key_y, black_key_width, black_key_height + 0.5f };
  }

  float widget_rounding = findValue(Skin::kWidgetRoundedCorner);
  black_notes_.setRounding(widget_rounding);
  hover_note_quad_.setRounding(widget_rounding);
  black_highlights_.setRounding(widget_rounding);
}

bool MidiKeyboard::isVisibleInScale(int note, unsigned int pitches) {
  return note >= 0 && (pitches == 0 || (pitches & (1u << (note % vital::kNotesPerOctave))) != 0);
}

int MidiKeyboard::getNoteAtPosition(Point<float> position) {
  if (!getLocalBounds().toFloat().contains(position))
    return -1;

  engine_.readKeyboardNotes(mouse_notes_);
  float white_key_position = kNumWhiteKeys * position.x / getWidth();
  int octave = white_key_position / kNumWhiteKeysPerOctave;
  float white_key_in_octave = white_key_position - octave * kNumWhiteKeysPerOctave;

  if (isBlackKeyHeight(position)) {
    for (int i = 0; i < kNumBlackKeysPerOctave; ++i) {
      float note_offset = white_key_in_octave - kBlackKeyOffsets[i];
      int note = octave * vital::kNotesPerOctave + getBlackKeyOctaveOffset(i);
      if (note_offset >= 0.0f && note_offset <= kBlackKeyWidthRatio &&
          note < vital::kMidiSize && isVisibleInScale(note, mouse_notes_.scale_pitch_classes))
        return note;
    }
  }

  int white_key_index = std::min<int>(kNumWhiteKeysPerOctave - 1, white_key_in_octave);
  int note = octave * vital::kNotesPerOctave + getWhiteKeyOctaveOffset(white_key_index);
  return isVisibleInScale(note, mouse_notes_.scale_pitch_classes) ? note : -1;
}

void MidiKeyboard::playKey(int note, Point<float> position) {
  if (pressed_note_ == note)
    return;
  if (pressed_note_ >= 0)
    state_.noteOff(midi_channel_, pressed_note_, 0.0f);
  if (note >= 0)
    state_.noteOn(midi_channel_, note, getVelocityForNote(note, position));
  pressed_note_ = note;
}

void MidiKeyboard::mouseDown(const MouseEvent& e) {
  mouseDrag(e);
}

void MidiKeyboard::mouseDrag(const MouseEvent& e) {
  hover_note_ = getNoteAtPosition(e.position);
  playKey(hover_note_, e.position);
}

void MidiKeyboard::mouseUp(const MouseEvent& e) {
  playKey(-1, e.position);
  mouseMove(e);
}

float MidiKeyboard::getVelocityForNote(int midi, Point<float> position) {
  static constexpr float kMinVelocity = 1.0f / (vital::kMidiSize - 1);

  float velocity = position.y / getHeight();
  if (!isWhiteKey(midi))
    velocity = position.y / (kBlackKeyHeightRatio * getHeight());

  return std::max(kMinVelocity, std::min(1.0f, velocity));
}

void MidiKeyboard::render(OpenGlWrapper& open_gl, bool animate) {
  if (getWidth() <= 0 || getHeight() <= 0)
    return;

  engine_.readKeyboardNotes(keyboard_notes_);
  updateKeyVisibility();
  updateHighlights();
  hidden_white_keys_.setColor(empty_key_color_);
  hidden_white_keys_.render(open_gl, animate);

  hover_note_quad_.setColor(hover_color_);
  int hover_note = hover_note_;

  if (!isVisibleInScale(hover_note, displayed_scale_))
    hover_note = -1;
  if (hover_note >= 0) {
    int octave = hover_note / vital::kNotesPerOctave;
    int note_offset = hover_note - octave * vital::kNotesPerOctave;
    if (isWhiteKey(hover_note)) {
      int index = octave * kNumWhiteKeysPerOctave + getWhiteKeyIndexFromOffset(note_offset);
      setWhiteKeyQuad(&hover_note_quad_, 0, index);
      hover_note_quad_.render(open_gl, animate);
    }
    else {
      int index = octave * kNumBlackKeysPerOctave + getBlackKeyIndexFromOffset(note_offset);
      setBlackKeyQuad(&hover_note_quad_, 0, index);
    }
  }

  white_highlights_.render(open_gl, animate);

  black_notes_.setColor(black_key_color_);
  black_notes_.render(open_gl, animate);

  if (hover_note >= 0 && !isWhiteKey(hover_note))
    hover_note_quad_.render(open_gl, animate);

  black_highlights_.render(open_gl, animate);
}

void MidiKeyboard::updateKeyVisibility() {
  unsigned int scale = keyboard_notes_.scale_pitch_classes;
  if (!key_layout_dirty_ && scale == displayed_scale_)
    return;
  displayed_scale_ = scale;
  key_layout_dirty_ = false;

  int hidden_white = 0;
  for (int key = 0; key < kNumWhiteKeys; ++key) {
    int octave = key / kNumWhiteKeysPerOctave;
    int note = octave * vital::kNotesPerOctave + getWhiteKeyOctaveOffset(key % kNumWhiteKeysPerOctave);
    if (!isVisibleInScale(note, scale)) {
      int start = key * getWidth() / kNumWhiteKeys;
      int end = (key + 1) * getWidth() / kNumWhiteKeys;
      hidden_white_keys_.setQuad(hidden_white++, 2.0f * start / getWidth() - 1.0f, -1.0f,
                                 2.0f * (end - start) / getWidth(), 2.0f);
    }
  }
  hidden_white_keys_.setNumQuads(hidden_white);

  int visible_black = 0;
  for (int key = 0; key < kNumBlackKeys; ++key) {
    int octave = key / kNumBlackKeysPerOctave;
    int note = octave * vital::kNotesPerOctave + getBlackKeyOctaveOffset(key % kNumBlackKeysPerOctave);
    if (isVisibleInScale(note, scale)) {
      const auto& bounds = black_key_bounds_[key];
      black_notes_.setQuad(visible_black++, bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight());
    }
  }
  black_notes_.setNumQuads(visible_black);
}

void MidiKeyboard::updateHighlights() {
  using vital::KeyboardNoteState;
  int white_count = 0;
  int black_count = 0;
  int white_index = 0;
  int black_index = 0;

  for (int note = 0; note < vital::kMidiSize; ++note) {
    const bool white = isWhiteKey(note);
    const int key_index = white ? white_index++ : black_index++;
    if (!isVisibleInScale(note, displayed_scale_))
      continue;
    const bool input_key = !keyboard_notes_.uses_transformed_notes && state_.isNoteOnForChannels(0xffff, note);
    const bool playing = keyboard_notes_.hasNote(KeyboardNoteState::kPlaying, note) || input_key;
    const bool arp = keyboard_notes_.hasNote(KeyboardNoteState::kArp, note);
    const bool chord = keyboard_notes_.hasNote(KeyboardNoteState::kChord, note);
    const bool chord_input = keyboard_notes_.hasNote(KeyboardNoteState::kChordInput, note);
    if (!playing && !arp && !chord && !chord_input)
      continue;

    auto& highlights = white ? white_highlights_ : black_highlights_;
    const int index = white ? white_count++ : black_count++;
    if (white)
      setWhiteKeyQuad(&highlights, index, key_index);
    else
      setBlackKeyQuad(&highlights, index, key_index);
    highlights.setShaderValue(index, playing, 0);
    highlights.setShaderValue(index, arp, 1);
    highlights.setShaderValue(index, chord, 2);
    highlights.setShaderValue(index, static_cast<float>(chord_input), 3);
  }

  white_highlights_.setNumQuads(white_count);
  black_highlights_.setNumQuads(black_count);
}

void MidiKeyboard::setWhiteKeyQuad(OpenGlMultiQuad* quads, int quad_index, int white_key_index) {
  float full_width = getWidth();
  int start_x = white_key_index * full_width / kNumWhiteKeys + 1;
  int end_x = (white_key_index + 1) * full_width / kNumWhiteKeys;
  float x = 2.0f * start_x / full_width - 1.0f;
  float width = 2.0f * (end_x - start_x) / full_width;

  quads->setQuad(quad_index, x, -1.0f, width, 2.0f);
}

void MidiKeyboard::setBlackKeyQuad(OpenGlMultiQuad* quads, int quad_index, int black_key_index) {
  const auto& bounds = black_key_bounds_[black_key_index];
  float x = bounds.getX();
  float y = bounds.getY();
  float width = bounds.getWidth();
  float height = bounds.getHeight();
  float border = 2.0f / getWidth();
  float y_adjust = 2.0f / getHeight();

  quads->setQuad(quad_index, x + border, y + y_adjust, width - 2.0f * border, height);
}
