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
#include "synth_gui_interface.h"
#include "note_handler.h"

namespace vital { class SoundEngine; }

class MidiKeyboard : public OpenGlComponent {
  public:
    static const float kBlackKeyOffsets[];
    static const bool kWhiteKeys[];

    static constexpr int kNumWhiteKeys = 75;
    static constexpr int kNumWhiteKeysPerOctave = 7;
    static constexpr int kNumBlackKeys = vital::kMidiSize - kNumWhiteKeys;
    static constexpr int kNumBlackKeysPerOctave = vital::kNotesPerOctave - kNumWhiteKeysPerOctave;
    static constexpr float kBlackKeyHeightRatio = 0.7f;
    static constexpr float kBlackKeyWidthRatio = 0.8f;

    force_inline static bool isWhiteKey(int midi) {
      return kWhiteKeys[midi % vital::kNotesPerOctave];
    }

    MidiKeyboard(MidiKeyboardState& state, const vital::SoundEngine& engine);

    void paintBackground(Graphics& g) override;
    void parentHierarchyChanged() override;
    void resized() override;
    int getNoteAtPosition(Point<float> position);
    bool isBlackKeyHeight(Point<float> position) { return position.y / getHeight() < kBlackKeyHeightRatio; }
    float getVelocityForNote(int midi, Point<float> position);

    void init(OpenGlWrapper& open_gl) override {
      hidden_white_keys_.init(open_gl);
      black_notes_.init(open_gl);
      white_highlights_.init(open_gl);
      black_highlights_.init(open_gl);
    }
      
    void render(OpenGlWrapper& open_gl, bool animate) override;

    void destroy(OpenGlWrapper& open_gl) override {
      hidden_white_keys_.destroy(open_gl);
      black_notes_.destroy(open_gl);
      white_highlights_.destroy(open_gl);
      black_highlights_.destroy(open_gl);
    }

    void mouseDown(const MouseEvent& e) override;
    void mouseUp(const MouseEvent& e) override;
    void mouseEnter(const MouseEvent& e) override { mouseMove(e); }
    void mouseExit(const MouseEvent&) override { hover_note_ = -1; }
    void mouseDrag(const MouseEvent& e) override;

    void mouseMove(const MouseEvent& e) override {
      hover_note_ = getNoteAtPosition(e.position);
    }

    void setMidiChannel(int channel) { midi_channel_ = channel; }
    void setColors();

  private:
    static bool isVisibleInScale(int note, unsigned int pitches);
    void updateKeyVisibility();
    void updateHighlights();
    void playKey(int note, Point<float> position);
    void setWhiteKeyQuad(OpenGlMultiQuad* quads, int quad_index, int white_key_index);
    void setBlackKeyQuad(OpenGlMultiQuad* quads, int quad_index, int black_key_index);

    MidiKeyboardState& state_;
    const vital::SoundEngine& engine_;
    vital::KeyboardNoteState keyboard_notes_;

    int midi_channel_;
    int hover_note_;

    int pressed_note_ = -1;
    vital::KeyboardNoteState mouse_notes_;
    unsigned int displayed_scale_ = 0;
    bool key_layout_dirty_ = true;
    Rectangle<float> black_key_bounds_[kNumBlackKeys];
    OpenGlMultiQuad hidden_white_keys_;
    OpenGlMultiQuad black_notes_;
    OpenGlMultiQuad white_highlights_;
    OpenGlMultiQuad black_highlights_;
    OpenGlQuad hover_note_quad_;

    Colour empty_key_color_;
    Colour hover_color_;
    Colour black_key_color_;
    // 1.6.4 splits the white keys with a shade taken off the key face, not the
    // black-key colour. Using the black key here left the seams at almost the
    // same value as the gap behind the keys, so the boundaries disappeared.
    Colour white_key_separator_color_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MidiKeyboard)
};

