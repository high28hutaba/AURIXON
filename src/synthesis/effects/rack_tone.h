#pragma once

#include "futils.h"

namespace vital {
  inline poly_float waveDriveShape(int mode, poly_float input) {
    if (mode == 1)
      return input / (poly_float(1.0f) + poly_float::abs(input));
    if (mode == 2)
      return futils::tanh(poly_float::abs(input));
    constexpr float bias = 0.36f;
    return futils::tanh(input + bias) - futils::tanh(poly_float(bias));
  }
}
