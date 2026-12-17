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
#include "fonts.h"

#include <initializer_list>

// Shared chrome for the effect graphs. Every curve is drawn in OpenGL over the
// component, so the static parts (frame, grid, axis labels) are painted here by
// the owning section and baked into the background image. Nothing in this file
// touches the audio thread or allocates per frame.
//
// The sections give each graph component a plot rect that has already had the
// label gutters removed, which is why the curve never crosses a tick label.
namespace effect_graph {
  static constexpr int kDbGutter = 27;
  static constexpr int kFreqGutter = 13;
  static constexpr float kFrameRadius = 3.0f;

  // Ranges baked into the filter response shaders.
  static constexpr float kFilterMinMidi = 8.0f;
  static constexpr float kFilterMaxMidi = 137.0f;
  static constexpr float kFilterMinDb = -30.0f;
  static constexpr float kFilterMaxDb = 20.0f;

  struct AxisStyle {
    Colour line;
    Colour text;
    float font_height;
    bool labels;

    AxisStyle() : line(0x40ffffff), text(0xaaffffff), font_height(10.0f), labels(true) { }
    AxisStyle(Colour line_colour, Colour text_colour, float height, bool draw_labels)
        : line(line_colour), text(text_colour), font_height(height), labels(draw_labels) { }
  };

  inline Font axisFont(float height) {
    return Fonts::instance()->monospace().withPointHeight(height);
  }

  inline float midiForFrequency(float frequency) {
    return 69.0f + 12.0f * std::log2(frequency / 440.0f);
  }

  // Grid lines are baked into the background image, so they need to read against
  // the graph's own dark fill. The skin's lighten colour is deliberately faint;
  // this lifts it without turning the grid into a dominant element.
  inline Colour gridTone(Colour base) {
    return base.withAlpha(std::min(1.0f, base.getFloatAlpha() * 1.9f));
  }

  inline String frequencyLabel(float frequency) {
    if (frequency >= 1000.0f)
      return String(frequency / 1000.0f, 0) + "k";
    return String(roundToInt(frequency));
  }

  // The plot rect a graph component is given. Kept here so the sections and the
  // frame painter cannot disagree about the gutters.
  inline Rectangle<int> plotArea(Rectangle<int> area) {
    Rectangle<int> plot = area;
    plot.removeFromLeft(kDbGutter);
    plot.removeFromBottom(kFreqGutter);
    return plot.reduced(1);
  }

  // Graphs whose x axis is time rather than pitch have no dB scale, so they only
  // give up the bottom gutter and keep the horizontal space for the signal.
  inline Rectangle<int> plotAreaTime(Rectangle<int> area) {
    Rectangle<int> plot = area;
    plot.removeFromLeft(4);
    plot.removeFromBottom(kFreqGutter);
    return plot.reduced(1);
  }

  inline void paintFrame(Graphics& g, Rectangle<int> area, Colour background, Colour accent,
                         bool active) {
    if (area.getWidth() <= 4 || area.getHeight() <= 4)
      return;

    Rectangle<float> frame = area.toFloat().reduced(0.5f);
    g.setColour(background);
    g.fillRoundedRectangle(frame, kFrameRadius);
    g.setColour(accent.withMultipliedAlpha(active ? 0.42f : 0.16f));
    g.drawRoundedRectangle(frame, kFrameRadius, 1.0f);
  }

  inline void paintLinearGrid(Graphics& g, Rectangle<int> plot, int columns, int rows,
                              Colour colour) {
    if (plot.getWidth() <= 2 || plot.getHeight() <= 2)
      return;

    g.setColour(colour);
    for (int i = 1; i < columns; ++i) {
      int x = plot.getX() + roundToInt(plot.getWidth() * (float)i / columns);
      g.fillRect(x, plot.getY(), 1, plot.getHeight());
    }
    for (int i = 1; i < rows; ++i) {
      int y = plot.getY() + roundToInt(plot.getHeight() * (float)i / rows);
      g.fillRect(plot.getX(), y, plot.getWidth(), 1);
    }
  }

  inline void paintHorizontalLine(Graphics& g, Rectangle<int> plot, float y, Colour colour,
                                  int thickness) {
    int line_y = plot.getY() + roundToInt(y);
    if (line_y < plot.getY() || line_y >= plot.getBottom())
      return;
    g.setColour(colour);
    g.fillRect(plot.getX(), line_y, plot.getWidth(), thickness);
  }

  inline void paintVerticalLine(Graphics& g, Rectangle<int> plot, float x, Colour colour,
                                int thickness) {
    int line_x = plot.getX() + roundToInt(x);
    if (line_x < plot.getX() || line_x >= plot.getRight())
      return;
    g.setColour(colour);
    g.fillRect(line_x, plot.getY(), thickness, plot.getHeight());
  }

  // Frequency ticks over a MIDI note span. The response shaders map their x
  // coordinate straight onto a MIDI range, so the same mapping puts the label
  // exactly where the curve crosses it.
  inline void paintFrequencyAxis(Graphics& g, Rectangle<int> area, Rectangle<int> plot,
                                 float min_midi, float max_midi, const AxisStyle& style) {
    if (plot.getWidth() <= 2 || plot.getHeight() <= 2 || max_midi <= min_midi)
      return;

    static const float kLines[] = { 20.0f, 30.0f, 50.0f, 70.0f, 100.0f, 150.0f, 200.0f, 300.0f,
                                    500.0f, 700.0f, 1000.0f, 1500.0f, 2000.0f, 3000.0f,
                                    5000.0f, 7000.0f, 10000.0f, 15000.0f, 20000.0f };
    static const float kLabels[] = { 20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f,
                                     2000.0f, 5000.0f, 10000.0f, 20000.0f };
    static constexpr int kNumLines = sizeof(kLines) / sizeof(float);
    static constexpr int kNumLabels = sizeof(kLabels) / sizeof(float);

    g.setColour(gridTone(style.line));
    // A narrow graph can't carry the full tick set without turning into a
    // barcode, so it falls back to the lines that have a label on them.
    bool dense = plot.getWidth() >= 220;
    for (int i = 0; i < kNumLines; ++i) {
      if (!dense) {
        bool labelled = false;
        for (int j = 0; j < kNumLabels; ++j)
          labelled = labelled || fabsf(kLines[i] - kLabels[j]) < 0.5f;
        if (!labelled)
          continue;
      }

      float midi = midiForFrequency(kLines[i]);
      if (midi < min_midi || midi > max_midi)
        continue;

      float t = (midi - min_midi) / (max_midi - min_midi);
      int x = plot.getX() + roundToInt(t * (plot.getWidth() - 1));
      g.fillRect(x, plot.getY(), 1, plot.getHeight());
    }

    if (!style.labels || plot.getWidth() < 150)
      return;

    Font font = axisFont(std::min(style.font_height, 10.0f));
    g.setFont(font);
    g.setColour(style.text);
    int label_y = area.getBottom() - kFreqGutter + 2;
    int last_right = area.getX() - 100;
    for (int i = 0; i < kNumLabels; ++i) {
      float midi = midiForFrequency(kLabels[i]);
      if (midi < min_midi || midi > max_midi)
        continue;

      String text = frequencyLabel(kLabels[i]);
      int width = roundToInt(font.getStringWidthFloat(text)) + 2;
      float t = (midi - min_midi) / (max_midi - min_midi);
      int x = plot.getX() + roundToInt(t * (plot.getWidth() - 1));
      int left = jlimit(area.getX() + 1, std::max(area.getX() + 1, area.getRight() - width - 1),
                        x - width / 2);

      // Skip a tick rather than let two labels collide or one get cut in half.
      if (left < last_right + 4)
        continue;

      g.drawText(text, left, label_y, width, kFreqGutter - 2, Justification::centred, false);
      last_right = left + width;
    }
  }

  // Horizontal dB ticks. The zero crossing is drawn brighter and thicker so the
  // unity gain line reads before anything else.
  inline void paintDbAxis(Graphics& g, Rectangle<int> area, Rectangle<int> plot,
                          float min_db, float max_db, const AxisStyle& style) {
    float range = max_db - min_db;
    if (range <= 0.0f || plot.getHeight() <= 2)
      return;

    float step = 6.0f;
    if (range > 60.0f)
      step = 20.0f;
    else if (range > 36.0f)
      step = 12.0f;
    else if (range > 18.0f)
      step = 6.0f;
    else if (range > 9.0f)
      step = 3.0f;
    else
      step = 1.5f;

    // Keep the ticks readable whatever the graph's height: a blown-up panel gets
    // finer steps, a short one drops lines instead of stacking labels.
    for (int i = 0; i < 6 && plot.getHeight() * step / range > 62.0f && step > 0.5f; ++i)
      step *= 0.5f;
    for (int i = 0; i < 6 && plot.getHeight() * step / range < 26.0f && step < range; ++i)
      step *= 2.0f;

    // Snap to a step that lands on whole decibels. Without this a 1.5 dB step
    // printed 6, 4, 3, 2, 0 because each label was rounded independently.
    static const float kSnapSteps[] = { 0.5f, 1.0f, 2.0f, 3.0f, 5.0f, 10.0f, 20.0f, 40.0f };
    float snapped = kSnapSteps[0];
    for (float candidate : kSnapSteps) {
      if (fabsf(candidate - step) < fabsf(snapped - step))
        snapped = candidate;
    }
    step = snapped;

    float start = ceilf(min_db / step) * step;
    for (float db = start; db <= max_db + 0.001f; db += step) {
      float t = (max_db - db) / range;
      int y = plot.getY() + roundToInt(t * (plot.getHeight() - 1));
      bool zero = fabsf(db) < 0.01f;
      g.setColour(zero ? gridTone(style.line).brighter(0.55f) : gridTone(style.line));
      g.fillRect(plot.getX(), y, plot.getWidth(), zero ? 2 : 1);

      if (style.labels && plot.getHeight() >= 60) {
        Font font = axisFont(std::min(style.font_height, 10.0f));
        String label = step < 0.99f ? String(db, 1) : String(roundToInt(db));
        int width = roundToInt(font.getStringWidthFloat(label)) + 2;
        int x = std::max(area.getX() + 1, plot.getX() - width - 4);
        g.setFont(font);
        g.setColour(zero ? style.text.brighter(0.4f) : style.text);
        g.drawText(label, x, std::max(area.getY(), y - 6), width, 12,
                   Justification::centredRight, false);
      }
    }
  }

  inline void paintTimeAxis(Graphics& g, Rectangle<int> area, Rectangle<int> plot,
                            float max_seconds, std::initializer_list<float> values,
                            const String& suffix, int decimals, const AxisStyle& style) {
    if (max_seconds <= 0.0f || plot.getWidth() <= 2)
      return;

    // Labels are thinned by an even stride rather than dropped on collision, so a
    // narrow graph shows 1s / 2s / 3s / 4s instead of a lopsided 0.5 / 2 / 3 / 4.
    Font font = axisFont(std::min(style.font_height, 10.0f));
    int label_width = 0;
    for (float value : values) {
      String text = String(value, decimals) + suffix;
      // The measured width comes out short on scaled displays, so the glyph
      // count is used as a floor; otherwise the stride thinks five labels fit.
      int measured = roundToInt(font.getStringWidthFloat(text)) + 2;
      int estimated = roundToInt(text.length() * std::min(style.font_height, 10.0f) * 0.65f) + 4;
      label_width = std::max(label_width, std::max(measured, estimated));
    }

    int count = 0;
    for (float value : values)
      count += (value > 0.0f && value <= max_seconds) ? 1 : 0;

    int stride = 1;
    int available = std::max(1, plot.getWidth() - 1);
    if (count > 1 && label_width + 8 > 0) {
      // The glyphs render wider than getStringWidthFloat reports on scaled
      // displays, so the required gap is padded before the stride is chosen.
      int fitting = std::max(1, available / (label_width + 16) + 1);
      stride = std::max(1, (count - 1 + fitting - 2) / std::max(1, fitting - 1));
    }

    int drawn = 0;
    int last_right = area.getX() - 100;
    for (float value : values) {
      if (value <= 0.0f || value > max_seconds)
        continue;

      float t = value / max_seconds;
      int x = plot.getX() + roundToInt(t * (plot.getWidth() - 1));
      g.setColour(gridTone(style.line));
      g.fillRect(x, plot.getY(), 1, plot.getHeight());

      bool label = style.labels && plot.getWidth() >= 150 && (drawn % stride) == 0;
      drawn++;
      if (!label)
        continue;

      String text = String(value, decimals) + suffix;
      int width = roundToInt(font.getStringWidthFloat(text)) + 2;
      int left = jlimit(area.getX() + 1,
                        std::max(area.getX() + 1, area.getRight() - width - 1),
                        x - width / 2);
      if (left < last_right + 4)
        continue;

      g.setFont(font);
      g.setColour(style.text);
      g.drawText(text, left, area.getBottom() - kFreqGutter + 2, width, kFreqGutter - 2,
                 Justification::centred, false);
      last_right = left + width;
    }
  }

  // Small text anchored inside a graph corner, e.g. "IN" / "OUT" on the transfer
  // curve. Drawn over the plot so it stays legible next to the curve.
  inline void paintCornerLabel(Graphics& g, Rectangle<int> plot, const String& text,
                               Colour colour, bool top, bool right) {
    if (plot.getWidth() <= 2 || plot.getHeight() <= 2)
      return;

    g.setFont(axisFont(10.0f));
    g.setColour(colour);
    int width = 34;
    int x = right ? plot.getRight() - width - 3 : plot.getX() + 3;
    int y = top ? plot.getY() + 2 : plot.getBottom() - 13;
    g.drawText(text, x, y, width, 12, right ? Justification::centredRight : Justification::centredLeft,
               false);
  }
} // namespace effect_graph
