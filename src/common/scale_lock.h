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

#include <algorithm>

namespace vital {
  namespace scale_lock {
    // Each mask is the set of semitones above the root that belong to the
    // scale, bit 0 being the root. Order matches strings::kScaleNames.
    constexpr int kNumScales = 11;
    constexpr int kScaleMasks[kNumScales] = {
      0xFFF,  // Chromatic
      0xAB5,  // Major             0 2 4 5 7 9 11
      0x5AD,  // Natural Minor     0 2 3 5 7 8 10
      0x9AD,  // Harmonic Minor    0 2 3 5 7 8 11
      0x6AD,  // Dorian            0 2 3 5 7 9 10
      0x5AB,  // Phrygian          0 1 3 5 7 8 10
      0xAD5,  // Lydian            0 2 4 6 7 9 11
      0x6B5,  // Mixolydian        0 2 4 5 7 9 10
      0x295,  // Major Pentatonic  0 2 4 7 9
      0x4A9,  // Minor Pentatonic  0 3 5 7 10
      0x4E9,  // Blues             0 3 5 6 7 10
    };

    inline int clampScale(int type) {
      return std::max(0, std::min(kNumScales - 1, type));
    }

    inline int getMask(int type) {
      return kScaleMasks[clampScale(type)];
    }

    inline bool inScale(int semitone, int type) {
      int wrapped = ((semitone % 12) + 12) % 12;
      return (getMask(type) & (1 << wrapped)) != 0;
    }

    // A note outside the scale snaps to the nearest degree below it, and only
    // if there is none within six semitones does it snap up. The downward
    // tie-break keeps C# on C in C major instead of lifting it to D.
    inline int quantize(int note, int root, int type) {
      root = std::max(0, std::min(11, root));
      int mask = getMask(type);
      int semitone = ((note - root) % 12 + 12) % 12;
      if (mask & (1 << semitone))
        return note;

      for (int down = 1; down <= 6; ++down) {
        int candidate = (semitone - down + 12) % 12;
        if (mask & (1 << candidate))
          return note - down;
      }
      for (int up = 1; up <= 6; ++up) {
        int candidate = (semitone + up) % 12;
        if (mask & (1 << candidate))
          return note + up;
      }
      return note;
    }
  } // namespace scale_lock
} // namespace vital
