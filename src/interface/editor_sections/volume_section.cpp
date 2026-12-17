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

#include "volume_section.h"
#include "peak_meter_viewer.h"
#include "skin.h"
#include "synth_slider.h"

class VolumeSlider : public SynthSlider {
  public:
    VolumeSlider() : SynthSlider("volume") { paintToImage(true); }

    void resized() override {
      SynthSlider::resized();
      redoImage();
    }

    void paint(Graphics& g) override {
      const float marker_height = std::max(3.0f, std::round(getHeight() * 0.20f));
      const float ruler_y = getHeight() - marker_height - 3.0f;
      Colour thumb = findColour(Skin::kLinearSliderThumb, true);
      if (thumb.isTransparent())
        thumb = Colours::white;

      g.setColour(findColour(Skin::kLightenScreen, true).interpolatedWith(thumb, 0.28f));
      for (int decibels = -66; decibels <= 6; decibels += 6) {
        const float x = getPositionOfValue(getValueFromAdjusted(decibels));
        g.fillRect(std::round(x), ruler_y - 1.0f, 1.0f, 3.0f);
      }

      const float x = getPositionOfValue(getValue());
      const float base_y = ruler_y + marker_height + 2.0f;
      Path marker;
      marker.startNewSubPath(x, ruler_y + 2.0f);
      marker.lineTo(std::min(static_cast<float>(getWidth()), x + marker_height), base_y);
      marker.lineTo(std::max(0.0f, x - marker_height), base_y);
      marker.closeSubPath();
      g.setColour(thumb);
      g.fillPath(marker);
    }
};

VolumeSection::VolumeSection(String name) : SynthSection(name) {
  peak_meter_left_ = std::make_unique<PeakMeterViewer>(true);
  addOpenGlComponent(peak_meter_left_.get());
  peak_meter_right_ = std::make_unique<PeakMeterViewer>(false);
  addOpenGlComponent(peak_meter_right_.get());

  volume_ = std::make_unique<VolumeSlider>();
  addSlider(volume_.get());
  volume_->setSliderStyle(Slider::LinearBar);
  volume_->setPopupPlacement(BubbleComponent::below);
  volume_->setColour(Slider::backgroundColourId, Colours::transparentBlack);
  volume_->setColour(Slider::trackColourId, Colours::transparentBlack);
  volume_->setColour(Slider::thumbColourId, Colours::transparentBlack);
  peak_meter_left_->setInterceptsMouseClicks(false, false);
  peak_meter_right_->setInterceptsMouseClicks(false, false);
}

VolumeSection::~VolumeSection() { }

int VolumeSection::getBuffer() const {
  return volume_->getY();
}

void VolumeSection::resized() {
  const int meter_height = std::max(1, getHeight() / 9);
  const int row_gap = std::max(1, static_cast<int>(std::round(size_ratio_)));
  const int ruler_height = std::max(9, static_cast<int>(std::round(12 * size_ratio_)));
  const int group_height = std::min(getHeight(), 2 * meter_height + row_gap + ruler_height);
  volume_->setBounds(0, (getHeight() - group_height) / 2, getWidth(), group_height);

  // Use the slider's actual travel, including the look-and-feel's edge insets.
  // The two output rows and the control's dB ruler use the same track.
  const int start = std::round(volume_->getPositionOfValue(volume_->getMinimum()));
  const int end = std::round(volume_->getPositionOfValue(volume_->getMaximum()));
  const int meter_x = volume_->getX() + start;
  const int meter_width = std::max(0, end - start);
  const int meter_y = volume_->getY();
  peak_meter_left_->setBounds(meter_x, meter_y, meter_width, meter_height);
  peak_meter_right_->setBounds(meter_x, meter_y + meter_height + row_gap, meter_width, meter_height);
  SynthSection::resized();
}

void VolumeSection::paintBackground(Graphics& g) {
  paintKnobShadows(g);
  paintChildrenBackgrounds(g);
}
