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

#include "header_section.h"

#include "aurixon_logo_data.h"
#include "fonts.h"
#include "preset_selector.h"
#include "load_save.h"
#include "oscilloscope.h"
#include "tab_selector.h"
#include "volume_section.h"

class LogoButton : public Button {
  public:
    LogoButton(const String& name) : Button(name) {
      image_component_.setComponent(this);
    }

    void setPaths(const Path& letter, const Path& ring) {
      letter_ = letter;
      ring_ = ring;
    }

    static const Image& markImage() {
      static Image image = ImageCache::getFromMemory(aurixon_logo::kMarkPng,
                                                     (int)aurixon_logo::kMarkPng_size);
      return image;
    }

    // The mark ships as one flat colour. 1.6.4 keeps the badge's letter on its
    // own slot, so the glyph is recoloured per palette instead of staying the
    // white it was authored in.
    static const Image& tintedMark(Colour tint) {
      static Colour cached_tint;
      static Image cached;
      if (cached.isValid() && cached_tint == tint)
        return cached;

      const Image& source = markImage();
      cached = Image(Image::ARGB, source.getWidth(), source.getHeight(), true);
      for (int y = 0; y < source.getHeight(); ++y) {
        for (int x = 0; x < source.getWidth(); ++x) {
          float alpha = source.getPixelAt(x, y).getFloatAlpha();
          if (alpha > 0.0f)
            cached.setPixelAt(x, y, tint.withMultipliedAlpha(alpha));
        }
      }
      cached_tint = tint;
      return cached;
    }

    void resized() override {
      if (markImage().isValid()) {
        redoImage();
        return;
      }

      const DropShadow shadow(Colours::white, 5, Point<int>(0, 0));

      if (shadow_.getWidth() == getWidth() && shadow_.getHeight() == getHeight())
        return;

      Rectangle<float> bounds = getLocalBounds().toFloat();
      letter_.applyTransform(letter_.getTransformToScaleToFit(bounds, true));
      ring_.applyTransform(ring_.getTransformToScaleToFit(bounds, true));

      shadow_ = Image(Image::SingleChannel, getWidth(), getHeight(), true);

      Graphics shadow_g(shadow_);
      shadow.drawForPath(shadow_g, letter_);
      shadow.drawForPath(shadow_g, ring_);

      redoImage();
    }

    void paintButton(Graphics& g, bool hover, bool down) override {
      const Image& mark = markImage();
      if (mark.isValid()) {
        // 1.6.4's badge is a ring in Logo Color 1 around a letter in Logo Color 2.
        // The AURIXON mark is a single-colour glyph, so the ring is drawn here
        // and the mark sits inside it -- otherwise the logo is the one element of
        // the header that ignores the palette in all twenty-four themes.
        Rectangle<float> bounds = getLocalBounds().toFloat();
        // 1.6.4's ring is 2 px on a 32 px badge -- 1/16 of the diameter -- and the
        // letter covers about three quarters of the circle inside it.
        float thickness = std::max(1.0f, bounds.getHeight() / 16.0f);
        g.setColour(ring_top_color_);
        g.drawEllipse(bounds.reduced(thickness * 0.5f), thickness);
        // The badge's letter sits inside the ring in 1.6.4, not across it: the V
        // covers about three quarters of the circle. The AURIXON mark filled the
        // whole badge and spilled over the ring.
        Rectangle<float> mark_bounds = bounds.reduced(bounds.getWidth() * 0.12f);
        g.drawImage(tintedMark(letter_top_color_), mark_bounds,
                    RectanglePlacement::centred, false);
      }
      else {
        Rectangle<float> bounds = getLocalBounds().toFloat();
        letter_.applyTransform(letter_.getTransformToScaleToFit(bounds, true));
        ring_.applyTransform(ring_.getTransformToScaleToFit(bounds, true));

        g.setColour(findColour(Skin::kShadow, true));
        g.drawImageAt(shadow_, 0, 0, true);

        ColourGradient letter_gradient(letter_top_color_, 0.0f, 0.0f, letter_bottom_color_, 0.0f, getHeight(), false);
        ColourGradient ring_gradient(ring_top_color_, 0.0f, 0.0f, ring_bottom_color_, 0.0f, getHeight(), false);
        g.setGradientFill(letter_gradient);
        g.fillPath(letter_);

        g.setGradientFill(ring_gradient);
        g.fillPath(ring_);
      }

      if (hover) {
        g.setColour(findColour(Skin::kLightenScreen, true));
        g.fillEllipse(getLocalBounds().toFloat());
      }
      else if (down) {
        g.setColour(findColour(Skin::kOverlayScreen, true));
        g.fillEllipse(getLocalBounds().toFloat());
      }
    }

    void setLetterColors(Colour top, Colour bottom) {
      letter_top_color_ = top;
      letter_bottom_color_ = bottom;
      redoImage();
    }

    void setRingColors(Colour top, Colour bottom) {
      ring_top_color_ = top;
      ring_bottom_color_ = bottom;
      redoImage();
    }

    void mouseEnter(const MouseEvent& e) override {
      Button::mouseEnter(e);
      image_component_.setColor(Colour(0xffdddddd));
    }

    void mouseExit(const MouseEvent& e) override {
      Button::mouseExit(e);
      image_component_.setColor(Colours::white);
    }

    OpenGlImageComponent* getImageComponent() { return &image_component_; }
    void redoImage() { image_component_.redrawImage(true); }

  private:
    OpenGlImageComponent image_component_;

    Path letter_;
    Path ring_;

    Image shadow_;

    Colour letter_top_color_;
    Colour letter_bottom_color_;

    Colour ring_top_color_;
    Colour ring_bottom_color_;
};

LogoSection::LogoSection() : SynthSection("logo_section") {
#if !defined(NO_TEXT_ENTRY)
  logo_button_ = std::make_unique<LogoButton>("logo");
  logo_button_->setPaths(Paths::vitalV(), Paths::vitalRing());
  addAndMakeVisible(logo_button_.get());
  addOpenGlComponent(logo_button_->getImageComponent());
  logo_button_->addListener(this);
#endif

  setSkinOverride(Skin::kLogo);
}

void LogoSection::resized() {
  // 1.6.4's ring badge is 32 px across in a 48 px header -- two thirds --
  // centred on the strip. 1.0.6 sized it to the whole section height, then a
  // later pass shrank it to 79%, which still read a fifth too large beside the
  // reference and pushed the ring out to the tab row.
  int logo_height = std::max<int>(std::round(getHeight() * 0.667f), 1);
  int logo_padding_x = (getWidth() - logo_height) / 2;
  int logo_padding_y = (getHeight() - logo_height) / 2;
  if (logo_button_)
    logo_button_->setBounds(logo_padding_x, logo_padding_y, logo_height, logo_height);
}

void LogoSection::paintBackground(Graphics& g) {
  if (logo_button_) {
    // 1.6.4 keeps the ring and the letter on their own slots, Logo Color 1 and 2
    // (Acidic: lime ring, white letter). 1.0.6 borrowed the widget primary and
    // secondary pairs, which in an imported theme are the graph stroke and fill.
    Colour ring = findColour(Skin::kLogoColor1, true);
    Colour letter = findColour(Skin::kLogoColor2, true);
    if (ring.isTransparent())
      ring = findColour(Skin::kWidgetPrimary1, true);
    if (letter.isTransparent())
      letter = findColour(Skin::kWidgetSecondary1, true);
    logo_button_->setRingColors(ring, findColour(Skin::kWidgetPrimary2, true));
    logo_button_->setLetterColors(letter, findColour(Skin::kWidgetSecondary2, true));
  }
}

void LogoSection::buttonClicked(Button* clicked_button) {
  for (Listener* listener : listeners_)
    listener->showAboutSection();
}

HeaderSection::HeaderSection() : SynthSection("header_section"), tab_offset_(0), legacy_right_click_(false) {
  // No badge. The ring-mark sat on the far left of the strip and the tabs were
  // pushed right to make room for it; AURIXON carries its name in the window
  // title and the preset plate, so the disc was decoration with a hit target in
  // front of the tabs. LogoSection is still compiled for the About panel.
  tab_selector_ = std::make_unique<TabSelector>("tab_selector");
  addAndMakeVisible(tab_selector_.get());
  addOpenGlComponent(tab_selector_->getImageComponent());
  tab_selector_->setSliderStyle(Slider::LinearBar);
  tab_selector_->setRange(0, 3);
  tab_selector_->addListener(this);
  tab_selector_->setNames({"VOICE", "EFFECTS", "MATRIX", "ADVANCED"});
  tab_selector_->setScrollWheelEnabled(false);

  synth_preset_selector_ = std::make_unique<SynthPresetSelector>();
  addSubSection(synth_preset_selector_.get());
  synth_preset_selector_->addListener(this);

  
  volume_section_ = std::make_unique<VolumeSection>("VOLUME");
  addSubSection(volume_section_.get());

  oscilloscope_ = std::make_unique<Oscilloscope>();
  addOpenGlComponent(oscilloscope_.get());

  spectrogram_ = std::make_unique<Spectrogram>();
  addOpenGlComponent(spectrogram_.get());
  spectrogram_->setVisible(false);
  spectrogram_->paintBackgroundLines(false);
  spectrogram_->setMinDb(-40.0f);
  spectrogram_->setMaxDb(0.0f);

  view_spectrogram_ = std::make_unique<SynthButton>("view_spectrogram");
  addButton(view_spectrogram_.get());
  view_spectrogram_->getGlComponent()->setVisible(false);

  legacy_browser_button_ = std::make_unique<OpenGlToggleButton>("LEGACY");
  addButton(legacy_browser_button_.get());
  legacy_browser_button_->setNoBackground();
  legacy_browser_button_->setToggleState(false, dontSendNotification);
  // A ToggleButton clicks on every mouse button, so the right-click has to be
  // tagged here (down) and undone in buttonClicked (up).
  legacy_browser_button_->addMouseListener(this, false);

  exit_temporary_button_ = std::make_unique<OpenGlShapeButton>("Exit");
  addChildComponent(exit_temporary_button_.get());
  addOpenGlComponent(exit_temporary_button_->getGlComponent());
  exit_temporary_button_->addListener(this);
  exit_temporary_button_->setShape(Paths::exitX());

  temporary_tab_ = std::make_unique<PlainTextComponent>("Temporary", "");
  addOpenGlComponent(temporary_tab_.get());
  temporary_tab_->setFontType(PlainTextComponent::kLight);
  temporary_tab_->setJustification(Justification::centredLeft);

  setSkinOverride(Skin::kHeader);
}

void HeaderSection::paintBackground(Graphics& g) {
  // 1.6.4 leaves the header on the window background -- Acidic and Bass Spectrum
  // are pure black there while the panel heading is (49, 51, 45) -- and the tabs
  // sit straight on it. 1.0.6 ran paintContainer, so the strip carried the panel
  // body and heading colours and the top of the window read one shade lighter
  // than the reference.
  g.fillAll(findColour(Skin::kBackground, true));

  paintKnobShadows(g);
  paintChildrenBackgrounds(g);

  g.saveState();
  Rectangle<int> bounds = getLocalArea(synth_preset_selector_.get(), synth_preset_selector_->getLocalBounds());
  g.reduceClipRegion(bounds);
  g.setOrigin(bounds.getTopLeft());
  synth_preset_selector_->paintBackground(g);
  g.restoreState();

  if (LoadSave::doesExpire()) {
    String countdown = "Beta expires in: " + String(LoadSave::getDaysToExpire()) + " days";
    int countdown_height = volume_section_->getY() + volume_section_->getBuffer();
    g.setFont(Fonts::instance()->proportional_regular().withPointHeight(countdown_height / 2.0f));
    g.setColour(findColour(Skin::kTextComponentText, true));
    g.drawText(countdown, volume_section_->getX(), 0,
               volume_section_->getWidth(), countdown_height, Justification::centred);
  }
}

void HeaderSection::resized() {
  static constexpr float kTextHeightRatio = 0.3f;
  static constexpr float kPaddingLeft = 0.25f;

  oscilloscope_->setColour(Skin::kBody, findColour(Skin::kBackground, true));
  spectrogram_->setColour(Skin::kBody, findColour(Skin::kBackground, true));
  int height = getHeight();
  int width = getWidth();

  int preset_selector_width = width / 3;
  int preset_selector_height = height * 0.6f;
  int preset_selector_buffer = (height - preset_selector_height) * 0.5f;
  int preset_selector_x = (getWidth() - preset_selector_width + 2 * preset_selector_height) / 2;
  synth_preset_selector_->setBounds(preset_selector_x, preset_selector_buffer,
                                    preset_selector_width, preset_selector_height);

  int component_padding = 12 * size_ratio_;
  constexpr float kScopeWidthRatio = 0.41f;
  const int output_x = synth_preset_selector_->getRight() + 2 * component_padding;
  const int output_width = std::max(0, width - output_x - component_padding);
  const int scope_width = std::round(output_width * kScopeWidthRatio);
  const int volume_width = std::max(0, output_width - scope_width - component_padding);
  volume_section_->setBounds(output_x, 0, volume_width, height);

  const int scope_margin = std::max(1, static_cast<int>(std::round(0.75f * findValue(Skin::kWidgetMargin))));
  const Rectangle<int> scope_bounds(width - component_padding - scope_width, scope_margin,
                                    scope_width, std::max(0, height - 2 * scope_margin));
  oscilloscope_->setBounds(scope_bounds);
  spectrogram_->setBounds(scope_bounds);
  view_spectrogram_->setBounds(scope_bounds);

  int tabs_width = preset_selector_x - component_padding - tab_offset_;
  // Vital 1.6.4 has no LEGACY switch in this row. Keeping it here, it stays a
  // compact wordmark-sized toggle instead of a plate as wide as the strip is
  // tall, which read as a fifth tab wedged between ADVANCED and the chevron.
  int legacy_width = std::min<int>(std::round(86 * size_ratio_), tabs_width / 3);
  int legacy_x = preset_selector_x - component_padding - legacy_width;
  legacy_browser_button_->setBounds(legacy_x, 0, legacy_width, height);
  tabs_width = legacy_x - component_padding - tab_offset_;
  tab_selector_->setBounds(tab_offset_, 0, tabs_width, height);
  auto& legacy_text = legacy_browser_button_->getGlComponent()->text();
  legacy_text.setFontType(PlainTextComponent::kLight);
  legacy_text.setTextSize(tab_selector_->getFittedFontSize());
  exit_temporary_button_->setBounds(tab_offset_, 0, height, height);

  float temporary_height = getHeight() * kTextHeightRatio;
  temporary_tab_->setTextSize(temporary_height);

  int temporary_x = exit_temporary_button_->getRight() + getHeight() * kPaddingLeft;
  int temporary_width = synth_preset_selector_->getX() - temporary_x;
  temporary_tab_->setBounds(temporary_x, 0, temporary_width, getHeight());

  SynthSection::resized();
}

void HeaderSection::setSkinValues(const Skin& skin, bool top_level) {
  SynthSection::setSkinValues(skin, top_level);

  // 1.6.4 paints the preset name on its own plate, header-preset-background,
  // which is black in most palettes where the panel body is not. 1.0.6 wrote the
  // popup selector colour there instead, so the name sat on a plate that matched
  // the panels and the header read as one flat slab.
  if (synth_preset_selector_) {
    Colour preset_plate = findColour(Skin::kHeaderPresetBackground, true);
    if (preset_plate.isTransparent())
      preset_plate = findColour(Skin::kBody, true);
    synth_preset_selector_->setColour(Skin::kPopupSelectorBackground, preset_plate);
  }

  // Tab text is sized from the palette in 1.6.4 -- Acidic asks for 20 and gets a
  // 12 px cap in a 48 px header -- where 1.0.6 derived it from the strip height
  // and every theme came out the same size.
  if (tab_selector_) {
    float header_font = findValue(Skin::kHeaderFontSize);
    tab_selector_->setFontSize(header_font);
  }

  // The LEGACY toggle caches its palette inside the OpenGL component, which is
  // not part of the section's open_gl_components_ list. Refresh it here so a
  // reloaded skin actually reaches it.
  if (legacy_browser_button_)
    legacy_browser_button_->getGlComponent()->setColors();
}

void HeaderSection::reset() {
  if (preset_selector_)
    synth_preset_selector_->resetText();
}

void HeaderSection::setAllValues(vital::control_map& controls) {
  SynthSection::setAllValues(controls);
  const bool show_spectrum = view_spectrogram_->getToggleState();
  oscilloscope_->setVisible(!show_spectrum);
  spectrogram_->setVisible(show_spectrum);
}

void HeaderSection::buttonClicked(Button* clicked_button) {
  if (clicked_button == exit_temporary_button_.get()) {
    for (Listener* listener : listeners_)
      listener->clearTemporaryTab(tab_selector_->getValue());
    setTemporaryTab("");
  }
  else if (clicked_button == view_spectrogram_.get()) {
    bool view_spectrogram = view_spectrogram_->getToggleState();
    oscilloscope_->setVisible(!view_spectrogram);
    spectrogram_->setVisible(view_spectrogram);
    SynthSection::buttonClicked(clicked_button);
  }
  else if (clicked_button == legacy_browser_button_.get()) {
    if (legacy_right_click_) {
      legacy_right_click_ = false;
      // The click flipped the toggle before this callback. Put it back so a
      // right-click only opens the menu and never changes which library the
      // browser shows.
      legacy_browser_button_->setToggleState(!legacy_browser_button_->getToggleState(),
                                             dontSendNotification);

      Point<int> position = getMouseXYRelative();
      if (!legacy_browser_button_->getBounds().expanded(80).contains(position))
        position = legacy_browser_button_->getBounds().getBottomLeft();

      synth_preset_selector_->showPresetMenu(true,
          synth_preset_selector_->getLocalPoint(this, position));
    }
    else
      setLegacyPresetBrowserVisibility(legacy_browser_button_->getToggleState());
  }
  else
    SynthSection::buttonClicked(clicked_button);
}

void HeaderSection::mouseDown(const MouseEvent& e) {
  if (e.eventComponent == legacy_browser_button_.get())
    legacy_right_click_ = e.mods.isPopupMenu();
}

void HeaderSection::sliderValueChanged(Slider* slider) {
  if (slider == tab_selector_.get()) {
    int index = tab_selector_->getValue();
    for (Listener* listener : listeners_)
      listener->tabSelected(index);
  }
  else
    SynthSection::sliderValueChanged(slider);
}

void HeaderSection::setPresetBrowserVisibility(bool visible) {
  for (Listener* listener : listeners_)
    listener->setPresetBrowserVisibility(visible, tab_selector_->getValue());
}

void HeaderSection::setLegacyPresetBrowserVisibility(bool visible) {
  for (Listener* listener : listeners_)
    listener->setLegacyPresetBrowserVisibility(visible, tab_selector_->getValue());
}

void HeaderSection::setLegacyButtonState(bool state) {
  legacy_browser_button_->setToggleState(state, dontSendNotification);
}

void HeaderSection::setBankExporterVisibility(bool visible) {
  for (Listener* listener : listeners_)
    listener->setBankExporterVisibility(visible, tab_selector_->getValue());
}

void HeaderSection::deleteRequested(File preset) {
  for (Listener* listener : listeners_)
    listener->deleteRequested(preset);
}

void HeaderSection::bankImported() {
  for (Listener* listener : listeners_)
    listener->bankImported();
}

void HeaderSection::save(File preset) {
  synth_preset_selector_->resetText();
  synth_preset_selector_->setModified(false);
}

void HeaderSection::setTemporaryTab(String name) {
  temporary_tab_->setText(name);
  tab_selector_->setVisible(name.isEmpty());
  exit_temporary_button_->setVisible(!name.isEmpty());
  repaint();
  repaintBackground();
}

void HeaderSection::setOscilloscopeMemory(const vital::poly_float* memory) {
  oscilloscope_->setOscilloscopeMemory(memory);
}

void HeaderSection::setAudioMemory(const vital::StereoMemory* memory) {
  spectrogram_->setAudioMemory(memory);
}

void HeaderSection::notifyChange() {
  synth_preset_selector_->setModified(true);
}

void HeaderSection::notifyFresh() {
  synth_preset_selector_->resetText();
  synth_preset_selector_->setModified(false);
}
