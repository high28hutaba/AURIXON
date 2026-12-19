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

#include "synth_button.h"

#include "default_look_and_feel.h"
#include "full_interface.h"
#include "open_gl_line_renderer.h"
#include "synth_strings.h"
#include "synth_gui_interface.h"
#include "synth_section.h"
#include "text_look_and_feel.h"

namespace {

  // Matches the transfer measured off Vital 1.6.4 with this theme: a flat skin
  // slot (no h-lift) is scaled per channel and clamped, so a dark teal accent
  // blows out to a cyan-white lamp instead of staying a mid tone.
  constexpr float kPowerOnBoost = 3.7f;

  Colour boostPowerColour(Colour colour) {
    // Slots converted from a 1.6.4 theme already carry their draw-time lift in
    // h, and that lift is what the reference paints: Acidic's oscillator lamp
    // resolves to (255,255,119) and 1.6.4 shows 120 blue on the disc. Boosting
    // that again drove every channel to 255 and the lamp read as plain white.
    // A slot that already peaked a channel has been lifted; one that has not is
    // a flat colour from a legacy skin and takes the transfer.
    if (colour.getFloatRed() >= 0.999f || colour.getFloatGreen() >= 0.999f ||
        colour.getFloatBlue() >= 0.999f)
      return colour;

    return Colour::fromFloatRGBA(jmin(1.0f, colour.getFloatRed() * kPowerOnBoost),
                                 jmin(1.0f, colour.getFloatGreen() * kPowerOnBoost),
                                 jmin(1.0f, colour.getFloatBlue() * kPowerOnBoost),
                                 colour.getFloatAlpha());
  }

} // namespace

void OpenGlShapeButtonComponent::render(OpenGlWrapper& open_gl, bool animate) {
  incrementHover();

  Colour active_color;
  Colour hover_color;
  if (!button_->isEnabled()) {
    shape_.setColor(off_normal_color_.withMultipliedAlpha(0.42f));
    shape_.render(open_gl, animate);
    return;
  }
  if (button_->getToggleState() && use_on_colors_) {
    if (down_)
      active_color = on_down_color_;
    else
      active_color = on_normal_color_;

    hover_color = on_hover_color_;
  }
  else {
    if (down_)
      active_color = off_down_color_;
    else
      active_color = off_normal_color_;

    hover_color = off_hover_color_;
  }

  if (!down_)
    active_color = active_color.interpolatedWith(hover_color, hover_amount_);

  shape_.setColor(active_color);
  shape_.render(open_gl, animate);
};

void OpenGlShapeButtonComponent::incrementHover() {
  if (hover_)
    hover_amount_ = std::min(1.0f, hover_amount_ + kHoverInc);
  else
    hover_amount_ = std::max(0.0f, hover_amount_ - kHoverInc);
}

void OpenGlButtonComponent::setColors() {
  if (button_->findParentComponentOfClass<SynthGuiInterface>() == nullptr)
    return;

  body_color_ = button_->findColour(Skin::kBody, true);
  if (style_ == kTextButton || style_ == kJustText) {
    on_color_ = button_->findColour(Skin::kIconButtonOn, true);
    on_pressed_color_ = button_->findColour(Skin::kIconButtonOnPressed, true);
    on_hover_color_ = button_->findColour(Skin::kIconButtonOnHover, true);
    // 1.6.4 splits the caption colour out of the icon palette: a boxed toggle
    // (ALWAYS GLIDE, OCTAVE SCALE, the FILTER selector, the graph chevrons)
    // sits on "Text Button Text Off", which Icon Button Off now aliases. The
    // bare "just text" readouts (LFO sync "8 - 1", transpose, mode names) stay
    // on the bright text component colour instead of dimming with them.
    if (style_ == kJustText)
      off_color_ = button_->findColour(Skin::kTextComponentText, true);
    else
      off_color_ = button_->findColour(Skin::kIconButtonOff, true);
    off_pressed_color_ = button_->findColour(Skin::kIconButtonOffPressed, true);
    off_hover_color_ = button_->findColour(Skin::kIconButtonOffHover, true);
    background_color_ = button_->findColour(Skin::kTextComponentBackground, true);
  }
  else if (style_ == kPowerButton) {
    // Vital 1.6.4 renders the lit indicator far brighter than the skin value it
    // starts from: on this theme #346273 comes out #C1FFFF. It is a per-channel
    // multiply with a clamp, not an HSB brightness lift, which would keep the
    // saturation and only raise the value. Without it every "on" dot sat at the
    // accent's own mid tone and read as if it were switched off.
    power_raw_color_ = button_->findColour(Skin::kPowerButtonOn, true);
    on_color_ = boostPowerColour(power_raw_color_);
    on_pressed_color_ = button_->findColour(Skin::kOverlayScreen, true);
    on_hover_color_ = button_->findColour(Skin::kLightenScreen, true);
    off_color_ = button_->findColour(Skin::kPowerButtonOff, true);
    off_pressed_color_ = on_pressed_color_;
    off_hover_color_ = on_hover_color_;
    background_color_ = on_color_;
    // Scissored to the owning section so the halo's falloff can spread past the
    // button's own 32px box instead of ending in a hard ring, and the viewport
    // is widened to match the 1.6x quad or glViewport clips it back.
    glow_.setScissorComponent(button_->getParentComponent());
    glow_.setViewportExpansion(0.6f);
  }
  else if (style_ == kUiButton) {
    if (primary_ui_button_) {
      on_color_ = button_->findColour(Skin::kUiActionButton, true);
      on_pressed_color_ = button_->findColour(Skin::kUiActionButtonPressed, true);
      on_hover_color_ = button_->findColour(Skin::kUiActionButtonHover, true);
    }
    else {
      on_color_ = button_->findColour(Skin::kUiButton, true);
      on_pressed_color_ = button_->findColour(Skin::kUiButtonPressed, true);
      on_hover_color_ = button_->findColour(Skin::kUiButtonHover, true);
    }
    background_color_ = button_->findColour(Skin::kUiButtonText, true);
  }
  else if (style_ == kLightenButton) {
    on_color_ = Colours::transparentWhite;
    on_pressed_color_ = button_->findColour(Skin::kOverlayScreen, true);
    on_hover_color_ = button_->findColour(Skin::kLightenScreen, true);
    off_color_ = on_color_;
    off_pressed_color_ = on_pressed_color_;
    off_hover_color_ = on_hover_color_;
    background_color_ = on_color_;
  }
  else if (style_ == kToggleBodyButton) {
    Colour accent = button_->findColour(Skin::kWidgetPrimary1, true);
    on_color_ = accent.withMultipliedBrightness(0.62f);
    on_pressed_color_ = accent.withMultipliedBrightness(0.85f);
    on_hover_color_ = accent.withMultipliedBrightness(0.78f);
    off_color_ = Colours::transparentWhite;
    off_pressed_color_ = off_color_;
    off_hover_color_ = off_color_;
    background_color_ = button_->findColour(Skin::kTextComponentBackground, true);
    text_on_color_ = button_->findColour(Skin::kTextComponentText, true);
    text_off_color_ = button_->findColour(Skin::kRotaryArcUnselected, true);
  }
  else if (style_ == kWhiteKeyButton || style_ == kBlackKeyButton) {
    // The note rows draw the same faces as the main keyboard so the two read as
    // one instrument. kBody in these sections resolves to the panel (#22252B)
    // and kWidgetSecondary1 falls back to a translucent accent, so the pair is
    // named from the skin's Keyboard section directly: White Key Color #4C4F52,
    // Black Key Color #262A2E. Deriving from kBody put the white face 24 levels
    // under the keyboard's and left the black face on the panel colour, which is
    // why the row read as tinted glass. The section's off scrim still dims them
    // when the row is switched off.
    bool black = style_ == kBlackKeyButton;
    Colour accent = button_->findColour(Skin::kWidgetPrimary1, true).withAlpha(1.0f);

    off_color_ = black ? Colour(0xff262a2e) : Colour(0xff4c4f52);

    off_pressed_color_ = off_color_.withMultipliedBrightness(black ? 1.45f : 1.28f);
    off_hover_color_ = off_color_.withMultipliedBrightness(black ? 1.30f : 1.16f);
    // The accent on this theme is #AA88FF, whose red and green sit far lower than
    // the #9CFFFF the multipliers were first set against. At 0.45 the selected
    // face landed on #372F51 once the off scrim was applied -- darker than the
    // unselected key beside it, so a chosen note read as a hole. The fractions
    // are raised until the scrimmed face clears the row body by the same margin
    // 1.6.4's #4E7E80 does on its #202932.
    on_color_ = accent.withMultipliedBrightness(black ? 0.58f : 0.72f);
    on_pressed_color_ = accent.withMultipliedBrightness(black ? 0.80f : 0.92f);
    on_hover_color_ = accent.withMultipliedBrightness(black ? 0.72f : 0.85f);
    // The arp playhead is a flash, not a selection. Landing it on the pressed
    // colour put a sounding black key at #457070 next to a selected white key at
    // #467373, so the row read as five keys on instead of one key sounding. It
    // has to out-read the on colour to mean anything.
    play_color_ = accent.withMultipliedBrightness(black ? 0.70f : 0.88f);
    // The face the playhead lights is brighter than any selection, so the key's
    // own caption colour (a pale grey) disappears into it. The sounding key
    // prints its name in the section background instead.
    play_text_color_ = button_->findColour(Skin::kBackground, true).withAlpha(1.0f);
    background_color_ = off_color_;
    text_on_color_ = button_->findColour(Skin::kTextComponentText, true);
    // Body text is #3C4449 in these rows and vanished on the key face; the
    // caption keeps the text colour at reduced alpha so an off key still reads.
    text_off_color_ = text_on_color_.withMultipliedAlpha(0.62f);
  }

  if (use_background_colour_id_)
    background_color_ = button_->findColour(background_colour_id_, true);

  if (use_text_off_colour_id_)
    text_off_color_ = button_->findColour(text_off_colour_id_, true);
}

void OpenGlButtonComponent::renderTextButton(OpenGlWrapper& open_gl, bool animate) {
  incrementHover();

  Colour active_color;
  Colour hover_color;
  if (button_->getToggleState() && show_on_colors_) {
    if (down_)
      active_color = on_pressed_color_;
    else
      active_color = on_color_;

    hover_color = on_hover_color_;
  }
  else {
    if (down_)
      active_color = off_pressed_color_;
    else
      active_color = off_color_;

    hover_color = off_hover_color_;
  }

  if (!down_)
    active_color = active_color.interpolatedWith(hover_color, hover_amount_);

  background_.setRounding(findValue(Skin::kLabelBackgroundRounding) * 0.25f);
  if (!text_.isActive()) {
    background_.setColor(active_color);
    background_.render(open_gl, animate);
    return;
  }

  if (style_ != kJustText) {
    background_.setColor(background_color_);
    background_.render(open_gl, animate);
  }
  text_.setColor(active_color);
  text_.render(open_gl, animate);
}

void OpenGlButtonComponent::renderPowerButton(OpenGlWrapper& open_gl, bool animate) {
  // Quad coordinates run -1..1 across the component, so 0.48 draws a 16px disc
  // in the 33px power button, which is what 1.6.4 shows. 1.0.6 sat at 0.45 and
  // gave a 15px dot that read as a mark rather than an indicator lamp.
  static constexpr float kPowerRadius = 0.48f;
  static constexpr float kPowerHoverRadius = 0.68f;
  static constexpr float kPowerGlowRadius = 1.9f;

  bool on = button_->getToggleState();

  if (on)
    background_.setColor(on_color_);
  else
    background_.setColor(off_color_);

  background_.setQuad(0, -kPowerRadius, -kPowerRadius, 2.0f * kPowerRadius, 2.0f * kPowerRadius);
  background_.render(open_gl, animate);

  // The halo goes over the lamp, not under it. 1.6.4 lights the disc itself: on
  // Acidic the disc reads (255,255,189) where the skin slot alone gives 119 blue,
  // so the bloom is adding light on top of the lamp rather than peeking out from
  // behind it. Drawing it first left a hard lamp edge in the middle of the glow.
  // The lamp owns its halo; nothing else draws one under it.
  const bool themed = !button_->findColour(Skin::kThemeLighting, true).isTransparent();
  const Colour glow_color = themed ? button_->findColour(Skin::kPowerGlow, true) : power_raw_color_;
  glow_.setActive(on && !glow_color.isTransparent());
  if (on && !glow_color.isTransparent()) {
    glow_.setColor(glow_color);
    glow_.setQuad(0, -kPowerGlowRadius, -kPowerGlowRadius,
                  2.0f * kPowerGlowRadius, 2.0f * kPowerGlowRadius);
    glow_.render(open_gl, animate);
  }

  incrementHover();

  background_.setQuad(0, -kPowerHoverRadius, -kPowerHoverRadius, 2.0f * kPowerHoverRadius, 2.0f * kPowerHoverRadius);
  if (down_) {
    background_.setColor(on_pressed_color_);
    background_.render(open_gl, animate);
  }
  else if (hover_amount_) {
    background_.setColor(on_hover_color_.withMultipliedAlpha(hover_amount_));
    background_.render(open_gl, animate);
  }
}

void OpenGlButtonComponent::renderUiButton(OpenGlWrapper& open_gl, bool animate) {
  bool enabled = button_->isEnabled();
  incrementHover();

  Colour active_color;
  if (down_)
    active_color = on_pressed_color_;
  else
    active_color = on_color_;

  if (!down_ && enabled)
    active_color = active_color.interpolatedWith(on_hover_color_, hover_amount_);

  background_.setRounding(findValue(Skin::kLabelBackgroundRounding) * 0.25f);
  background_.setColor(active_color);
  background_.render(open_gl, animate);
  
  text_.setColor(background_color_);
  if (!enabled) {
    text_.setColor(on_color_);

    float border_x = 4.0f / button_->getWidth();
    float border_y = 4.0f / button_->getHeight();
    background_.setQuad(0, -1.0f + border_x, -1.0f + border_y, 2.0f - 2.0f * border_x, 2.0f - 2.0f * border_y);
    background_.setColor(body_color_);
    background_.render(open_gl, animate);
    
    background_.setQuad(0, -1.0f, -1.0f, 2.0f, 2.0f);
  }

  text_.render(open_gl, animate);
}

void OpenGlButtonComponent::renderLightenButton(OpenGlWrapper& open_gl, bool animate) {
  bool enabled = button_->isEnabled();
  incrementHover();

  Colour active_color;
  if (down_)
    active_color = on_pressed_color_;
  else
    active_color = on_color_;

  if (!down_ && enabled)
    active_color = active_color.interpolatedWith(on_hover_color_, hover_amount_);

  background_.setRounding(findValue(Skin::kLabelBackgroundRounding) * 0.25f);
  background_.setColor(active_color);
  background_.render(open_gl, animate);
}

void OpenGlButtonComponent::incrementHover() {
  if (hover_)
    hover_amount_ = std::min(1.0f, hover_amount_ + kHoverInc);
  else
    hover_amount_ = std::max(0.0f, hover_amount_ - kHoverInc);
}

void OpenGlButtonComponent::renderToggleBodyButton(OpenGlWrapper& open_gl, bool animate) {
  incrementHover();

  bool is_key = style_ == kWhiteKeyButton || style_ == kBlackKeyButton;
  bool on = button_->getToggleState() && show_on_colors_;
  Colour body;
  if (on) {
    if (down_)
      body = on_pressed_color_;
    else
      body = on_color_.interpolatedWith(on_hover_color_, hover_amount_);
  }
  else if (is_key) {
    // Keys light under the pointer the way a key waits to be played; the other
    // toggle bodies sit flat until they are switched on.
    if (down_)
      body = off_pressed_color_;
    else
      body = off_color_.interpolatedWith(off_hover_color_, hover_amount_);
  }
  else
    body = background_color_;

  // A key the arp is sounding takes the play colour. Tinting the face instead of
  // drawing a quad over it keeps the caption readable and the corner round, and
  // a white key's light passes under the black keys the same way the main
  // keyboard's does.
  if (is_key && play_glow_ > 0.0f)
    body = body.interpolatedWith(play_color_, play_glow_);

  // 1.6.4 draws the arp and chord keys as plain rectangles: measured on the
  // release, the white key's corner meets the row edge with no curve at all and
  // the black key sits on the same square. The radius is half a pixel instead of
  // zero because kRoundedRectangleFragmentShader computes
  // alpha = clamp(rounding - delta_center + 0.5) and delta_center is zero across
  // the whole interior: at rounding 0 that clamps to exactly 0.5, so every key
  // was drawn at half alpha and the rows read as tinted glass. Half a pixel
  // still squares the corner and the interior lands on alpha 1.
  float rounding = findValue(Skin::kLabelBackgroundRounding) * 0.25f;
  if (is_key)
    rounding = 0.5f;
  background_.setRounding(rounding);
  background_.setColor(body);
  background_.render(open_gl, animate);

  // The caption goes with the face: on the lit play colour the dimmed off-key
  // text drops to a grey that nearly disappears, so a sounding key prints its
  // note name at full strength against the section background.
  Colour text_color = on ? text_on_color_ : text_off_color_;
  if (play_glow_ > 0.0f)
    text_color = text_color.interpolatedWith(play_text_color_, play_glow_);
  text_.setColor(text_color);
  text_.render(open_gl, animate);
}

void OpenGlToggleButton::resized() {
  static constexpr float kUiButtonSizeMult = 0.45f;
 
  ToggleButton::resized();
  SynthSection* section = findParentComponentOfClass<SynthSection>();
  getGlComponent()->setText();
  getGlComponent()->background().markDirty();
  if (section) {
    if (getGlComponent()->style() == OpenGlButtonComponent::kUiButton) {
      getGlComponent()->text().setFontType(PlainTextComponent::kLight);
      getGlComponent()->text().setTextSize(kUiButtonSizeMult * getHeight());
    }
    else {
      // Vital 1.6.4 renders every button caption in Lato Light. Leaving the
      // toggle/body styles on the kRegular default was what made ALWAYS GLIDE,
      // OCTAVE SCALE and the filter model buttons read heavier than Vital.
      getGlComponent()->text().setFontType(PlainTextComponent::kLight);
      getGlComponent()->text().setTextSize(section->findValue(Skin::kButtonFontSize));
    }
    button_component_.setColors();
  }
}

SynthButton::SynthButton(String name) : OpenGlToggleButton(name), string_lookup_(nullptr) {
  if (!vital::Parameters::isParameter(name.toStdString()))
    return;
}

void SynthButton::clicked(const ModifierKeys& modifiers) {
  OpenGlToggleButton::clicked(modifiers);

  if (!modifiers.isPopupMenu()) {
    for (SynthButton::ButtonListener* listener : button_listeners_)
      listener->guiChanged(this);
  }
}

String SynthButton::getTextFromValue(bool on) {
  int lookup = on ? 1 : 0;

  if (string_lookup_)
    return string_lookup_[lookup];

  return strings::kOffOnNames[lookup];
}

void SynthButton::handlePopupResult(int result) {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return;

  SynthBase* synth = parent->getSynth();

  if (result == kArmMidiLearn)
    synth->armMidiLearn(getName().toStdString());
  else if (result == kClearMidiLearn)
    synth->clearMidiLearn(getName().toStdString());
}

void SynthButton::mouseDown(const MouseEvent& e) {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return;

  SynthBase* synth = parent->getSynth();

  if (e.mods.isPopupMenu()) {
    OpenGlToggleButton::mouseExit(e);

    PopupItems options;
    options.addItem(kArmMidiLearn, "Learn MIDI Assignment");
    if (parent->getSynth()->isMidiMapped(getName().toStdString()))
      options.addItem(kClearMidiLearn, "Clear MIDI Assignment");

    SynthSection* parent = findParentComponentOfClass<SynthSection>();
    parent->showPopupSelector(this, e.getPosition(), options, [=](int selection) { handlePopupResult(selection); });
  }
  else {
    OpenGlToggleButton::mouseDown(e);
    synth->beginChangeGesture(getName().toStdString());
  }
}

void SynthButton::mouseUp(const MouseEvent& e) {
  if (!e.mods.isPopupMenu()) {
    OpenGlToggleButton::mouseUp(e);

    SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
    if (parent)
      parent->getSynth()->endChangeGesture(getName().toStdString());
  }
}

void SynthButton::addButtonListener(SynthButton::ButtonListener* listener) {
  button_listeners_.push_back(listener);
}
