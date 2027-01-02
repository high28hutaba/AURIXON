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

#include "synth_preset_selector.h"

#include "paths.h"
#include "skin.h"
#include "default_look_and_feel.h"
#include "fonts.h"
#include "load_save.h"
#include "full_interface.h"
#include "preset_randomizer.h"
#include "save_section.h"
#include "synth_gui_interface.h"
#include "tuning.h"

namespace {
  class RandomizerPanel : public Component {
    public:
      RandomizerPanel(std::function<json()> capture, std::function<void(const json&)> apply,
                      std::function<void()> save, Colour background, Colour text, Colour accent)
          : capture_(std::move(capture)), apply_(std::move(apply)), background_(background),
            text_(text), accent_(accent) {
        addAndMakeVisible(title_);
        title_.setText("Preset Randomizer", dontSendNotification);
        title_.setFont(Font(20.0f));
        title_.setColour(Label::textColourId, text_);
        int id = 1;
        for (auto& name : preset_randomizer::styles())
          style_.addItem(String::fromUTF8(name.c_str()), id++);
        style_.setSelectedId(2, dontSendNotification);
        style_.onChange = [this] { styleDefaults(); updateControls(); };
        style_.setTooltip("Sound style used by Roll");
        addAndMakeVisible(style_);
        drum_.addItem("Any drum",1);
        id = 2;
        for (auto& name : preset_randomizer::drumsList())
          drum_.addItem(String::fromUTF8(name.c_str()),id++);
        drum_.setSelectedId(1, dontSendNotification);
        drum_.setTooltip("Percussion instrument");
        addChildComponent(drum_);
        scale_.addItem("Any scale",1);
        for (auto& scale : preset_randomizer::scales())
          scale_.addItem(String::fromUTF8(scale.first.c_str()),scale.second+2);
        scale_.setSelectedId(1, dontSendNotification);
        scale_.setTooltip("Pitch intervals used by Sequence");
        addChildComponent(scale_);

        addAndMakeVisible(seed_label_);
        seed_label_.setText("Seed", dontSendNotification);
        seed_label_.setColour(Label::textColourId, text_);
        addAndMakeVisible(seed_);
        seed_.setInputRestrictions(10, "0123456789");
        seed_.setTextToShowWhenEmpty("Random", text_.withMultipliedAlpha(0.55f));
        seed_.setColour(TextEditor::textColourId, text_);
        seed_.setTooltip("Repeat a generation with the same source patch, options, and seed");

        static constexpr const char* kLabels[] = { "Bright", "Motion", "Dirt", "Space", "Complexity", "Variation" };
        static constexpr float kDefaults[] = { 0.5f, 0.5f, 0.3f, 0.3f, 0.5f, 0.25f };
        for (size_t i = 0; i < sliders_.size(); ++i) {
          Label& label = labels_[i];
          label.setText(kLabels[i], dontSendNotification);
          label.setColour(Label::textColourId, text_);
          addAndMakeVisible(label);
          Slider& slider = sliders_[i];
          slider.setRange(0.0, 1.0, 0.01);
          slider.setValue(kDefaults[i]);
          slider.setSliderStyle(Slider::LinearHorizontal);
          slider.setTextBoxStyle(Slider::TextBoxRight, false, 48, 24);
          slider.setColour(Slider::trackColourId, accent_);
          slider.setColour(Slider::thumbColourId, accent_);
          slider.setColour(Slider::textBoxTextColourId, text_);
          slider.setColour(Slider::textBoxOutlineColourId, Colours::transparentBlack);
          slider.setTooltip(i == 5 ? "Amount of change when you select Vary" : "Controls the character of new rolls");
          addAndMakeVisible(slider);
        }
        for (size_t i = 0; i < locks_.size(); ++i) {
          static const char* sections[] = {"OSC", "Filter", "ENV", "LFO", "FX", "Matrix", "Global"};
          locks_[i].setButtonText(sections[i]);
          locks_[i].setColour(ToggleButton::textColourId, text_);
          locks_[i].setColour(ToggleButton::tickColourId, accent_);
          locks_[i].setTooltip("Keep this section's settings when generating a preset");
          locks_[i].onClick = [this] { updateControls(); };
          addAndMakeVisible(locks_[i]);
        }
        for (TextButton* button : { &previous_, &next_, &keep_, &vary_, &roll_ }) {
          button->setColour(TextButton::buttonColourId, background_.contrasting(0.13f));
          button->setColour(TextButton::textColourOffId, text_);
          addAndMakeVisible(*button);
        }
        roll_.setColour(TextButton::buttonColourId, accent_);
        roll_.setColour(TextButton::textColourOffId, accent_.contrasting());
        previous_.onClick = [this] { recall(-1); };
        next_.onClick = [this] { recall(1); };
        keep_.onClick = std::move(save);
        roll_.onClick = [this] { run(false); };
        vary_.onClick = [this] { run(true); };
        status_.setColour(Label::textColourId, text_.withMultipliedAlpha(0.72f));
        status_.setJustificationType(Justification::centredLeft);
        addAndMakeVisible(status_);
        setSize(590, 376);
        styleDefaults();
        updateControls();
      }

      ~RandomizerPanel() override {
        cancelled_.store(true);
        worker_.removeAllJobs(true, -1);
      }

      void paint(Graphics& graphics) override {
        graphics.setColour(background_);
        graphics.fillRoundedRectangle(getLocalBounds().toFloat(), 10.0f);
      }

      void resized() override {
        auto bounds = getLocalBounds().reduced(18, 14);
        title_.setBounds(bounds.removeFromTop(32));
        auto styles = bounds.removeFromTop(28);
        style_.setBounds(styles.removeFromLeft(223));
        styles.removeFromLeft(8);
        drum_.setBounds(styles);
        scale_.setBounds(styles);
        bounds.removeFromTop(4);
        auto seed_row = bounds.removeFromTop(24);
        seed_label_.setBounds(seed_row.removeFromLeft(100));
        seed_.setBounds(seed_row.removeFromLeft(140));
        bounds.removeFromTop(12);
        for (size_t i = 0; i < sliders_.size(); ++i) {
          auto row = bounds.removeFromTop(24);
          labels_[i].setBounds(row.removeFromLeft(100));
          sliders_[i].setBounds(row);
        }
        bounds.removeFromTop(6);
        auto lock_row = bounds.removeFromTop(27);
        const int lock_width = lock_row.getWidth() / int(locks_.size());
        for (auto& lock : locks_)
          lock.setBounds(lock_row.removeFromLeft(lock_width));
        status_.setBounds(bounds.removeFromTop(32));
        auto actions = bounds.removeFromTop(33);
        previous_.setBounds(actions.removeFromLeft(57));
        actions.removeFromLeft(5);
        next_.setBounds(actions.removeFromLeft(57));
        keep_.setBounds(actions.removeFromRight(86));
        actions.removeFromRight(5);
        vary_.setBounds(actions.removeFromRight(107));
        actions.removeFromRight(5);
        roll_.setBounds(actions.removeFromRight(113));
      }

    private:
      void styleDefaults() {
        const auto values = preset_randomizer::defaults(style_.getText().toStdString());
        for (size_t i=0; i<values.size(); ++i)
          sliders_[i].setValue(values[i], dontSendNotification);
      }
      void updateControls() {
        const auto style = style_.getText();
        drum_.setVisible(style == "Percussion");
        scale_.setVisible(style == "Sequence");
        const bool editable = !busy_ && std::any_of(locks_.begin(), locks_.end(),
            [](const ToggleButton& lock) { return !lock.getToggleState(); });
        roll_.setEnabled(editable);
        vary_.setEnabled(editable);
        previous_.setEnabled(!busy_ && history_position_ > 0);
        next_.setEnabled(!busy_ && history_position_ + 1 < int(history_.size()));
        keep_.setEnabled(!busy_ && history_position_ > 0);
      }

      void recall(int delta) {
        history_position_ += delta;
        apply_(history_[history_position_]);
        status_.setText("History " + String(history_position_ + 1) + " of " + String(history_.size()), dontSendNotification);
        updateControls();
      }

      void run(bool vary) {
        const bool fixed_seed = seed_.getText().isNotEmpty();
        const auto entered_seed = seed_.getText().getLargeIntValue();
        if (fixed_seed && entered_seed > UINT32_MAX) {
          status_.setText("Seed must be between 0 and 4294967295.", dontSendNotification);
          return;
        }
        preset_randomizer::Options options;
        options.style = style_.getText().toStdString();
        options.drum = options.style == "Percussion" ? drum_.getSelectedId() - 2 : -1;
        options.scale = options.style == "Sequence" ? scale_.getSelectedId() - 2 : -1;
        options.bright = sliders_[0].getValue();
        options.motion = sliders_[1].getValue();
        options.dirt = sliders_[2].getValue();
        options.space = sliders_[3].getValue();
        options.complexity = sliders_[4].getValue();
        options.variation = sliders_[5].getValue();
        for (size_t i = 0; i < locks_.size(); ++i)
          options.locked[i] = locks_[i].getToggleState();
        auto current = capture_();
        if (current.is_null())
          return;
        if (history_.empty())
          history_.push_back(current);

        busy_ = true;
        status_.setText("Generating and checking audio...", dontSendNotification);
        updateControls();
        const uint32_t seed = fixed_seed ? uint32_t(entered_seed) : uint32_t(Random::getSystemRandom().nextInt());
        const SafePointer<RandomizerPanel> panel(this);
        worker_.addJob([this, panel, current = std::move(current), options, vary, seed] {
          json chosen;
          uint32_t accepted_seed = seed;
          std::string reason;
          try {
            chosen = preset_randomizer::roll(current,options,vary,accepted_seed,cancelled_,reason);
          }
          catch (const std::exception& e) { reason = e.what(); }
          if (!cancelled_.load()) {
            MessageManager::callAsync([panel, chosen = std::move(chosen), accepted_seed, reason]() mutable {
              if (auto* target = panel.getComponent())
                target->finish(std::move(chosen), accepted_seed, reason);
            });
          }
        });
      }

      void finish(json state, uint32_t accepted_seed, const std::string& reason) {
        busy_ = false;
        if (state.is_null()) {
          status_.setText("Try again: " + String::fromUTF8(reason.c_str()).substring(0,74), dontSendNotification);
        } else {
          history_.resize(history_position_ + 1);
          history_.push_back(std::move(state));
          if (history_.size() > 8)
            history_.erase(history_.begin());
          history_position_ = int(history_.size()) - 1;
          apply_(history_.back());
          status_.setText("Checked and loaded. Seed " + String(accepted_seed), dontSendNotification);
        }
        updateControls();
      }

      std::function<json()> capture_;
      std::function<void(const json&)> apply_;
      Colour background_, text_, accent_;
      Label title_, status_, seed_label_;
      TextEditor seed_;
      ComboBox style_, drum_, scale_;
      std::array<Label, 6> labels_;
      std::array<Slider, 6> sliders_;
      std::array<ToggleButton, preset_randomizer::kNumSections> locks_;
      TextButton previous_ { "Back" }, next_ { "Next" }, keep_ { "Save..." }, vary_ { "Vary" }, roll_ { "Roll" };
      std::vector<json> history_;
      int history_position_ = 0;
      bool busy_ = false;
      std::atomic<bool> cancelled_ { false };
      ThreadPool worker_ { 1 };
  };

  void menuCallback(int result, SynthPresetSelector* preset_selector) {
    if (preset_selector == nullptr)
      return;
    if (result == SynthPresetSelector::kInitPreset)
      preset_selector->initPreset();
    else if (result == SynthPresetSelector::kSetInitPreset)
      preset_selector->setInitPreset();
    else if (result == SynthPresetSelector::kRandomizePreset)
      preset_selector->randomizePreset();
    else if (result == SynthPresetSelector::kImportPreset)
      preset_selector->importPreset();
    else if (result == SynthPresetSelector::kExportPreset)
      preset_selector->exportPreset();
    else if (result == SynthPresetSelector::kImportBank)
      preset_selector->importBank();
    else if (result == SynthPresetSelector::kExportBank)
      preset_selector->exportBank();
    else if (result == SynthPresetSelector::kSavePreset)
      preset_selector->savePreset();
    else if (result == SynthPresetSelector::kBrowsePresets)
      preset_selector->browsePresets();
    else if (result == SynthPresetSelector::kLoadTuning)
      preset_selector->loadTuningFile();
    else if (result == SynthPresetSelector::kClearTuning)
      preset_selector->clearTuning();
    else if (result == SynthPresetSelector::kOpenSkinDesigner)
      preset_selector->openSkinDesigner();
    else if (result == SynthPresetSelector::kLoadSkin)
      preset_selector->loadSkin();
    else if (result == SynthPresetSelector::kClearSkin)
      preset_selector->clearSkin();
    else if (result == SynthPresetSelector::kCheckUpdates) {
      if (auto* full = preset_selector->findParentComponentOfClass<FullInterface>())
        full->checkForUpdates();
    }
    else if (result == SynthPresetSelector::kAboutAurixon) {
      if (auto* full = preset_selector->findParentComponentOfClass<FullInterface>())
        full->showAboutSection();
    }
    else if (result == SynthPresetSelector::kLogOut)
      preset_selector->signOut();
    else if (result == SynthPresetSelector::kLogIn)
      preset_selector->signIn();
  }
}

SynthPresetSelector::SynthPresetSelector() : SynthSection("preset_selector"), bank_exporter_(nullptr),
                                             browser_(nullptr), save_section_(nullptr), modified_(false) {
  static const PathStrokeType arrow_stroke(0.05f, PathStrokeType::JointStyle::curved,
                                           PathStrokeType::EndCapStyle::rounded);
  full_skin_ = std::make_unique<Skin>();
  selector_ = std::make_unique<PresetSelector>();
  addSubSection(selector_.get());
  selector_->addListener(this);

  menu_button_ = std::make_unique<OpenGlShapeButton>("Menu");
  addAndMakeVisible(menu_button_.get());
  addOpenGlComponent(menu_button_->getGlComponent());
  menu_button_->addListener(this);
  menu_button_->setTriggeredOnMouseDown(true);
  menu_button_->setShape(Paths::menu());

  save_button_ = std::make_unique<OpenGlShapeButton>("Save");
  addAndMakeVisible(save_button_.get());
  addOpenGlComponent(save_button_->getGlComponent());
  save_button_->addListener(this);

  save_button_->setShape(Paths::save());
}

SynthPresetSelector::~SynthPresetSelector() {
  if (randomizer_)
    randomizer_->dismiss();
  skin_designer_.deleteAndZero();
}

void SynthPresetSelector::resized() {
  static constexpr float kSelectorButtonPaddingHeightPercent = 0.2f;

  int height = getHeight();
  selector_->setRoundAmount(height / 2.0f);
  int padding = kSelectorButtonPaddingHeightPercent * height;
  selector_->setBounds(0, 0, getWidth() - 2 * height - padding, height);
  save_button_->setBounds(getWidth() - 2 * height, 0, height, height);
  save_button_->setShape(Paths::save(height));
  menu_button_->setBounds(getWidth() - height, 0, height, height);
  menu_button_->setShape(Paths::menu(height));

  resetText();

  Component::resized();
}

void SynthPresetSelector::buttonClicked(Button* clicked_button) {
  if (clicked_button == menu_button_.get()) {
    if (ModifierKeys::getCurrentModifiersRealtime().isAltDown())
      showAlternatePopupMenu(menu_button_.get());
    else
      showPopupMenu(menu_button_.get());
  }
  else if (clicked_button == save_button_.get())
    savePreset();
}

void SynthPresetSelector::newPresetSelected(File preset) {
  browser_->clearExternalPreset();
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  std::string error;
  bool result = parent->getSynth()->loadFromFile(preset, error);
  if (result)
    resetText();
  else {
    error = "There was an error open the preset. " + error;
    AlertWindow::showNativeDialogBox("Error opening preset", error, false);
  }
}

void SynthPresetSelector::deleteRequested(File preset) {
  for (Listener* listener : listeners_)
    listener->deleteRequested(preset);
}

void SynthPresetSelector::hidePresetBrowser() {
  for (Listener* listener : listeners_)
    listener->setPresetBrowserVisibility(false);
}

void SynthPresetSelector::hideBankExporter() {
  for (Listener* listener : listeners_)
    listener->setBankExporterVisibility(false);
}

void SynthPresetSelector::resetText() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return;

  String preset_text = parent->getSynth()->getPresetName();
  if (preset_text == "")
    preset_text = TRANS("Init Preset");

  if (modified_)
    preset_text = "*" + preset_text;

  selector_->setText(preset_text);
  repaint();
}

void SynthPresetSelector::prevClicked() {
  if (browser_)
    browser_->loadPrevPreset();
}

void SynthPresetSelector::nextClicked() {
  if (browser_)
    browser_->loadNextPreset();
}

void SynthPresetSelector::textMouseUp(const MouseEvent& e) {
  if (e.mods.isPopupMenu())
    showPresetMenu(false, e.getEventRelativeTo(this).getPosition());
  else if (browser_)
    setPresetBrowserVisibile(!browser_->isVisible());
}

void SynthPresetSelector::loadPresetFromMenu(File preset) {
  if (browser_ == nullptr || !preset.exists())
    return;

  // newPresetSelected clears the browser's external-preset marker before it
  // loads, so menu selections and browser selections take the same path.
  newPresetSelected(preset);
}

void SynthPresetSelector::showPopupMenu(Component* anchor) {
  PopupItems options;
  options.addItem(kBrowsePresets, "Browse Presets");
  options.addItem(kSavePreset, "Save Preset");
  options.addItem(kImportPreset, "Open External Preset");
  options.addItem(kExportPreset, "Export Preset");
  options.addItem(kImportBank, "Import Bank");
  options.addItem(kExportBank, "Export Bank");
  options.addItem(-1, "");
  options.addItem(kInitPreset, "Initialize Preset");
  options.addItem(kSetInitPreset, "Set as Init Preset");
  options.addItem(kRandomizePreset, "Preset Randomizer");
  options.addItem(-1, "");
  options.addItem(kLoadTuning, "Load Tuning File");
  if (!hasDefaultTuning())
    options.addItem(kClearTuning, "Clear Tuning: " + getTuningName());
  
  if (LoadSave::getDefaultSkin().exists()) {
    options.addItem(-1, "");
    options.addItem(kClearSkin, "Load Default Skin");
  }
  options.addItem(-1, "");
  options.addItem(kCheckUpdates, "Check for Updates");
  options.addItem(kAboutAurixon, "About AURIXON");

  showPopupSelector(this, Point<int>(anchor->getX(), anchor->getBottom()), options,
                    [=](int selection) { menuCallback(selection, this); });
}

void SynthPresetSelector::showAlternatePopupMenu(Component* anchor) {
  PopupItems options;
  options.addItem(kOpenSkinDesigner, "Open Skin Designer");
  options.addItem(kLoadSkin, "Load Skin");

  if (LoadSave::getDefaultSkin().exists())
    options.addItem(kClearSkin, "Load Default Skin");
  options.addItem(-1, "");
  options.addItem(kCheckUpdates, "Check for Updates");
  options.addItem(kAboutAurixon, "About AURIXON");

  showPopupSelector(this, Point<int>(anchor->getX(), anchor->getBottom()), options,
                    [=](int selection) { menuCallback(selection, this); });
}

void SynthPresetSelector::setModified(bool modified) {
  if (modified_ == modified)
    return;

  modified_ = modified;
  String text = selector_->getText();
  if (modified_ && text.length() && text[0] != '*')
    selector_->setText("*" + text);
  else if (!modified_ && text.length() && text[0] == '*')
    selector_->setText(text.substring(1));
}

void SynthPresetSelector::loadFromFile(File& preset) {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  std::string error;
  parent->getSynth()->loadFromFile(preset, error);
}

void SynthPresetSelector::setPresetBrowserVisibile(bool visible) {
  for (Listener* listener : listeners_)
    listener->setPresetBrowserVisibility(visible);
}

void SynthPresetSelector::makeBankExporterVisibile() {
  for (Listener* listener : listeners_)
    listener->setBankExporterVisibility(true);
}

void SynthPresetSelector::initPreset() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  parent->getSynth()->loadInitPreset();
  if (browser_)
    browser_->externalPresetLoaded(File());
  parent->updateFullGui();
  parent->notifyFresh();
  resetText();
}

void SynthPresetSelector::savePreset() {
  if (save_section_) {
    save_section_->setIsPreset(true);
    save_section_->setVisible(true);
  }
}

void SynthPresetSelector::randomizePreset() {
  if (randomizer_)
    return;

  const Component::SafePointer<SynthPresetSelector> owner(this);
  auto capture = [owner]() -> json {
    if (auto* selector = owner.getComponent()) {
      if (auto* gui = selector->findParentComponentOfClass<SynthGuiInterface>())
        return gui->getSynth()->captureRandomizerPreset();
    }
    return nullptr;
  };
  auto apply = [owner](const json& state) {
    if (auto* selector = owner.getComponent()) {
      if (auto* gui = selector->findParentComponentOfClass<SynthGuiInterface>()) {
        if (selector->browser_)
          selector->browser_->clearExternalPreset();
        gui->getSynth()->applyRandomizerPreset(state);
        selector->resetText();
      }
    }
  };
  auto save = [owner] {
    if (auto* selector = owner.getComponent()) {
      if (selector->randomizer_)
        selector->randomizer_->dismiss();
      selector->savePreset();
    }
  };
  auto panel = std::make_unique<RandomizerPanel>(std::move(capture), std::move(apply), std::move(save),
      findColour(Skin::kBody, true), findColour(Skin::kBodyText, true), findColour(Skin::kWidgetPrimary1, true));
  randomizer_ = &CallOutBox::launchAsynchronously(std::move(panel), menu_button_->getScreenBounds(), nullptr);
}

void SynthPresetSelector::setInitPreset() {
  auto* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return;
  const bool saved = parent->getSynth()->saveInitPreset();
  AlertWindow::showMessageBoxAsync(saved ? AlertWindow::InfoIcon : AlertWindow::WarningIcon,
                                  "Set as Init Preset",
                                  saved ? "The current sound is now your init preset."
                                        : "Could not save the init preset in the User folder.");
}

void SynthPresetSelector::importPreset() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  File active_file = parent->getSynth()->getActiveFile();
  FileChooser open_box("Open Preset", active_file, vital::kPresetExtensionsList);
  if (!open_box.browseForFileToOpen())
    return;
  
  File choice = open_box.getResult();
  if (!choice.exists())
    return;
  
  std::string error;
  if (!parent->getSynth()->loadFromFile(choice, error)) {
    std::string name = ProjectInfo::projectName;
    error = "There was an error open the preset. " + error;
    AlertWindow::showNativeDialogBox("Error opening preset", error, false);
  }
  else
    parent->externalPresetLoaded(choice);
}

void SynthPresetSelector::exportPreset() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return;

  SynthBase* synth = parent->getSynth();
  File active_file = synth->getActiveFile();
  FileChooser save_box("Export Preset", File(), String("*.") + vital::kPresetExtension);
  if (!save_box.browseForFileToSave(true))
    return;
  
  synth->saveToFile(save_box.getResult().withFileExtension(vital::kPresetExtension));
  parent->externalPresetLoaded(synth->getActiveFile());
}

namespace {
  Result importBankArchive(const File& bank, const File& root) {
    ZipFile archive(bank);
    String wrapper;
    bool same_wrapper = true;
    bool contains_files = false;
    for (int i = 0; i < archive.getNumEntries(); ++i) {
      const auto* entry = archive.getEntry(i);
      const auto path = entry->filename.replaceCharacter('\\', '/');
      const auto segments = StringArray::fromTokens(path, "/", "");
      if (entry->isSymbolicLink || path.isEmpty() || path.startsWithChar('/') || path.containsChar(':') ||
          segments.contains("..") || segments.contains("."))
        return Result::fail("Invalid path in preset bank.");

      if (path.endsWithChar('/'))
        continue;
      const auto slash = path.indexOfChar('/');
      const auto first = path.upToFirstOccurrenceOf("/", false, false);
      if (!contains_files)
        wrapper = first;
      same_wrapper = same_wrapper && slash > 0 && first == wrapper;
      contains_files = true;
    }
    if (!contains_files)
      return Result::fail("The preset bank is empty.");

    // A single category such as Presets is already a flat bank.
    const StringArray categories { LoadSave::kPresetFolderName, LoadSave::kSampleFolderName,
                                  LoadSave::kWavetableFolderName, LoadSave::kLfoFolderName,
                                  LoadSave::kSkinFolderName, "Soundfonts", "Wavetable" };
    same_wrapper = same_wrapper && !categories.contains(wrapper, true);

    InterProcessLock import_lock("AURIXON preset bank import");
    const InterProcessLock::ScopedLockType lock(import_lock);
    if (!lock.isLocked())
      return Result::fail("Couldn't lock the preset library.");
    const auto staging = root.getChildFile(".aurixon-import-" + Uuid().toString());
    if (staging.createDirectory().failed())
      return Result::fail("Couldn't create the bank import directory.");

    const auto target = root.getNonexistentChildFile(bank.getFileNameWithoutExtension(), "", true);
    auto imported = archive.uncompressTo(staging, false);
    if (imported.wasOk()) {
      const auto content = same_wrapper ? staging.getChildFile(wrapper) : staging;
      if (!content.moveFileTo(target))
        imported = Result::fail("Couldn't place the bank in the preset library.");
    }
    staging.deleteRecursively();
    return imported;
  }
}

void SynthPresetSelector::importBank() {
  FileChooser import_box("Import Bank", File(), vital::kBankExtensionsList);
  if (!import_box.browseForFileToOpen())
    return;

  const auto bank = import_box.getResult();
  const auto imported = importBankArchive(bank, LoadSave::getDataDirectory());
  if (imported.failed()) {
    AlertWindow::showMessageBoxAsync(AlertWindow::WarningIcon, "Could not import preset bank",
                                     imported.getErrorMessage());
    return;
  }

  LoadSave::markPackInstalled(bank.getFileNameWithoutExtension().toStdString());
  for (Listener* listener : listeners_)
    listener->bankImported();
}

void SynthPresetSelector::exportBank() {
  makeBankExporterVisibile();
}

void SynthPresetSelector::loadTuningFile() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  FileChooser load_box("Load Tuning", File(), Tuning::allFileExtensions());
  if (load_box.browseForFileToOpen())
    parent->getSynth()->loadTuningFile(load_box.getResult());
}

void SynthPresetSelector::clearTuning() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  parent->getSynth()->getTuning()->setDefaultTuning();
}

std::string SynthPresetSelector::getTuningName() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  return parent->getSynth()->getTuning()->getName();
}

bool SynthPresetSelector::hasDefaultTuning() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  return parent->getSynth()->getTuning()->isDefault();
}

std::string SynthPresetSelector::loggedInName() {
  FullInterface* full_interface = findParentComponentOfClass<FullInterface>();
  if (full_interface)
    return full_interface->getSignedInName();
  return "";
}

void SynthPresetSelector::signOut() {
  FullInterface* full_interface = findParentComponentOfClass<FullInterface>();
  return full_interface->signOut();
}

void SynthPresetSelector::signIn() {
  FullInterface* full_interface = findParentComponentOfClass<FullInterface>();
  return full_interface->signIn();
}

void SynthPresetSelector::openSkinDesigner() {
  skin_designer_.deleteAndZero();
  SkinDesigner* skin_designer = new SkinDesigner(full_skin_.get(), findParentComponentOfClass<FullInterface>());
  RectanglePlacement placement(RectanglePlacement::xLeft |
                               RectanglePlacement::yTop |
                               RectanglePlacement::doNotResize);

  Rectangle<int> area(0, 0, 700, 800);
  Rectangle<int> bounds = Desktop::getInstance().getDisplays().getMainDisplay().userArea.reduced(20);
  Rectangle<int> bounds_result(placement.appliedTo(area, bounds));

  skin_designer->setBounds(bounds_result);
  skin_designer->setResizable(true, false);
  skin_designer->setUsingNativeTitleBar(true);
  skin_designer->setVisible(true);
  skin_designer_ = skin_designer;
}

void SynthPresetSelector::loadSkin() {
  FileChooser open_box("Open Skin", File(), vital::kSkinExtensionsList);
  if (open_box.browseForFileToOpen()) {
    File loaded = open_box.getResult();
    loaded.copyFileTo(LoadSave::getDefaultSkin());
    full_skin_->loadFromFile(loaded);
    repaintWithSkin();
  }
}

void SynthPresetSelector::clearSkin() {
  File default_skin = LoadSave::getDefaultSkin();
  if (default_skin.exists() && default_skin.hasWriteAccess())
    default_skin.deleteFile();

  full_skin_->loadDefaultSkin();
  repaintWithSkin();
}

void SynthPresetSelector::repaintWithSkin() {
  FullInterface* full_interface = findParentComponentOfClass<FullInterface>();
  full_interface->reloadSkin(*full_skin_);
}

void SynthPresetSelector::browsePresets() {
  if (browser_)
    setPresetBrowserVisibile(true);
}
