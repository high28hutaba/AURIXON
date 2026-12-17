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

#include "common.h"

#include <array>
#include <cstdint>

namespace vital {
  struct KeyboardNoteState {
    static constexpr int kNotesPerWord = 32;
    static constexpr int kNumWords = (kMidiSize + kNotesPerWord - 1) / kNotesPerWord;
    using NoteMask = std::array<std::uint32_t, kNumWords>;
    enum Layer { kPlaying, kChord, kArp, kChordInput, kNumLayers };

    std::array<NoteMask, kNumLayers> notes {};
    unsigned int scale_pitch_classes = 0;
    bool uses_transformed_notes = false;

    void addNote(Layer layer, int midi) {
      if (midi >= 0 && midi < kMidiSize)
        notes[layer][midi / kNotesPerWord] |= std::uint32_t{1} << (midi % kNotesPerWord);
    }

    bool hasNote(Layer layer, int midi) const {
      return (notes[layer][midi / kNotesPerWord] & (std::uint32_t{1} << (midi % kNotesPerWord))) != 0;
    }
  };


  class NoteHandler {
    public:
      virtual ~NoteHandler() { }
      virtual void allSoundsOff() = 0;
      virtual void allNotesOff(int sample) = 0;
      virtual void allNotesOff(int sample, int channel) = 0;
      virtual void noteOn(int note, mono_float velocity, int sample, int channel) = 0;
      virtual void noteOff(int note, mono_float lift, int sample, int channel) = 0;
  };
} // namespace vital

