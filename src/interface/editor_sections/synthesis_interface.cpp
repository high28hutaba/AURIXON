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

#include "synthesis_interface.h"

#include "filter_section.h"
#include "full_interface.h"
#include "synth_gui_interface.h"
#include "note_section.h"
#include "oscillator_section.h"
#include "producers_module.h"
#include "rust_dsp.h"
#include "synth_oscillator.h"
#include "open_gl_image.h"
#include "sample_section.h"
#include "soundfont_section.h"

namespace {
  constexpr int kSamplerStart = vital::kNumOscillators;
  constexpr int kFilterStart = kSamplerStart + vital::kLegacyNumSamplers;
  constexpr int kArpSlot = kFilterStart + vital::kNumFilters;
  constexpr int kChordSlot = kArpSlot + 1;
  constexpr int kScaleSlot = kChordSlot + 1;
  constexpr int kSoundFontSlot = kScaleSlot + 1;
  constexpr int kExtraSamplerStart = kSoundFontSlot + vital::kNumSoundFonts;
  constexpr int kVoiceRackSize = kExtraSamplerStart + vital::kNumSamplers - vital::kLegacyNumSamplers;
  int samplerSlot(int index) {
    return index < vital::kLegacyNumSamplers ? kSamplerStart + index :
                                              kExtraSamplerStart + index - vital::kLegacyNumSamplers;
  }
  int displaySlot(int position) {
    if (position < kSamplerStart) return position;
    position -= kSamplerStart;
    if (position < vital::kNumSoundFonts) return kSoundFontSlot + position;
    position -= vital::kNumSoundFonts;
    if (position < vital::kNumSamplers) return samplerSlot(position);
    return kFilterStart + position - vital::kNumSamplers;
  }
}

class VoiceRackAddButton : public OpenGlToggleButton {
  public:
    VoiceRackAddButton() : OpenGlToggleButton("Add Voice Module") { }
    void mouseDown(const MouseEvent& e) override {
      if (e.mods.isPopupMenu()) {
        if (onShowRackActions)
          onShowRackActions();
        return;
      }
      OpenGlToggleButton::mouseDown(e);
    }
    std::function<void()> onShowRackActions;
};

class SynthesisContainer : public SynthSection {
  public:
    SynthesisContainer(String name) : SynthSection(name) { }
    void paintBackground(Graphics& g) override {
      g.fillAll(findColour(Skin::kBackground, true));
      paintChildrenShadows(g);
      paintChildrenBackgrounds(g);
    }
};

// The stock Viewport swallows wheel events when the child is shorter than the
// visible area. AURIXON always wants the wheel to reach the parent section so
// the mouse can keep scrolling after the pointer crosses a child.
class SynthesisViewport : public Viewport {
  public:
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel) override {
      // Scroll the synthesis view directly. The stock Viewport only reacts when
      // its own scrollbar state allows it, which silently drops the wheel here.
      if (wheel_callback_)
        wheel_callback_(wheel);
      else
        Viewport::mouseWheelMove(e, wheel);
    }

    void visibleAreaChanged(const Rectangle<int>& visible_area) override {
      Viewport::visibleAreaChanged(visible_area);
      if (scrolled_)
        scrolled_();
    }

    void setScrolledCallback(std::function<void()> scrolled) { scrolled_ = std::move(scrolled); }
    void setWheelCallback(std::function<void(const MouseWheelDetails&)> callback) {
      wheel_callback_ = std::move(callback);
    }

  private:
    std::function<void()> scrolled_;
    std::function<void(const MouseWheelDetails&)> wheel_callback_;
};

SynthesisInterface::SynthesisInterface(Authentication* auth,
                                       const vital::output_map& mono_modulations,
                                       const vital::output_map& poly_modulations) : SynthSection("synthesis"),
                                                                                   content_height_(0) {
  container_ = std::make_unique<SynthesisContainer>("synthesis_container");
  background_.setScissor(true);

  viewport_ = std::make_unique<SynthesisViewport>();
  addAndMakeVisible(viewport_.get());
  viewport_->setViewedComponent(container_.get(), false);
  viewport_->setScrollBarsShown(false, false, true, false);
  viewport_->setScrolledCallback([this]() {
    setScrollBarRange();
  });
  viewport_->setWheelCallback([this](const MouseWheelDetails& wheel) {
    int delta = (int)std::round(-wheel.deltaY * 240.0f);
    if (delta != 0)
      scrollBy(delta);
  });

  for (int i = 0; i < vital::kNumFilters; ++i) {
    filters_[i] = std::make_unique<FilterSection>(i + 1, mono_modulations, poly_modulations);
    container_->addSubSection(filters_[i].get());
    filters_[i]->addListener(this);
  }

  for (int i = 0; i < vital::kNumOscillators; ++i) {
    oscillators_[i] = std::make_unique<OscillatorSection>(auth, i, mono_modulations, poly_modulations);
    container_->addSubSection(oscillators_[i].get());
    oscillators_[i]->addListener(this);
  }

  for (int i = 0; i < vital::kNumSamplers; ++i) {
    samplers_[i] = std::make_unique<SampleSection>(i);
    container_->addSubSection(samplers_[i].get());
    samplers_[i]->addListener(this);
  }
  for (int i = 0; i < vital::kNumSoundFonts; ++i) {
    soundfonts_[i] = std::make_unique<SoundFontSection>(i);
    container_->addSubSection(soundfonts_[i].get());
    soundfonts_[i]->onDestinationChanged = [this, i](int destination) {
      for (auto& filter : filters_)
        filter->setSampleInput(vital::kNumSamplers + i,
            vital::constants::routesToVoiceFilter(destination, filter->voiceIndex()));
    };
  }

  arp_section_ = std::make_unique<ArpSection>();
  container_->addSubSection(arp_section_.get());

  chord_section_ = std::make_unique<ChordSection>();
  container_->addSubSection(chord_section_.get());

  scale_section_ = std::make_unique<ScaleSection>();
  container_->addSubSection(scale_section_.get());

  for (int slot = 0; slot < kVoiceRackSize; ++slot)
    moduleAt(slot)->addMouseListener(this, false);

  auto add_module = std::make_unique<VoiceRackAddButton>();
  add_module->onShowRackActions = [this] { showRemoveModule(); };
  add_module_ = std::move(add_module);
  add_module_->setUiButton(true);
  add_module_->setText("+  ADD MODULE");
  add_module_->onClick = [this] { showAddModule(); };
  addSubSection(container_.get(), false);
  addAndMakeVisible(add_module_.get());
  addOpenGlComponent(add_module_->getGlComponent());

  scroll_bar_ = std::make_unique<OpenGlScrollBar>();
  scroll_bar_->setShrinkLeft(true);
  addAndMakeVisible(scroll_bar_.get());
  addOpenGlComponent(scroll_bar_->getGlComponent());
  scroll_bar_->addListener(this);

  setOpaque(false);
}

SynthesisInterface::~SynthesisInterface() { }

void SynthesisInterface::paintBackground(Graphics& g) {
  Colour background = findColour(Skin::kBackground, true);
  g.setColour(background);
  g.fillRect(getLocalBounds().withRight(getWidth() - findValue(Skin::kLargePadding) / 2));

  redoBackgroundImage();
}

void SynthesisInterface::redoBackgroundImage() {
  ScopedLock lock(open_gl_critical_section_);
  if (container_->getWidth() <= 0 || container_->getHeight() <= 0)
    return;

  Colour background = findColour(Skin::kBackground, true);
  int mult = getPixelMultiple();
  int width = container_->getWidth() * mult;
  int height = container_->getHeight() * mult;
  // Linear filtering can sample one texel beyond the rack when the window is scaled.
  // Initialise that edge wherever the texture has power-of-two padding.
  width += width < vital::utils::nextPowerOfTwo(width);
  height += height < vital::utils::nextPowerOfTwo(height);
  Image background_image(Image::ARGB, width, height, true);

  Graphics background_graphics(background_image);
  background_graphics.addTransform(AffineTransform::scale(mult));
  background_graphics.fillAll(background);
  container_->paintBackground(background_graphics);
  background_.setOwnImage(background_image);
}

int SynthesisInterface::contentHeight() const {
  return content_height_;
}

void SynthesisInterface::resized() {
  ScopedLock lock(open_gl_critical_section_);
  if (getWidth() <= 0 || getHeight() <= 0)
    return;

  int large_padding = findValue(Skin::kLargePadding);
  int padding = getPadding();
  int shadow_width = getComponentShadowWidth();

  const int previous_scroll = viewport_->getViewPositionY();
  const int oscillator_margin = oscillators_[0]->findValue(Skin::kWidgetMargin);
  const int oscillator_height = jmax(1, 2 * (int)oscillators_[0]->getKnobSectionHeight() - oscillator_margin);
  const auto layout = aurixon_editor_voice_rack(getWidth(), getHeight(), padding, large_padding,
                                              shadow_width, oscillator_height);
  const auto bounds = [](AurixonEditorRect rect) {
    return Rectangle<int>(rect.x, rect.y, rect.width, rect.height);
  };
  viewport_->setBounds(bounds(layout.viewport));
  add_module_->setBounds(bounds(layout.add_module));

  int note_y = 0;
  for (int position = 0; position < kVoiceRackSize; ++position) {
    const int slot = displaySlot(position);
    SynthSection* module = moduleAt(slot);
    if (!modulePresent(slot))
      continue;
    const int factor = slot < kArpSlot ? 4 : slot < kScaleSlot ? 2 : 1;
    const int height = slot < kFilterStart || slot >= kSoundFontSlot ? oscillator_height :
                         std::max(1, factor * (int)module->getKnobSectionHeight());
    module->setBounds(0, note_y, layout.add_module.width, height);
    note_y += height + padding;
  }

  content_height_ = note_y;
  container_->setSize(viewport_->getWidth(), content_height_);

  scroll_bar_->setBounds(bounds(layout.scrollbar));
  scroll_bar_->setColor(findColour(Skin::kBodyText, true).withAlpha(0.45f));
  // The GL quad is registered with this section, so it lives in this section's
  // coordinate space and has to be placed here instead of in ScrollBar::resized.
  scroll_bar_->getGlComponent()->setBounds(scroll_bar_->getBounds());

  container_->setScrollWheelEnabled(false);

  int max_scroll = jmax(0, content_height_ - viewport_->getHeight());
  viewport_->setViewPosition(Point<int>(0, jlimit(0, max_scroll, previous_scroll)));

  setScrollBarRange();
  SynthSection::resized();

  // The background image holds every section frame and label, so it has to be
  // regenerated whenever the container geometry changes. Without this the
  // painted frames drift away from the live child bounds after a scroll or a
  // resize.
  if (last_background_width_ != container_->getWidth() ||
      last_background_height_ != container_->getHeight()) {
    last_background_width_ = container_->getWidth();
    last_background_height_ = container_->getHeight();
    redoBackgroundImage();
  }
}

void SynthesisInterface::setScrollBarRange() {
  if (scroll_bar_ == nullptr || viewport_ == nullptr)
    return;

  scroll_bar_->setRangeLimits(0.0, std::max(1, content_height_));
  scroll_bar_->setCurrentRange(viewport_->getViewPositionY(), viewport_->getHeight(), dontSendNotification);
}

void SynthesisInterface::scrollBarMoved(ScrollBar* scroll_bar, double range_start) {
  if (scroll_bar != scroll_bar_.get())
    return;

  viewport_->setViewPosition(Point<int>(0, (int)range_start));
}

void SynthesisInterface::mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel) {
  // deltaY is about 0.1 per notch on Windows, so 240 lands on roughly 24px a
  // notch. Reversed wheels report the sign already flipped by JUCE.
  int delta = (int)std::round(-wheel.deltaY * 240.0f);
  if (delta != 0)
    scrollBy(delta);
}

void SynthesisInterface::scrollBy(int delta) {
  int max_scroll = std::max(0, content_height_ - viewport_->getHeight());
  int target = jlimit(0, max_scroll, viewport_->getViewPositionY() + delta);
  viewport_->setViewPosition(Point<int>(0, target));
}

void SynthesisInterface::scrollToTop() {
  viewport_->setViewPosition(Point<int>(0, 0));
}

Rectangle<int> SynthesisInterface::getOscillatorBounds(int index) {
  Rectangle<int> bounds = oscillators_[index]->getBounds();
  Point<int> offset = viewport_->getViewPosition();
  return bounds.translated(viewport_->getX() - offset.x, viewport_->getY() - offset.y);
}

void SynthesisInterface::initOpenGlComponents(OpenGlWrapper& open_gl) {
  background_.init(open_gl);
  SynthSection::initOpenGlComponents(open_gl);
}

void SynthesisInterface::renderOpenGlComponents(OpenGlWrapper& open_gl, bool animate) {
  ScopedLock lock(open_gl_critical_section_);

  if (background_.getImageWidth() > 0 && container_->getWidth() > 0 && content_height_ > 0 &&
      viewport_->getHeight() > 0 &&
      OpenGlComponent::setViewPort(viewport_.get(), open_gl)) {
    // Clip the texture to the intersection of the rack content and the viewport.
    OpenGlComponent::setScissor(container_.get(), open_gl);
    float image_width = vital::utils::nextPowerOfTwo(background_.getImageWidth());
    float image_height = vital::utils::nextPowerOfTwo(background_.getImageHeight());
    int mult = getPixelMultiple();
    float width_ratio = image_width / (container_->getWidth() * mult);
    float height_ratio = image_height / (viewport_->getHeight() * mult);
    float y_offset = (2.0f * viewport_->getViewPositionY()) / viewport_->getHeight();

    background_.setTopLeft(-1.0f, 1.0f + y_offset);
    background_.setTopRight(-1.0f + 2.0f * width_ratio, 1.0f + y_offset);
    background_.setBottomLeft(-1.0f, 1.0f - 2.0f * height_ratio + y_offset);
    background_.setBottomRight(-1.0f + 2.0f * width_ratio, 1.0f - 2.0f * height_ratio + y_offset);

    background_.setColor(Colours::white);
    background_.drawImage(open_gl);
  }

  SynthSection::renderOpenGlComponents(open_gl, animate);
}

void SynthesisInterface::destroyOpenGlComponents(OpenGlWrapper& open_gl) {
  background_.destroy(open_gl);
  SynthSection::destroyOpenGlComponents(open_gl);
}

void SynthesisInterface::visibilityChanged() {
  if (isShowing()) {
    for (int i = 0; i < vital::kNumOscillators; ++i)
      oscillators_[i]->loadBrowserState();
  }
}

void SynthesisInterface::distortionTypeChanged(OscillatorSection* section, int distortion_type) {
  bool dependents[vital::kNumOscillators];
  for (int i = 0; i < vital::kNumOscillators; ++i)
    dependents[i] = false;

  int index = section->index();
  int last_index = index;
  while (!dependents[index]) {
    dependents[index] = true;
    last_index = index;
    int type = oscillators_[index]->getDistortion();
    if (vital::SynthOscillator::isFirstModulation(type))
      index = oscillators_[index]->getFirstModulationSource();
    else if (vital::SynthOscillator::isSecondModulation(type))
      index = vital::ProducersModule::getSecondModulationIndex(index);
    else
      return;
  }

  oscillators_[last_index]->resetOscillatorModulationDistortionType();
}

void SynthesisInterface::oscillatorDestinationChanged(OscillatorSection* section, int destination) {
  for (auto& filter : filters_)
    filter->setOscillatorInput(section->index(), vital::constants::routesToVoiceFilter(destination, filter->voiceIndex()));
}

bool SynthesisInterface::filterSerialInputSelected(FilterSection* section, int source) {
  const int destination = section->voiceIndex();
  vital::VoiceFilterRouting routing;
  for (int filter = 0; filter < vital::kNumFilters; ++filter) {
    for (int input = 0; input < vital::kNumFilters; ++input) {
      const bool replaced = (filter == source && input == destination) ||
                            (filter == destination && input == source);
      if (!replaced && filters_[filter]->hasFilterInput(input))
        routing.connect(filter, input);
    }
  }

  if (!routing.connect(destination, source))
    return false;
  filters_[source]->clearFilterInput(destination);
  return true;
}

void SynthesisInterface::oscInputToggled(FilterSection* section, int index, bool on) {
  oscillators_[index]->toggleFilterInput(section->voiceIndex(), on);
}

void SynthesisInterface::sampleInputToggled(FilterSection* section, int index, bool on) {
  if (index >= vital::kNumSamplers)
    soundfonts_[index - vital::kNumSamplers]->toggleFilterInput(section->voiceIndex(), on);
  else
    samplers_[index]->toggleFilterInput(section->voiceIndex(), on);
}

bool SynthesisInterface::hasSoundFont(int index) const {
  return modulePresent(kSoundFontSlot + index);
}

bool SynthesisInterface::hasSampler(int index) const {
  return modulePresent(samplerSlot(index));
}

void SynthesisInterface::sampleDestinationChanged(SampleSection* section, int destination) {
  for (int i = 0; i < vital::kNumSamplers; ++i) {
    if (samplers_[i].get() == section) {
      for (auto& filter : filters_)
        filter->setSampleInput(i, vital::constants::routesToVoiceFilter(destination, filter->voiceIndex()));
      break;
    }
  }
}

SynthSection* SynthesisInterface::moduleAt(int slot) const {
  if (slot >= kExtraSamplerStart)
    return samplers_[vital::kLegacyNumSamplers + slot - kExtraSamplerStart].get();
  if (slot >= kSoundFontSlot)
    return soundfonts_[slot - kSoundFontSlot].get();
  if (slot < kSamplerStart)
    return oscillators_[slot].get();
  if (slot < kFilterStart)
    return samplers_[slot - kSamplerStart].get();
  if (slot < kArpSlot)
    return filters_[slot - kFilterStart].get();
  if (slot == kArpSlot)
    return arp_section_.get();
  if (slot == kChordSlot)
    return chord_section_.get();
  return scale_section_.get();
}

std::string SynthesisInterface::moduleControl(int slot) const {
  if (slot >= kExtraSamplerStart)
    return vital::sampleControlPrefix(vital::kLegacyNumSamplers + slot - kExtraSamplerStart) + "on";
  if (slot >= kSoundFontSlot)
    return vital::soundFontControlPrefix(slot - kSoundFontSlot) + "on";
  if (slot < kSamplerStart)
    return "osc_" + std::to_string(slot + 1) + "_on";
  if (slot < kFilterStart)
    return vital::sampleControlPrefix(slot - kSamplerStart) + "on";
  if (slot < kArpSlot)
    return "filter_" + std::to_string(slot - kFilterStart + 1) + "_on";
  if (slot == kArpSlot)
    return "arp_1_on";
  return slot == kChordSlot ? "chord_1_on" : "scale_1_on";
}

void SynthesisInterface::setAllValues(vital::control_map& controls) {
  SynthSection::setAllValues(controls);
  const auto rack_value = controls.find("voice_rack_slots");
  rack_slots_ = rack_value == controls.end() ? -1 : int(rack_value->second->value());
  if (rack_slots_ < 0)
    rack_slots_ = 1;
  for (int index = 0; index < vital::kNumSoundFonts; ++index)
    if (controls.at(vital::soundFontControlPrefix(index) + "present")->value())
      rack_slots_ |= 1 << (kSoundFontSlot + index);
  rack_slots_ |= int(controls.at("voice_extra_sampler_slots")->value()) << kExtraSamplerStart;
  for (int slot = 0; slot < kVoiceRackSize; ++slot) {
    const auto on = controls.find(moduleControl(slot));
    if (on != controls.end() && on->second->value() != 0)
      rack_slots_ |= 1 << slot;
  }
  updateRack();
}

void SynthesisInterface::setModuleSlot(int slot, bool present) {
  auto* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr || slot < 0 || slot >= kVoiceRackSize)
    return;
  if (present)
    rack_slots_ |= 1 << slot;
  else
    rack_slots_ &= ~(1 << slot);

  auto* synth = parent->getSynth();
  if (slot >= kExtraSamplerStart)
    synth->valueChangedInternal("voice_extra_sampler_slots", rack_slots_ >> kExtraSamplerStart);
  else if (slot >= kSoundFontSlot)
    synth->valueChangedInternal(vital::soundFontControlPrefix(slot - kSoundFontSlot) + "present", present);
  else
    synth->valueChangedInternal("voice_rack_slots", rack_slots_ & ((1 << kSoundFontSlot) - 1));
  const auto control = moduleControl(slot);
  if (slot >= kArpSlot && slot < kScaleSlot && present) {
    int other = slot == kArpSlot ? kChordSlot : kArpSlot;
    auto other_control = moduleControl(other);
    synth->valueChangedInternal(other_control, 0);
    parent->updateGuiControl(other_control, 0);
    moduleAt(other)->setActive(false);
  }
  synth->valueChangedInternal(control, present ? 1.0f : 0.0f);
  parent->updateGuiControl(control, present ? 1.0f : 0.0f);
  moduleAt(slot)->setActive(present);
  if (!present && slot >= kFilterStart && slot < kArpSlot) {
    const int removed = slot - kFilterStart;
    for (int filter = 0; filter < vital::kNumFilters; ++filter) {
      filters_[removed]->clearFilterInput(filter);
      filters_[filter]->clearFilterInput(removed);
    }
  }
  updateRack();
}

void SynthesisInterface::updateRack() {
  ScopedLock lock(open_gl_critical_section_);
  for (int slot = 0; slot < kVoiceRackSize; ++slot)
    moduleAt(slot)->setVisible(modulePresent(slot));
  const int osc_mask = rack_slots_ & ((1 << vital::kNumOscillators) - 1);
  int sample_mask = 0;
  for (int i = 0; i < vital::kNumSamplers; ++i)
    if (hasSampler(i))
      sample_mask |= 1 << i;
  for (int i = 0; i < vital::kNumSoundFonts; ++i)
    if (hasSoundFont(i))
      sample_mask |= 1 << (vital::kNumSamplers + i);
  const int filter_mask = (rack_slots_ >> kFilterStart) & ((1 << vital::kNumFilters) - 1);
  for (auto& filter : filters_) {
    filter->setRackInputs(osc_mask, sample_mask, filter_mask);
    if (filter->getWidth() > 0)
      filter->resized();
  }
  for (auto& oscillator : oscillators_)
    oscillator->setFilterAvailability(filter_mask);
  for (auto& sampler : samplers_)
    sampler->setFilterAvailability(filter_mask);
  for (auto& soundfont : soundfonts_)
    soundfont->setFilterAvailability(filter_mask);
  last_background_height_ = 0;
  resized();
}

void SynthesisInterface::mouseDown(const MouseEvent& e) {
  if (!e.mods.isPopupMenu())
    return;

  for (int slot = 0; slot < kVoiceRackSize; ++slot) {
    auto* module = moduleAt(slot);
    if (e.eventComponent != module || !modulePresent(slot))
      continue;

    PopupItems actions;
    actions.addItem(slot, "Remove " + module->getName().toStdString());
    showPopupSelector(this, getLocalPoint(module, e.getPosition()), actions,
                      [this](int selection) { setModuleSlot(selection, false); });
    return;
  }
}

void SynthesisInterface::showRemoveModule() {
  auto* full = findParentComponentOfClass<FullInterface>();
  if (full == nullptr)
    return;
  PopupItems modules;
  for (int slot = 0; slot < kVoiceRackSize; ++slot) {
    if (modulePresent(slot))
      modules.addItem(slot, moduleAt(slot)->getName().toStdString());
  }
  full->showRackMenu("Remove voice module", modules, [this](int slot) { setModuleSlot(slot, false); });
}

void SynthesisInterface::showAddModule() {
  auto* full = findParentComponentOfClass<FullInterface>();
  if (full == nullptr)
    return;
  PopupItems items;
  const auto add_type = [&](String label, int count, auto get_slot) {
    for (int i = 0; i < count; ++i) {
      const int slot = get_slot(i);
      if (!modulePresent(slot)) {
        items.addItem(slot, label.toStdString());
        break;
      }
    }
  };
  add_type("Oscillator", vital::kNumOscillators, [](int i) { return i; });
  add_type("SoundFont", vital::kNumSoundFonts, [](int i) { return kSoundFontSlot + i; });
  add_type("Sampler", vital::kNumSamplers, samplerSlot);
  add_type("Filter", vital::kNumFilters, [](int i) { return kFilterStart + i; });
  add_type("Arpeggiator", 1, [](int) { return kArpSlot; });
  add_type("Chord", 1, [](int) { return kChordSlot; });
  add_type("Scale", 1, [](int) { return kScaleSlot; });
  full->showRackMenu("Add voice module", items, [this](int slot) {
    setModuleSlot(slot, true);
    if (auto* component = moduleAt(slot))
      scrollBy(component->getY() - viewport_->getViewPositionY());
  });
}
