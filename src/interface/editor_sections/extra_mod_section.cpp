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

#include "extra_mod_section.h"

#include "line_map_editor.h"
#include "macro_knob_section.h"
#include "skin.h"
#include "fonts.h"
#include "modulation_button.h"
#include "synth_gui_interface.h"

namespace {
  const char* kModulationStrings[] = {
     "pitch_wheel",
     "mod_wheel"
  };
}

ExtraModSection::ExtraModSection(String name, SynthGuiData* synth_data) : SynthSection(name) {
  other_modulations_ = std::make_unique<ModulationTabSelector>("OTHER", 2, kModulationStrings);
  other_modulations_->getButton(0)->overrideText("PITCH");
  other_modulations_->getButton(1)->overrideText("MOD");
  // Keep each assignment tile centred over its wheel, with a separate outline.
  other_modulations_->getButton(0)->setFlatPlate();
  other_modulations_->getButton(1)->setFlatPlate();
  other_modulations_->setVertical(false);
  other_modulations_->useSquareButtons();
  other_modulations_->drawBorders(true);
  addSubSection(other_modulations_.get());
  other_modulations_->registerModulationButtons(this);

  macro_knobs_ = std::make_unique<MacroKnobSection>("MACRO");
  addSubSection(macro_knobs_.get());
}

ExtraModSection::~ExtraModSection() { }

void ExtraModSection::paintBackground(Graphics& g) {
  g.saveState();
  Rectangle<int> bounds = getLocalArea(other_modulations_.get(), other_modulations_->getLocalBounds());
  g.reduceClipRegion(bounds);
  g.setOrigin(bounds.getTopLeft());
  other_modulations_->paintBackground(g);
  g.restoreState();

  paintChildrenBackgrounds(g);
}

void ExtraModSection::paintBackgroundShadow(Graphics& g) {
  paintTabShadow(g, other_modulations_->getBounds());
  SynthSection::paintBackgroundShadow(g);
}

void ExtraModSection::resized() {
  int padding = getPadding();
  // Leave room for the caption and its modulation meters inside each square.
  const int tile_side = std::min(getWidth() / 2, static_cast<int>(std::round(getWidth() * 0.34f)));
  const int macro_height = std::max(0, getHeight() - tile_side - padding);

  macro_knobs_->setBounds(0, 0, getWidth(), macro_height);
  other_modulations_->setBounds(0, macro_height + padding, getWidth(), tile_side);
  // setBounds only triggers resized() when the size actually changes, and the
  // selector keeps its own button layout. Force it so the cells land on the
  // first paint too.
  other_modulations_->resized();

  SynthSection::resized();
  other_modulations_->setFontSize(getModFontSize());
}
