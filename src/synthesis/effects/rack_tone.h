#pragma once

#include "rust_dsp.h"

namespace vital {
  inline float waveDriveShape(int mode, float input) {
    return aurixon_dsp_wave_drive_shape(mode, input);
  }

  constexpr int kColorCustomScale = 17;

  inline int colorPitchClasses(int root, int scale, int custom) {
    return aurixon_dsp_color_pitch_classes(root, scale, custom);
  }

  inline float colorTargetFrequency(float frequency, int mask, float fine_cents) {
    return aurixon_dsp_color_target_frequency(frequency, mask, fine_cents);
  }
}
