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

#include "full_interface.h"
#include "soundfont_module.h"

#include "about_section.h"
#include "bank_exporter.h"
#include "bend_section.h"
#include "delete_section.h"
#include "download_section.h"
#include "expired_section.h"
#include "extra_mod_section.h"
#include "skin.h"
#include "effects_interface.h"
#include "fonts.h"
#include "sound_engine.h"
#include "synth_base.h"
#include "keyboard_interface.h"
#include "load_save.h"
#include "master_controls_interface.h"
#include "modulation_interface.h"
#include "modulation_manager.h"
#include "modulation_matrix.h"
#include "modulation_meter.h"
#include "wavetable_edit_section.h"
#include "overlay.h"
#include "portamento_section.h"
#include "preset_browser.h"
#include "synthesis_interface.h"
#include "synth_gui_interface.h"
#include "text_look_and_feel.h"
#include "update_check_section.h"
#include "utils.h"
#include "voice_section.h"

namespace {
  // True when `file` sits inside `root` (never true for root itself), used to
  // decide which preset browser owns a file the menu just loaded.
  bool isUnderDirectory(const File& root, const File& file) {
    String root_path = root.getFullPathName();
    String file_path = file.getFullPathName();
    if (root_path.isEmpty() || file_path.isEmpty())
      return false;

    return file_path.startsWithIgnoreCase(root_path + File::getSeparatorString());
  }
}


namespace {
  class AurixonTooltips : public TooltipWindow {
    public:
      explicit AurixonTooltips(FullInterface& editor) : TooltipWindow(nullptr, 650), editor_(editor) {}

      String getTipFor(Component& component) override {
        if (!editor_.isShowing() || !editor_.isParentOf(&component))
          return {};
        return TooltipWindow::getTipFor(component);
      }

    private:
      FullInterface& editor_;
  };
}

FullInterface::FullInterface(SynthGuiData* synth_data) : SynthSection("full_interface"), width_(0), resized_width_(0),
                                                         last_render_scale_(0.0f), display_scale_(1.0f),
                                                         pixel_multiple_(1), setting_all_values_(false),
                                                         unsupported_(false), animate_(true),
                                                         enable_redo_background_(true),
                                                         open_gl_(open_gl_context_) {
  engine_ = synth_data->synth->getEngine();
  keyboard_state_ = synth_data->synth->getKeyboardState();
  for (int i = 0; i < kQwertyKeyCount; ++i)
    qwerty_down_[i] = false;
  qwerty_octave_ = 0;
  qwerty_octave_down_ = false;
  qwerty_octave_up_ = false;
  setWantsKeyboardFocus(true);
  // Nothing owns the keyboard when the editor first opens, so key events go
  // nowhere until something is clicked. Watch for that and take focus back.
  startTimerHz(60);

  full_screen_section_ = nullptr;
  Skin default_skin;
  setSkinValues(default_skin, true);
  default_skin.copyValuesToLookAndFeel(DefaultLookAndFeel::instance());

  bool synth = synth_data->wavetable_creators[0];
  if (synth) {
    synthesis_interface_ = std::make_unique<SynthesisInterface>(&auth_,
                                                                synth_data->mono_modulations,
                                                                synth_data->poly_modulations);

    for (int i = 0; i < vital::kNumOscillators; ++i) {
      wavetable_edits_[i] = std::make_unique<WavetableEditSection>(i, synth_data->wavetable_creators[i]);
      addSubSection(wavetable_edits_[i].get());
      wavetable_edits_[i]->setVisible(false);
      wavetable_edits_[i]->setWaveFrameSlider(synthesis_interface_->getWaveFrameSlider(i));
    }

    addSubSection(synthesis_interface_.get());
  }

  effects_interface_ = std::make_unique<EffectsInterface>(synth_data->mono_modulations);
  addSubSection(effects_interface_.get());
  effects_interface_->setVisible(false);
  effects_interface_->addListener(this);

  master_controls_interface_ = std::make_unique<MasterControlsInterface>(synth_data->mono_modulations,
                                                                         synth_data->poly_modulations,
                                                                         synth);
  addSubSection(master_controls_interface_.get());
  master_controls_interface_->setVisible(false);

  if (synthesis_interface_) {
    for (int i = 0; i < vital::kNumOscillators; ++i)
      master_controls_interface_->passOscillatorSection(i, synthesis_interface_->getOscillatorSection(i));
  }

  header_ = std::make_unique<HeaderSection>();
  addSubSection(header_.get());
  header_->addListener(this);

  modulation_interface_ = std::make_unique<ModulationInterface>(synth_data);
  addSubSection(modulation_interface_.get());

  extra_mod_section_ = std::make_unique<ExtraModSection>("extra_mod_section", synth_data);
  addSubSection(extra_mod_section_.get());

  keyboard_interface_ = std::make_unique<KeyboardInterface>(*keyboard_state_, *synth_data->synth->getEngine());
  addSubSection(keyboard_interface_.get());

  bend_section_ = std::make_unique<BendSection>("BEND");
  addSubSection(bend_section_.get());

  portamento_section_ = std::make_unique<PortamentoSection>("PORTAMENTO");
  addSubSection(portamento_section_.get());

  voice_section_ = std::make_unique<VoiceSection>("VOICE");
  addSubSection(voice_section_.get());

  modulation_matrix_ = std::make_unique<ModulationMatrix>(synth_data->modulation_sources, synth_data->mono_modulations);
  addSubSection(modulation_matrix_.get());
  modulation_matrix_->setVisible(false);
  modulation_matrix_->addListener(this);
  createModulationSliders(synth_data->mono_modulations, synth_data->poly_modulations);

  preset_browser_ = std::make_unique<PresetBrowser>();
  addSubSection(preset_browser_.get());
  preset_browser_->setVisible(false);

  preset_browser_legacy_ = std::make_unique<PresetBrowser>(true);
  addSubSection(preset_browser_legacy_.get());
  preset_browser_legacy_->setVisible(false);
  header_->addLegacyBrowserListener(preset_browser_legacy_.get());

  popup_browser_ = std::make_unique<PopupBrowser>();
  addSubSection(popup_browser_.get());
  popup_browser_->setVisible(false);

  preset_menu_ = std::make_unique<PresetMenu>();
  addSubSection(preset_menu_.get());
  preset_menu_->setVisible(false);
  preset_menu_->setAlwaysOnTop(true);
  preset_menu_->setWantsKeyboardFocus(true);
  preset_menu_->setPresetCallback([this](File preset) {
    if (header_)
      header_->loadPresetFromMenu(preset);

    // The menu can load a preset while a browser is open behind it. That browser
    // keeps painting its own selection, which is now a lie, so hand it the file
    // it just missed. Only the browser that owns the file gets told, otherwise a
    // legacy preset would appear inside the AURIXON library view.
    PresetBrowser* owner_browser = nullptr;
    if (preset_browser_ && preset_browser_->isVisible() &&
        isUnderDirectory(LoadSave::getDataDirectory(), preset))
      owner_browser = preset_browser_.get();
    else if (preset_browser_legacy_ && preset_browser_legacy_->isVisible() &&
             isUnderDirectory(LoadSave::getLegacyDataDirectory(), preset))
      owner_browser = preset_browser_legacy_.get();

    if (owner_browser != nullptr) {
      owner_browser->externalPresetLoaded(preset);
      owner_browser->showLoadedPresetInfo();
    }
  });

  preset_menu_->setCloseCallback([this]() { closePresetMenu(); });

  popup_selector_ = std::make_unique<SinglePopupSelector>();
  addSubSection(popup_selector_.get());
  popup_selector_->setVisible(false);
  popup_selector_->setAlwaysOnTop(true);
  popup_selector_->setWantsKeyboardFocus(true);

  dual_popup_selector_ = std::make_unique<DualPopupSelector>();
  addSubSection(dual_popup_selector_.get());
  dual_popup_selector_->setVisible(false);
  dual_popup_selector_->setAlwaysOnTop(true);
  dual_popup_selector_->setWantsKeyboardFocus(true);

  popup_display_1_ = std::make_unique<PopupDisplay>();
  addSubSection(popup_display_1_.get());
  popup_display_1_->setVisible(false);
  popup_display_1_->setAlwaysOnTop(true);
  popup_display_1_->setWantsKeyboardFocus(false);

  popup_display_2_ = std::make_unique<PopupDisplay>();
  addSubSection(popup_display_2_.get());
  popup_display_2_->setVisible(false);
  popup_display_2_->setAlwaysOnTop(true);
  popup_display_2_->setWantsKeyboardFocus(false);

  bank_exporter_ = std::make_unique<BankExporter>();
  addSubSection(bank_exporter_.get());
  bank_exporter_->setVisible(false);
  header_->setBankExporter(bank_exporter_.get());

  save_section_ = std::make_unique<SaveSection>("save_section");
  addSubSection(save_section_.get(), false);
  addChildComponent(save_section_.get());
  save_section_->setAlwaysOnTop(true);
  preset_browser_->setSaveSection(save_section_.get());
  preset_browser_legacy_->setSaveSection(save_section_.get());
  header_->setSaveSection(save_section_.get());
  header_->setBrowser(preset_browser_.get());

  delete_section_ = std::make_unique<DeleteSection>("delete_section");
  addSubSection(delete_section_.get(), false);
  addChildComponent(delete_section_.get());
  delete_section_->setAlwaysOnTop(true);
  preset_browser_->setDeleteSection(delete_section_.get());
  preset_browser_legacy_->setDeleteSection(delete_section_.get());

  download_section_ = std::make_unique<DownloadSection>("download_section", &auth_);
  addSubSection(download_section_.get(), false);
  addChildComponent(download_section_.get());
  download_section_->setAlwaysOnTop(true);
  download_section_->addListener(this);

  rack_card_selector_ = std::make_unique<RackCardSelector>();
  addSubSection(rack_card_selector_.get(), false);
  addChildComponent(rack_card_selector_.get());
  about_section_ = std::make_unique<AboutSection>("about");
  addSubSection(about_section_.get(), false);
  addChildComponent(about_section_.get());
  about_section_->setAlwaysOnTop(true);

  if (synthesis_interface_)
    synthesis_interface_->toFront(true);

  master_controls_interface_->toFront(true);
  effects_interface_->toFront(true);
  modulation_interface_->toFront(true);
  extra_mod_section_->toFront(true);
  keyboard_interface_->toFront(true);
  bend_section_->toFront(true);
  portamento_section_->toFront(true);
  voice_section_->toFront(true);
  modulation_manager_->toFront(false);
  preset_browser_->toFront(false);
  preset_browser_legacy_->toFront(false);
  bank_exporter_->toFront(false);
  about_section_->toFront(true);
  save_section_->toFront(true);
  delete_section_->toFront(true);
  popup_browser_->toFront(true);
  preset_menu_->toFront(true);
  popup_selector_->toFront(true);
  dual_popup_selector_->toFront(true);
  popup_display_1_->toFront(true);
  popup_display_2_->toFront(true);
  download_section_->toFront(true);

  update_check_section_ = std::make_unique<UpdateCheckSection>("update_check");
  addSubSection(update_check_section_.get(), false);
  addChildComponent(update_check_section_.get());
  update_check_section_->setAlwaysOnTop(true);

  if (LoadSave::isExpired()) { 
    expired_section_ = std::make_unique<ExpiredSection>("expired");
    addSubSection(expired_section_.get());
    expired_section_->setAlwaysOnTop(true);
  }

#if NDEBUG && !NO_AUTH
  bool authenticated = LoadSave::authenticated();
  bool work_offline = LoadSave::shouldWorkOffline();
  authentication_ = std::make_unique<AuthenticationSection>(&auth_);
  authentication_->addListener(this);
  addSubSection(authentication_.get(), false);
  addChildComponent(authentication_.get());
  authentication_->setVisible(!authenticated && !work_offline);
  authentication_->init();
  if (!work_offline)
    authentication_->create();
#endif

  setAllValues(synth_data->controls);
  setOpaque(true);
  setSkinValues(default_skin, true);


  static std::atomic<bool> checked_release { false };
  if (LoadSave::shouldCheckForUpdates() && !LoadSave::shouldWorkOffline() && !checked_release.exchange(true))
    update_check_section_->startCheck(false);
  hover_tooltips_ = std::make_unique<AurixonTooltips>(*this);

  open_gl_context_.setContinuousRepainting(false);
  open_gl_context_.setOpenGLVersionRequired(OpenGLContext::openGL3_2);
  open_gl_context_.setRenderer(this);
  open_gl_context_.setComponentPaintingEnabled(false);
  open_gl_context_.attachTo(*this);
}

FullInterface::FullInterface() : SynthSection("EMPTY"), open_gl_(open_gl_context_) {
  Skin default_skin;
  setSkinValues(default_skin, true);

  open_gl_context_.setContinuousRepainting(true);
  open_gl_context_.setOpenGLVersionRequired(OpenGLContext::openGL3_2);
  open_gl_context_.setRenderer(this);
  open_gl_context_.setComponentPaintingEnabled(false);
  open_gl_context_.attachTo(*this);

  reset();
  setOpaque(true);
}

FullInterface::~FullInterface() {
  stopTimer();
  open_gl_context_.detach();
  open_gl_context_.setRenderer(nullptr);
}

void FullInterface::paintBackground(Graphics& g) {
  g.fillAll(findColour(Skin::kBackground, true));
  paintChildrenShadows(g);

  if (effects_interface_ == nullptr)
    return;

  int padding = getPadding();
  int bar_width = 6 * padding;
  g.setColour(header_->findColour(Skin::kBody, true));
  int y = header_->getBottom();
  int height = keyboard_interface_->getY() - y;
  int x1 = extra_mod_section_->getRight() + padding;
  g.fillRect(x1, y, bar_width, height);

  if (synthesis_interface_) {
    int x2 = synthesis_interface_->getRight() + padding;
    g.fillRect(x2, y, bar_width, height);
  }

  paintKnobShadows(g);
  paintChildrenBackgrounds(g);
}

void FullInterface::copySkinValues(const Skin& skin) {
  ScopedLock open_gl_lock(open_gl_critical_section_);
  skin.copyValuesToLookAndFeel(DefaultLookAndFeel::instance());
  setSkinValues(skin, true);
}

void FullInterface::reloadSkin(const Skin& skin) {
  copySkinValues(skin);
  Rectangle<int> bounds = getBounds();
  setBounds(0, 0, bounds.getWidth() / 4, bounds.getHeight() / 4);
  setBounds(bounds);
}

void FullInterface::dataDirectoryChanged() {
  preset_browser_->invalidateLibrary();
}

void FullInterface::noDownloadNeeded() { }

void FullInterface::checkForUpdates() {
  if (update_check_section_)
    update_check_section_->startCheck(true);
}

void FullInterface::loggedIn() { }

void FullInterface::repaintChildBackground(SynthSection* child) {
  if (!background_image_.isValid() || setting_all_values_)
    return; 

  if (synthesis_interface_ && synthesis_interface_->isParentOf(child)) {
    repaintSynthesisSection();
    return;
  }

  if (effects_interface_ != nullptr && effects_interface_->isParentOf(child))
    child = effects_interface_.get();

  background_.lock();
  Graphics g(background_image_);
  paintChildBackground(g, child);
  background_.updateBackgroundImage(background_image_);
  background_.unlock();
}

void FullInterface::closePresetMenu() {
  if (preset_menu_ == nullptr)
    return;

  {
    ScopedLock lock(open_gl_critical_section_);
    if (!preset_menu_->isVisible())
      return;
    preset_menu_->setVisible(false);
  }

}

void FullInterface::repaintSynthesisSection() {
  if (synthesis_interface_ == nullptr || !synthesis_interface_->isVisible() || !background_image_.isValid())
    return;

  background_.lock();
  Graphics g(background_image_);
  int padding = findValue(Skin::kPadding);
  g.setColour(findColour(Skin::kBackground, true));
  g.fillRect(synthesis_interface_->getBounds().expanded(padding));
  paintChildShadow(g, synthesis_interface_.get());
  paintChildBackground(g, synthesis_interface_.get());

  background_.updateBackgroundImage(background_image_);
  background_.unlock();
}

void FullInterface::repaintOpenGlBackground(OpenGlComponent* component) {
  if (!background_image_.isValid())
    return;

  background_.lock();
  Graphics g(background_image_);
  paintOpenGlBackground(g, component);
  background_.updateBackgroundImage(background_image_);
  background_.unlock();
}

void FullInterface::renderOpenGlComponents(OpenGlWrapper& open_gl, bool animate) {
  const bool modal_open = (save_section_ && save_section_->isVisible()) ||
                          (delete_section_ && delete_section_->isVisible()) ||
                          (about_section_ && about_section_->isVisible()) ||
                          (update_check_section_ && update_check_section_->isVisible());
  const bool browser_open = (preset_browser_ && preset_browser_->isVisible()) ||
                            (preset_browser_legacy_ && preset_browser_legacy_->isVisible()) ||
                            (popup_browser_ && popup_browser_->isVisible());
  int index = 0;
  for (auto& sub_section : sub_sections_) {
    if (sub_section->isVisible() && !sub_section->isAlwaysOnTop() &&
        (sub_section != modulation_manager_.get() || (!modal_open && !browser_open))) {
      const auto* section = sub_section;
      const bool main_panel = section == synthesis_interface_.get() || section == effects_interface_.get() ||
                              section == modulation_matrix_.get() || section == master_controls_interface_.get();
      const float previous = open_gl.opacity;
      if (animate && main_panel) {
        const float time = float(Time::getMillisecondCounterHiRes() - last_tab_change_ms_.load());
        const float remaining = 1.0f - jlimit(0.0f, 1.0f, time / 140.0f);
        open_gl.opacity *= 1.0f - 0.21f * remaining * remaining;
      }
      sub_section->renderOpenGlComponents(open_gl, animate);
      open_gl.opacity = previous;
    }
    index++;
  }

  index = 0;
  for (auto& open_gl_component : open_gl_components_) {
    if (open_gl_component->isVisible() && !open_gl_component->isAlwaysOnTop()) {
      open_gl_component->render(open_gl, animate);
    }
    index++;
  }

  // Live destination meters belong above controls and below menus and tooltips.
  if (modulation_manager_ && !modal_open && !browser_open)
    modulation_manager_->renderMeters(open_gl, animate);

  for (auto& sub_section : sub_sections_) {
    if (sub_section->isVisible() && sub_section->isAlwaysOnTop()) {
      sub_section->renderOpenGlComponents(open_gl, animate);
    }
  }

  index = 0;
  for (auto& open_gl_component : open_gl_components_) {
    if (open_gl_component->isVisible() && open_gl_component->isAlwaysOnTop()) {
      open_gl_component->render(open_gl, animate);
    }
    index++;
  }

}

void FullInterface::redoBackground() {
  int width = std::ceil(display_scale_ * getWidth());
  int height = std::ceil(display_scale_ * getHeight());
  if (width < vital::kMinWindowWidth || height < vital::kMinWindowHeight)
    return;

  ScopedLock open_gl_lock(open_gl_critical_section_);

  background_.lock();
  background_image_ = Image(Image::RGB, width, height, true);
  Graphics g(background_image_);
  paintBackground(g);
  background_.updateBackgroundImage(background_image_);
  background_.unlock();
}

void FullInterface::checkShouldReposition(bool resize) {
  float old_scale = display_scale_;
  int old_pixel_multiple = pixel_multiple_;
  display_scale_ = getDisplayScale();
  pixel_multiple_ = std::max<int>(1, display_scale_);

  if (resize && (old_scale != display_scale_ || old_pixel_multiple != pixel_multiple_))
    resized();
}

void FullInterface::resized() {
  checkShouldReposition(false);

  width_ = getWidth();
  if (!enable_redo_background_)
    return;

  resized_width_ = width_;

  ScopedLock lock(open_gl_critical_section_);
  static constexpr int kTopHeight = 48;

  if (effects_interface_ == nullptr)
    return;

  int left = 0;
  int top = 0;
  int width = std::ceil(getWidth() * display_scale_);
  int height = std::ceil(getHeight() * display_scale_);
  Rectangle<int> bounds(0, 0, width, height);

  float width_ratio = getWidth() / (1.0f * vital::kDefaultWindowWidth);
  float ratio = width_ratio * display_scale_;
  float height_ratio = getHeight() / (1.0f * vital::kDefaultWindowHeight);
  if (width_ratio > height_ratio + 1.0f / vital::kDefaultWindowHeight) {
    ratio = height_ratio;
    width = height_ratio * vital::kDefaultWindowWidth * display_scale_;
    left = (getWidth() - width) / 2;
  }
  if (height_ratio > width_ratio + 1.0f / vital::kDefaultWindowHeight) {
    ratio = width_ratio;
    height = ratio * vital::kDefaultWindowHeight * display_scale_;
    top = (getHeight() - height) / 2;
  }

  setSizeRatio(ratio);

  if (expired_section_)
    expired_section_->setBounds(bounds);

  if (authentication_)
    authentication_->setBounds(bounds);

  popup_browser_->setBounds(bounds);
  preset_menu_->setBounds(bounds);

  int padding = getPadding();
  int voice_padding = findValue(Skin::kLargePadding);
  int mod_button_width = findValue(Skin::kModulationButtonWidth);
  // Each macro row is two plates: the knob and its caption on the left, the
  // modulation drop target on the right, split by a thin gutter. The reference
  // layout splits its column 56.3 / 4.5 / 39.2, and the left plate keeps the
  // 89 px it already measures here, which puts the column at 158 px -- 2.08x
  // the scaled modulation button width (76 px). The wheel strip below shares
  // this width.
  int extra_mod_width = (int)(mod_button_width * 2.079f);
  int main_x = left + extra_mod_width + 2 * voice_padding;
  int top_height = kTopHeight * ratio;

  int knob_section_height = getKnobSectionHeight();
  int keyboard_section_height = knob_section_height * 0.7f;
  int voice_height = height - top_height - keyboard_section_height;

  int section_one_width = 350 * ratio;
  int section_two_width = section_one_width;
  int audio_width = section_one_width + section_two_width + padding;
  int modulation_width = width - audio_width - extra_mod_width - 4 * voice_padding;

  // The badge is gone, so the tab strip starts at the window's own margin
  // instead of after a logo that no longer exists. Vital's tabs begin a padding
  // in from the edge; with the logo removed the old offset left a dead gutter
  // the width of a macro button.
  header_->setTabOffset(voice_padding);
  header_->setBounds(left, top, width, top_height);
  Rectangle<int> main_bounds(main_x, top + top_height, audio_width, voice_height);

  if (synthesis_interface_)
    synthesis_interface_->setBounds(main_bounds);
  effects_interface_->setBounds(main_bounds.withRight(main_bounds.getRight() + voice_padding));
  modulation_matrix_->setBounds(main_bounds);
  int modulation_height = voice_height - knob_section_height - padding;
  modulation_interface_->setBounds(main_bounds.getRight() + voice_padding,
                                   main_bounds.getY(), modulation_width, modulation_height);

  int voice_y = top + height - knob_section_height - keyboard_section_height;

  int portamento_width = 4 * (int)findValue(Skin::kModulationButtonWidth);
  int portamento_x = modulation_interface_->getRight() - portamento_width;
  portamento_section_->setBounds(portamento_x, voice_y, portamento_width, knob_section_height);

  int voice_width = modulation_interface_->getWidth() - portamento_width - padding;
  voice_section_->setBounds(modulation_interface_->getX(), voice_y, voice_width, knob_section_height);

  bend_section_->setBounds(left + voice_padding, top + height - knob_section_height - padding,
                           extra_mod_width, knob_section_height);

  int extra_mod_height = height - top_height - knob_section_height - padding - 1;
  extra_mod_section_->setBounds(left + voice_padding, top + top_height, extra_mod_width, extra_mod_height);

  int keyboard_height = keyboard_section_height - voice_padding - padding;
  // The keys start at the right edge of the wheel panel, not under it. Vital
  // 1.6.4 does run them underneath because its panel is part of the cached
  // background image, which sits behind every OpenGL layer -- but this build
  // draws the keys in OpenGL too, so a key that reaches into the panel punches
  // through it. One black key was showing in the gutter between the two wheels.
  int keyboard_x = left + voice_padding + extra_mod_width;
  int keyboard_width = modulation_interface_->getRight() - keyboard_x;
  keyboard_interface_->setBounds(keyboard_x, top + height - keyboard_height - padding, keyboard_width, keyboard_height);

  about_section_->setBounds(bounds);
  rack_card_selector_->setBounds(bounds);
  update_check_section_->setBounds(bounds);
  save_section_->setBounds(bounds);
  delete_section_->setBounds(bounds);
  download_section_->setBounds(bounds);

  Rectangle<int> browse_bounds(main_bounds.getX(), main_bounds.getY(),
                               width - main_bounds.getX(), main_bounds.getHeight());
  preset_browser_->setBounds(browse_bounds);
  preset_browser_legacy_->setBounds(browse_bounds);
  bank_exporter_->setBounds(browse_bounds);
  SynthSection::resized();

  modulation_manager_->setBounds(bounds);
  
  for (int i = 0; i < vital::kNumOscillators; ++i) {
    if (wavetable_edits_[i])
      wavetable_edits_[i]->setBounds(left, 0, width, height);
  }

  if (synthesis_interface_) {
    for (int i = 0; i < vital::kNumOscillators; ++i)
      master_controls_interface_->setOscillatorBounds(i, synthesis_interface_->getOscillatorBounds(i));
  }
  master_controls_interface_->setBounds(main_bounds);

  if (full_screen_section_) {
    Rectangle<float> relative = synthesis_interface_->getOscillatorSection(0)->getWavetableRelativeBounds();
    int total_width = getWidth() / relative.getWidth();
    full_screen_section_->setBounds(-total_width * relative.getX(), 0, total_width, getHeight());
  }

  if (getWidth() && getHeight())
    redoBackground();
}

void FullInterface::setOscilloscopeMemory(const vital::poly_float* memory) {
  if (header_)
    header_->setOscilloscopeMemory(memory);
  if (master_controls_interface_)
    master_controls_interface_->setOscilloscopeMemory(memory);
}

void FullInterface::setAudioMemory(const vital::StereoMemory* memory) {
  if (header_)
    header_->setAudioMemory(memory);
  if (master_controls_interface_)
    master_controls_interface_->setAudioMemory(memory);
}

void FullInterface::createModulationSliders(const vital::output_map& mono_modulations,
                                            const vital::output_map& poly_modulations) {
  std::map<std::string, SynthSlider*> all_sliders = getAllSliders();
  std::map<std::string, SynthSlider*> modulatable_sliders;

  for (auto& destination : mono_modulations) {
    if (all_sliders.count(destination.first))
      modulatable_sliders[destination.first] = all_sliders[destination.first];
  }

  modulation_manager_ = std::make_unique<ModulationManager>(getAllModulationButtons(),
                                                            modulatable_sliders, mono_modulations, poly_modulations);
  modulation_manager_->setOpaque(false);
  addSubSection(modulation_manager_.get());
}

void FullInterface::animate(bool animate) {
  animate_ = animate;
  SynthSection::animate(animate);
}

void FullInterface::reset() {
  ScopedLock lock(open_gl_critical_section_);

  if (modulation_interface_)
    modulation_interface_->reset();

  setting_all_values_ = true;
  SynthSection::reset();
  modulationChanged();
  if (effects_interface_ && effects_interface_->isVisible())
    effects_interface_->redoBackgroundImage();

  setWavetableNames();
  setting_all_values_ = false;
  repaintSynthesisSection();
}

void FullInterface::setAllValues(vital::control_map& controls) {
  ScopedLock lock(open_gl_critical_section_);
  setting_all_values_ = true;
  SynthSection::setAllValues(controls);
  setting_all_values_ = false;
  if (effects_interface_ && effects_interface_->isShowing())
    repaintChildBackground(effects_interface_.get());
}

void FullInterface::setWavetableNames() {
  for (int i = 0; i < vital::kNumOscillators; ++i) {
    if (wavetable_edits_[i])
      synthesis_interface_->setWavetableName(i, wavetable_edits_[i]->getName());
  }
}

void FullInterface::startDownload() { }

void FullInterface::newOpenGLContextCreated() {
  open_gl_context_.setSwapInterval(1);
  double version_supported = OpenGLShaderProgram::getLanguageVersion();
  unsupported_ = version_supported < kMinOpenGlVersion;
  if (unsupported_) {
    NativeMessageBox::showMessageBoxAsync(AlertWindow::WarningIcon, "Unsupported OpenGl Version",
                                          String("Vial requires OpenGL version: ") + String(kMinOpenGlVersion) +
                                          String("\nSupported version: ") + String(version_supported));
    return;
  }

  shaders_ = std::make_unique<Shaders>(open_gl_context_);
  open_gl_.shaders = shaders_.get();
  open_gl_.display_scale = display_scale_;
  last_render_scale_ = display_scale_;

  background_.init(open_gl_);
  initOpenGlComponents(open_gl_);
}

void FullInterface::renderOpenGL() {
  if (unsupported_)
    return;

  float render_scale = open_gl_.context.getRenderingScale();
  if (render_scale != last_render_scale_) {
    last_render_scale_ = render_scale;
    MessageManager::callAsync([=] { checkShouldReposition(true); });
  }

  ScopedLock lock(open_gl_critical_section_);
  open_gl_.display_scale = display_scale_;
  background_.render(open_gl_);
  renderOpenGlComponents(open_gl_, animate_);

}

void FullInterface::openGLContextClosing() {
  if (unsupported_)
    return;

  background_.destroy(open_gl_);
  destroyOpenGlComponents(open_gl_);
  open_gl_.shaders = nullptr;
  shaders_ = nullptr;
}

bool FullInterface::keyStateChanged(bool is_key_down) {
  static const int kQwertyKeys[kQwertyKeyCount] = {
    'A', 'W', 'S', 'E', 'D', 'F', 'T', 'G', 'Y', 'H', 'U', 'J', 'K', 'O', 'L', 'P', ';'
  };

  // Inside a plugin the host owns the computer keyboard. Reading QWERTY keys
  // here fights the DAW for every shortcut and leaves notes stuck whenever the
  // host swallows a key-up, so QWERTY performance is standalone-only.
  if (!JUCEApplicationBase::isStandaloneApp())
    return false;

  if (keyboard_state_ == nullptr)
    return false;

  // A focused text field owns the keyboard; typing a preset name must not play notes.
  Component* focused = Component::getCurrentlyFocusedComponent();
  if (dynamic_cast<TextEditor*>(focused) != nullptr)
    return false;

  bool handled = false;

  // z / x shift the computer keyboard down and up an octave, one step per press.
  if (pollQwertyOctave())
    handled = true;

  for (int i = 0; i < kQwertyKeyCount; ++i) {
    bool down = KeyPress::isKeyCurrentlyDown(kQwertyKeys[i]);
    if (down == qwerty_down_[i])
      continue;

    qwerty_down_[i] = down;
    int note = getQwertyNote(i);
    if (down)
      keyboard_state_->noteOn(kQwertyMidiChannel, note, 1.0f);
    else
      keyboard_state_->noteOff(kQwertyMidiChannel, note, 0.0f);
    handled = true;
  }

  return handled;
}

int FullInterface::getQwertyNote(int index) const {
  return vital::utils::iclamp(kQwertyBaseNote + qwerty_octave_ * vital::kNotesPerOctave + index,
                              0, vital::kMidiSize - 1);
}

void FullInterface::releaseQwertyNotes() {
  if (keyboard_state_ == nullptr)
    return;

  for (int i = 0; i < kQwertyKeyCount; ++i) {
    if (!qwerty_down_[i])
      continue;
    keyboard_state_->noteOff(kQwertyMidiChannel, getQwertyNote(i), 0.0f);
    qwerty_down_[i] = false;
  }
}

void FullInterface::timerCallback() {
  if (!isShowing())
    return;

  // Animation and live modulation need regular frames, even without input.
  if (animate_)
    open_gl_context_.triggerRepaint();

  if (++focus_poll_tick_ < 15)
    return;
  focus_poll_tick_ = 0;
  if (keyboard_state_ == nullptr)
    return;

  // The whole tick exists to service QWERTY performance and to pull focus back
  // for it. In a plugin the host owns the keyboard, so forcing focus four times
  // a second steals the DAW's keystrokes.
  if (!JUCEApplicationBase::isStandaloneApp())
    return;

  Component* top = getTopLevelComponent();
  if (top == nullptr || top->getPeer() == nullptr || !top->getPeer()->isFocused())
    return;

  // A host can swallow the key-up for z or x while it has the keyboard, which
  // left the octave flag latched and made the next press do nothing. Reading the
  // physical key back every tick keeps the flags honest.
  pollQwertyOctave();

  // A key released while another window had the keyboard never reports its own
  // key up, so clear anything that is no longer physically held.
  for (int i = 0; i < kQwertyKeyCount; ++i) {
    static const int kQwertyKeys[kQwertyKeyCount] = {
      'A', 'W', 'S', 'E', 'D', 'F', 'T', 'G', 'Y', 'H', 'U', 'J', 'K', 'O', 'L', 'P', ';'
    };
    if (qwerty_down_[i] && !KeyPress::isKeyCurrentlyDown(kQwertyKeys[i])) {
      keyboard_state_->noteOff(kQwertyMidiChannel, getQwertyNote(i), 0.0f);
      qwerty_down_[i] = false;
    }
  }

  Component* focused = Component::getCurrentlyFocusedComponent();
  if (focused == nullptr || !isParentOf(focused))
    grabKeyboardFocus();
}

bool FullInterface::pollQwertyOctave() {
  bool handled = false;

  bool octave_down = KeyPress::isKeyCurrentlyDown('Z');
  if (octave_down != qwerty_octave_down_) {
    qwerty_octave_down_ = octave_down;
    if (octave_down)
      shiftQwertyOctave(-1);
    handled = true;
  }

  bool octave_up = KeyPress::isKeyCurrentlyDown('X');
  if (octave_up != qwerty_octave_up_) {
    qwerty_octave_up_ = octave_up;
    if (octave_up)
      shiftQwertyOctave(1);
    handled = true;
  }

  return handled;
}

void FullInterface::shiftQwertyOctave(int octaves) {
  // Release everything first: the held keys are about to point at new notes.
  releaseQwertyNotes();
  qwerty_octave_ = vital::utils::iclamp(qwerty_octave_ + octaves, -3, 3);
}

void FullInterface::showAboutSection() {
  ScopedLock lock(open_gl_critical_section_);
  about_section_->setVisible(true);
}

void FullInterface::deleteRequested(File preset) {
  delete_section_->setFileToDelete(preset);
  delete_section_->setVisible(true);
}

void FullInterface::tabSelected(int index) {
  ScopedLock lock(open_gl_critical_section_);
  last_tab_change_ms_ = Time::getMillisecondCounterHiRes();
  bool make_visible = !preset_browser_->isVisible() && !preset_browser_legacy_->isVisible() &&
                      !bank_exporter_->isVisible();

  if (synthesis_interface_)
    synthesis_interface_->setVisible(index == 0 && make_visible);

  effects_interface_->setVisible(index == 1 && make_visible);
  modulation_matrix_->setVisible(index == 2 && make_visible);
  master_controls_interface_->setVisible(index == 3 && make_visible);
  modulation_manager_->setModulationAmounts();
  modulation_manager_->resized();
  modulation_manager_->setVisibleMeterBounds();
  modulation_manager_->hideUnusedHoverModulations();
  redoBackground();
}

void FullInterface::clearTemporaryTab(int current_tab) {
  ScopedLock lock(open_gl_critical_section_);
  preset_browser_->setVisible(false);
  preset_browser_legacy_->setVisible(false);
  header_->setLegacyButtonState(false);
  bank_exporter_->setVisible(false);
  modulation_interface_->setVisible(true);
  portamento_section_->setVisible(true);
  voice_section_->setVisible(true);
  tabSelected(current_tab);
}

void FullInterface::setPresetBrowserVisibility(bool visible, int current_tab) {
  ScopedLock lock(open_gl_critical_section_);
  preset_browser_->setVisible(visible);
  if (visible)
    preset_browser_legacy_->setVisible(false);
  modulation_interface_->setVisible(!visible);
  portamento_section_->setVisible(!visible);
  voice_section_->setVisible(!visible);
  synthesis_interface_->setVisible(!visible);

  if (visible) {
    tabSelected(-1);
    bank_exporter_->setVisible(false);
    preset_browser_->repaintBackground();
    preset_browser_->grabKeyboardFocus();
    header_->setTemporaryTab("PRESET BROWSER");
    header_->setLegacyButtonState(false);
  }
  else {
    tabSelected(current_tab);
    header_->setTemporaryTab("");
  }
}

void FullInterface::setLegacyPresetBrowserVisibility(bool visible, int current_tab) {
  ScopedLock lock(open_gl_critical_section_);
  preset_browser_legacy_->setVisible(visible);
  if (visible)
    preset_browser_->setVisible(false);
  modulation_interface_->setVisible(!visible);
  portamento_section_->setVisible(!visible);
  voice_section_->setVisible(!visible);
  synthesis_interface_->setVisible(!visible);

  if (visible) {
    tabSelected(-1);
    bank_exporter_->setVisible(false);
    preset_browser_legacy_->repaintBackground();
    preset_browser_legacy_->grabKeyboardFocus();
    header_->setTemporaryTab("LEGACY PRESETS");
  }
  else {
    tabSelected(current_tab);
    header_->setTemporaryTab("");
    header_->setLegacyButtonState(false);
  }
}

void FullInterface::setBankExporterVisibility(bool visible, int current_tab) {
  ScopedLock lock(open_gl_critical_section_);
  bank_exporter_->setVisible(visible);
  modulation_interface_->setVisible(!visible);
  portamento_section_->setVisible(!visible);
  voice_section_->setVisible(!visible);
  synthesis_interface_->setVisible(!visible);

  if (visible) {
    tabSelected(-1);
    preset_browser_->setVisible(false);
    preset_browser_legacy_->setVisible(false);
    header_->setLegacyButtonState(false);
    bank_exporter_->repaintBackground();
    header_->setTemporaryTab("EXPORT BANK");
  }
  else {
    tabSelected(current_tab);
    header_->setTemporaryTab("");
  }
}

void FullInterface::bankImported() {
  preset_browser_->invalidateLibrary();
}

void FullInterface::effectsMoved() {
  modulation_manager_->setVisibleMeterBounds();
}

void FullInterface::modulationsScrolled() {
  modulation_manager_->setVisibleMeterBounds();
}

void FullInterface::setFocus() {
  if (authentication_ && authentication_->isShowing())
    authentication_->setFocus();
  else if (synthesis_interface_ && synthesis_interface_->isShowing())
    synthesis_interface_->setFocus();
}

void FullInterface::notifyChange() {
  if (header_)
    header_->notifyChange();
}

void FullInterface::notifyFresh() {
  if (header_)
    header_->notifyFresh();
}

void FullInterface::externalPresetLoaded(const File& preset) {
  if (preset_browser_)
    preset_browser_->externalPresetLoaded(preset);
  if (preset_browser_legacy_)
    preset_browser_legacy_->externalPresetLoaded(preset);
}

void FullInterface::showFullScreenSection(SynthSection* full_screen) {
  ScopedLock lock(open_gl_critical_section_);
  full_screen_section_ = full_screen;

  if (full_screen_section_) {
    addSubSection(full_screen_section_);
    full_screen_section_->setBounds(getLocalBounds());
  }

  for (int i = 0; i < vital::kNumOscillators; ++i)
    wavetable_edits_[i]->setVisible(false);

  bool show_rest = full_screen == nullptr;
  header_->setVisible(show_rest);
  synthesis_interface_->setVisible(show_rest);
  modulation_interface_->setVisible(show_rest);
  keyboard_interface_->setVisible(show_rest);
  extra_mod_section_->setVisible(show_rest);
  modulation_manager_->setVisible(show_rest);
  voice_section_->setVisible(show_rest);
  bend_section_->setVisible(show_rest);
  portamento_section_->setVisible(show_rest);
  redoBackground();
}

void FullInterface::showWavetableEditSection(int index) {
  if (!wavetableEditorsInitialized())
    return;

  ScopedLock lock(open_gl_critical_section_);
  for (int i = 0; i < vital::kNumOscillators; ++i)
    wavetable_edits_[i]->setVisible(i == index);

  bool show_rest = index < 0;
  header_->setVisible(show_rest);
  synthesis_interface_->setVisible(show_rest);
  modulation_interface_->setVisible(show_rest);
  keyboard_interface_->setVisible(show_rest);
  extra_mod_section_->setVisible(show_rest);
  modulation_manager_->setVisible(show_rest);
  voice_section_->setVisible(show_rest);
  bend_section_->setVisible(show_rest);
  portamento_section_->setVisible(show_rest);
  redoBackground();
}

std::string FullInterface::getLastBrowsedWavetable(int index) {
  return wavetable_edits_[index]->getLastBrowsedWavetable();
}

std::string FullInterface::getWavetableName(int index) {
  return wavetable_edits_[index]->getName();
}

std::string FullInterface::getSignedInName() {
  if (authentication_ == nullptr || !auth_.loggedIn())
    return "";
  
  return authentication_->getSignedInName();
}

void FullInterface::signOut() {
  if (authentication_)
    authentication_->signOut();
}

void FullInterface::signIn() {
  if (authentication_) {
    authentication_->create();
    authentication_->setVisible(true);
  }
}

void FullInterface::hideWavetableEditSection() {
  showWavetableEditSection(-1);
}

void FullInterface::loadWavetableFile(int index, const File& wavetable) {
  if (wavetable_edits_[index])
    wavetable_edits_[index]->loadFile(wavetable);
}

void FullInterface::loadWavetable(int index, json& wavetable_data) {
  if (wavetable_edits_[index])
    wavetable_edits_[index]->loadWavetable(wavetable_data);
}

void FullInterface::loadDefaultWavetable(int index) {
  if (wavetable_edits_[index])
    wavetable_edits_[index]->loadDefaultWavetable();
}

void FullInterface::resynthesizeToWavetable(int index) {
  if (wavetable_edits_[index])
    wavetable_edits_[index]->resynthesizeToWavetable();
}

void FullInterface::saveWavetable(int index) {
  save_section_->setIsPreset(false);
  save_section_->setSaveBounds();
  save_section_->setFileExtension(vital::kWavetableExtension);
  save_section_->setFileType("Wavetable");
  File destination = LoadSave::getUserWavetableDirectory();
  if (!destination.exists())
    destination.createDirectory();
  save_section_->setDirectory(destination);
  save_section_->setFileData(getWavetableJson(index));
  save_section_->setVisible(true);
}

void FullInterface::saveAsset(const String& type, const String& name, const String& extension, const File& folder,
                              std::function<Result(const File&, const String&)> writer) {
  save_section_->setIsPreset(false);
  save_section_->setFileType(type);
  save_section_->setFileExtension(extension);
  save_section_->setDirectory(folder);
  save_section_->setAssetWriter(name, std::move(writer));
  save_section_->setVisible(true);
}

void FullInterface::saveLfo(const json& data) {
  save_section_->setIsPreset(false);
  save_section_->setFileExtension(vital::kLfoExtension);
  save_section_->setFileType("LFO");
  save_section_->setDirectory(LoadSave::getUserLfoDirectory());
  save_section_->setFileData(data);
  save_section_->setVisible(true);
}

json FullInterface::getWavetableJson(int index) {
  if (wavetable_edits_[index])
    return wavetable_edits_[index]->getWavetableJson();
  return json();
}

bool FullInterface::loadAudioAsWavetable(int index, const String& name, InputStream* audio_stream,
                                         WavetableCreator::AudioFileLoadStyle style) {
  if (wavetable_edits_[index])
    return wavetable_edits_[index]->loadAudioAsWavetable(name, audio_stream, style);

  delete audio_stream;
  return true;
}

void FullInterface::showRackMenu(String title, const PopupItems& items, std::function<void(int)> callback) {
  rack_card_selector_->open(std::move(title), items, std::move(callback));
  open_gl_context_.triggerRepaint();
}

void FullInterface::popupBrowser(SynthSection* owner, Rectangle<int> bounds, std::vector<File> directories,
                                 String extensions, std::string passthrough_name,
                                 std::string additional_folders_name) {
  popup_browser_->setIgnoreBounds(getLocalArea(owner, owner->getLocalBounds()));
  auto popup_bounds = getLocalArea(owner, bounds);
  if (passthrough_name == "Soundfonts") {
    const auto available = getLocalBounds().reduced(getPadding());
    popup_bounds.setSize(jmin(popup_bounds.getWidth(), available.getWidth()),
                         jmin(popup_bounds.getHeight(), available.getHeight()));
    popup_bounds = popup_bounds.constrainedWithin(available);
  }
  popup_browser_->setBrowserBounds(popup_bounds);
  popup_browser_->setVisible(true);
  popup_browser_->grabKeyboardFocus();
  popup_browser_->setOwner(owner);
  popup_browser_->loadPresets(directories, extensions, passthrough_name, additional_folders_name);
}

void FullInterface::popupBrowserUpdate(SynthSection* owner) {
  if (popup_browser_)
    popup_browser_->setOwner(owner);
}

void FullInterface::updateSoundFontPrograms(SynthSection* owner, const File& file,
                                             const StringArray& programs, int selected) {
  PopupItems items;
  for (int i = 0; i < int(programs.size()); ++i)
    items.addItem(i, programs[i].toStdString(), i == selected);
  popup_browser_->setProgramChoices(owner, file, items);
}

void FullInterface::popupPresetMenu(Component* source, Point<int> position, bool legacy) {
  Rectangle<int> bounds(0, 0, std::ceil(display_scale_ * getWidth()),
                        std::ceil(display_scale_ * getHeight()));

  // The header's preset name is drawn on the GL layer above every section, so a
  // menu that opens over it shows the name burned through the panel. Drop the
  // menu under the header instead.
  Point<int> local = getLocalPoint(source, position);
  int header_bottom = 0;
  if (header_ != nullptr)
    header_bottom = header_->getBottom();

  local.x = static_cast<int>(std::round(local.x * display_scale_));
  local.y = static_cast<int>(std::round(local.y * display_scale_));
  local.y = std::max(local.y, static_cast<int>(std::round(header_bottom * display_scale_)));

  ScopedLock lock(open_gl_critical_section_);
  preset_menu_->setPosition(local, bounds);
  preset_menu_->showMenu(legacy);
  preset_menu_->setVisible(true);
  preset_menu_->toFront(true);
}

void FullInterface::popupSelector(Component* source, Point<int> position, const PopupItems& options,
                                  std::function<void(int)> callback, std::function<void()> cancel) {
  popup_selector_->setCallback(callback);
  popup_selector_->setCancelCallback(cancel);
  popup_selector_->showSelections(options);
  Rectangle<int> bounds(0, 0, std::ceil(display_scale_ * getWidth()), std::ceil(display_scale_ * getHeight()));
  popup_selector_->setPosition(getLocalPoint(source, position), bounds);
  popup_selector_->setVisible(true);
  auto target = popup_selector_->getBounds();
  popup_selector_->setBounds(target.translated(0, 7));
  Desktop::getInstance().getAnimator().animateComponent(popup_selector_.get(), target, 1.0f, 130, false, 0.3, 1.0);
}

void FullInterface::dualPopupSelector(Component* source, Point<int> position, int width,
                                      const PopupItems& options, std::function<void(int)> callback) {
  dual_popup_selector_->setCallback(callback);
  dual_popup_selector_->showSelections(options);
  Rectangle<int> bounds(0, 0, std::ceil(display_scale_ * getWidth()), std::ceil(display_scale_ * getHeight()));
  dual_popup_selector_->setPosition(getLocalPoint(source, position), width, bounds);
  dual_popup_selector_->setVisible(true);
}

void FullInterface::popupDisplay(Component* source, const std::string& text,
                                 BubbleComponent::BubblePlacement placement, bool primary) {
  PopupDisplay* display = primary ? popup_display_1_.get() : popup_display_2_.get();
  display->setContent(text, getLocalArea(source, source->getLocalBounds()), placement);
  display->setVisible(true);
}

void FullInterface::hideDisplay(bool primary) {
  PopupDisplay* display = primary ? popup_display_1_.get() : popup_display_2_.get();
  if (display)
    display->setVisible(false);
}

void FullInterface::modulationChanged() {
  if (modulation_matrix_)
    modulation_matrix_->updateModulations();
  if (modulation_interface_)
    modulation_interface_->checkNumShown();
  if (modulation_manager_)
    modulation_manager_->reset();
}

void FullInterface::modulationValueChanged(int index) {
  if (modulation_matrix_)
    modulation_matrix_->updateModulationValue(index);
  if (modulation_manager_)
    modulation_manager_->setModulationAmounts();
}

void FullInterface::toggleOscillatorZoom(int index) {
  if (full_screen_section_)
    showFullScreenSection(nullptr);
  else
    showFullScreenSection(synthesis_interface_->getOscillatorSection(index));
}

void FullInterface::toggleFilter1Zoom() {
  if (full_screen_section_)
    showFullScreenSection(nullptr);
  else
    showFullScreenSection(synthesis_interface_->getFilterSection1());
}

void FullInterface::toggleFilter2Zoom() {
  if (full_screen_section_)
    showFullScreenSection(nullptr);
  else
    showFullScreenSection(synthesis_interface_->getFilterSection2());
}
