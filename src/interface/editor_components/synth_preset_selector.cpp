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
      RandomizerPanel(std::shared_ptr<SynthBase::RollSession> session, std::function<json()> capture, std::function<void(const json&)> apply,
                      std::function<void()> save, Colour background, Colour text, Colour accent)
          : session_(std::move(session)), capture_(std::move(capture)), apply_(std::move(apply)), background_(background),
            text_(text), accent_(accent) {
        addAndMakeVisible(title_);
        title_.setText("Preset Randomizer", dontSendNotification);
        title_.setFont(Font(20.0f));
        title_.setColour(Label::textColourId, text_);
        int id = 1;
        for (auto& name : preset_randomizer::styles())
          style_.addItem(String::fromUTF8(name.c_str()), id++);
        style_.setSelectedId(2, dontSendNotification);
        style_.onChange = [this] { styleDefaults(); updateControls(); persist(); };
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
        addChildComponent(pool_);
        pool_.setTooltip("Add or remove the selected drum or scale from the roll pool. Choose Any to clear.");
        pool_.onClick = [this] {
          auto& group = drum_.isVisible() ? drums_ : scales_;
          const int item = (drum_.isVisible() ? drum_ : scale_).getSelectedId()-2;
          if (item < 0) group.clear();
          else if (!group.erase(item)) group.insert(item);
          updateControls();
          persist();
        };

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
          locks_[i].onClick = [this] { updateControls(); persist(); };
          addAndMakeVisible(locks_[i]);
        }
        for (TextButton* button : { &previous_, &next_, &keep_, &export_, &vary_, &roll_ }) {
          button->setColour(TextButton::buttonColourId, background_.contrasting(0.13f));
          button->setColour(TextButton::textColourOffId, text_);
          addAndMakeVisible(*button);
        }
        roll_.setColour(TextButton::buttonColourId, accent_);
        roll_.setColour(TextButton::textColourOffId, accent_.contrasting());
        previous_.onClick = [this] { recall(-1); };
        next_.onClick = [this] { recall(1); };
        export_.onClick = std::move(save);
        keep_.onClick = [this] {
          const auto state = capture_();
          if (state.is_null()) return;
          if (state.dump().size() >= 64u*1024*1024) {
            status_.setText("Large preset. Use Export to save it.",dontSendNotification);
            return;
          }
          const auto data = pack(state);
          auto i = std::find(kept_.begin(),kept_.end(),data);
          if (i != kept_.end()) kept_.erase(i);
          else {
            if (kept_.size() >= buttons_.size()) {
              status_.setText("Kept row full. Right-click a slot to remove it.",dontSendNotification);
              return;
            }
            kept_.push_back(data);
          }
          updateControls();
          persist();
        };
        kept_label_.setText("KEPT",dontSendNotification);
        kept_label_.setColour(Label::textColourId,text_);
        addAndMakeVisible(kept_label_);
        for (size_t i=0; i<buttons_.size(); ++i) {
          auto& b = buttons_[i];
          b.setColour(TextButton::buttonColourId,background_.contrasting(0.15f));
          b.setColour(TextButton::textColourOffId,accent_);
          b.setTooltip("Recall a kept preset. Right-click to remove it.");
          b.onClick = [this,i] {
            if (i >= kept_.size()) return;
            if (buttons_[i].remove) {
              kept_.erase(kept_.begin()+i);
            } else if (restore(kept_[i])) {
              append(kept_[i]);
              status_.setText("Loaded kept preset " + String(int(i)+1),dontSendNotification);
            }
            updateControls();
            persist();
          };
          addAndMakeVisible(b);
        }
        roll_.onClick = [this] { run(false); };
        vary_.onClick = [this] { run(true); };
        status_.setColour(Label::textColourId, text_.withMultipliedAlpha(0.72f));
        status_.setJustificationType(Justification::centredLeft);
        addAndMakeVisible(status_);
        setSize(590, 426);
        styleDefaults();
        restoreSession();
        for (auto& slider : sliders_) slider.onDragEnd = [this] { persist(); };
        drum_.onChange = scale_.onChange = [this] {
          if (drum_.getSelectedId() == 1) drums_.clear();
          if (scale_.getSelectedId() == 1) scales_.clear();
          updateControls();
          persist();
        };
        seed_.onFocusLost = [this] { persist(); };
        updateControls();
      }

      ~RandomizerPanel() override {
        cancelled_.store(true);
        worker_.removeAllJobs(true, -1);
        persist();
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
        pool_.setBounds(styles.removeFromRight(92).reduced(3,0));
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
        export_.setBounds(actions.removeFromRight(82));
        actions.removeFromRight(5);
        keep_.setBounds(actions.removeFromRight(72));
        actions.removeFromRight(5);
        vary_.setBounds(actions.removeFromRight(107));
        actions.removeFromRight(5);
        roll_.setBounds(actions.removeFromRight(113));
        bounds.removeFromTop(10);
        auto row = bounds.removeFromTop(30);
        kept_label_.setBounds(row.removeFromLeft(62));
        int w = row.getWidth() / int(buttons_.size());
        for (auto& b : buttons_) b.setBounds(row.removeFromLeft(w).reduced(2,0));
      }

    private:
      struct SlotButton : TextButton {
        bool remove = false;
        void mouseDown(const MouseEvent& e) override {
          remove = e.mods.isPopupMenu();
          TextButton::mouseDown(e);
        }
      };
      // Compressed snapshots keep embedded samples and generated tables out
      // of the live project's JSON tree. Never expand more than one at once.
      static std::string pack(const json& state) {
        const auto bytes = state.dump();
        MemoryOutputStream out;
        {
          GZIPCompressorOutputStream zip(out,1);
          zip.write(bytes.data(),bytes.size());
        }
        return out.getMemoryBlock().toBase64Encoding().toStdString();
      }
      bool restore(const std::string& packed) {
        if (packed.size() > 96u*1024*1024) return false;
        try {
          MemoryBlock data;
          const auto str = String::fromUTF8(packed.c_str());
          const auto size = str.upToFirstOccurrenceOf(".",false,false);
          if (size.length()>9 || !size.containsOnly("0123456789")) return false;
          const int bytes = size.getIntValue();
          if (bytes <= 0 || size_t(bytes) > packed.size() || !data.fromBase64Encoding(str)) return false;
          MemoryInputStream raw(data,false);
          GZIPDecompressorInputStream zip(raw);
          MemoryOutputStream output;
          constexpr int limit = 64 * 1024 * 1024;
          output.writeFromInputStream(zip,limit);
          if (output.getDataSize() >= limit) return false;
          auto patch = json::parse(output.toUTF8().toStdString());
          if (patch.is_object() && patch.count("synth_version") && patch.at("settings").is_object()) {
            apply_(patch);
            return true;
          }
        } catch (const std::exception&) {}
        status_.setText("Could not restore this candidate.",dontSendNotification);
        return false;
      }
      void append(const std::string& data) {
        if (!history_.empty()) history_.resize(history_position_+1);
        history_.push_back(data);
        if (history_.size() > 8) history_.erase(history_.begin());
        history_position_ = int(history_.size()) - 1;
      }
      void persist() {
        json state;
        state["style"] = style_.getSelectedId();
        state["scale"] = scale_.getSelectedId();
        state["drum"] = drum_.getSelectedId();
        state["seed"] = seed_.getText().toStdString();
        for (auto& control : sliders_) state["axes"].push_back(control.getValue());
        for (auto& button : locks_) state["locks"].push_back(button.getToggleState());
        state["drums"] = drums_;
        state["scales"] = scales_;
        state["kept"] = kept_;
        state["history"] = history_;
        state["cursor"] = history_position_;
        const ScopedLock guard(session_->lock);
        session_->state.swap(state);
      }
      void restoreSession() {
        const ScopedLock guard(session_->lock);
        const auto& s = session_->state;
        if (!s.is_object()) return;
        try {
          style_.setSelectedId(jlimit(1,style_.getNumItems(),s.value("style",2)),dontSendNotification);
          scale_.setSelectedId(s.value("scale",1),dontSendNotification);
          drum_.setSelectedId(s.value("drum",1),dontSendNotification);
          seed_.setText(s.value("seed",std::string()),false);
          for (int i=1; i<scale_.getNumItems(); ++i)
            for (auto& n : s.at("scales")) if (n == scale_.getItemId(i)-2) scales_.insert(n.get<int>());
          for (int i=1; i<drum_.getNumItems(); ++i)
            for (auto& n : s.at("drums")) if (n == drum_.getItemId(i)-2) drums_.insert(n.get<int>());
          for (size_t i=0; i<sliders_.size(); ++i)
            sliders_[i].setValue(s.at("axes").at(i).get<double>(),dontSendNotification);
          for (size_t i=0; i<locks_.size(); ++i)
            locks_[i].setToggleState(s.at("locks").at(i).get<bool>(),dontSendNotification);
          if (s.at("kept").size()<=buttons_.size()) kept_=s.at("kept").get<std::vector<std::string>>();
          if (s.at("history").size()<=8) history_=s.at("history").get<std::vector<std::string>>();
          history_position_=jlimit(0,std::max(0,int(history_.size())-1),s.value("cursor",0));
        } catch (const json::exception&) {}
      }
      void styleDefaults() {
        const auto values = preset_randomizer::defaults(style_.getText().toStdString());
        for (size_t i=0; i<values.size(); ++i)
          sliders_[i].setValue(values[i], dontSendNotification);
      }
      void updateControls() {
        const auto style = style_.getText();
        drum_.setVisible(style == "Percussion");
        scale_.setVisible(style == "Sequence");
        bool percussion = style == "Percussion";
        pool_.setVisible(percussion || style == "Sequence");
        const auto& group = percussion ? drums_ : scales_;
        auto& box = percussion ? drum_ : scale_;
        int item = box.getSelectedId()-2;
        pool_.setEnabled(item >= 0);
        pool_.setButtonText((group.count(item) ? String("- Pool ") : String("+ Pool ")) + String(int(group.size())));
        StringArray entries;
        for (int i=1; i<box.getNumItems(); ++i)
          if (group.count(box.getItemId(i)-2)) entries.add(box.getItemText(i));
        box.setTooltip(entries.isEmpty() ? "Roll the selection or add choices to the pool" :
                       "Rolling from: " + entries.joinIntoString(", "));
        const bool editable = !busy_ && std::any_of(locks_.begin(), locks_.end(),
            [](const ToggleButton& lock) { return !lock.getToggleState(); });
        roll_.setEnabled(editable);
        vary_.setEnabled(editable);
        previous_.setEnabled(!busy_ && history_position_ > 0);
        next_.setEnabled(!busy_ && history_position_ + 1 < int(history_.size()));
        keep_.setEnabled(!busy_);
        export_.setEnabled(!busy_);
        for (size_t i=0; i<buttons_.size(); ++i) {
          buttons_[i].setEnabled(!busy_ && i<kept_.size());
          buttons_[i].setButtonText(i<kept_.size() ? String::fromUTF8("\xe2\x98\x85 ") + String(int(i)+1) : "-");
        }
      }

      void recall(int delta) {
        if (!restore(history_[history_position_+delta])) return;
        history_position_ += delta;
        persist();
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
        if (options.style == "Percussion") {
          options.drums.assign(drums_.begin(),drums_.end());
          if (drums_.empty() && drum_.getSelectedId()>1) options.drums.push_back(drum_.getSelectedId()-2);
        }
        if (options.style == "Sequence") {
          options.scales.assign(scales_.begin(),scales_.end());
          if (scales_.empty() && scale_.getSelectedId()>1) options.scales.push_back(scale_.getSelectedId()-2);
        }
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
        if (current.dump().size() < 64u*1024*1024) {
          auto snapshot = pack(current);
          if (history_.empty()) append(snapshot);
          else history_[history_position_] = std::move(snapshot);
        }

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
          if (state.dump().size() < 64u*1024*1024) append(pack(state));
          apply_(state);
          persist();
          status_.setText("Checked and loaded. Seed " + String(accepted_seed), dontSendNotification);
        }
        updateControls();
      }

      std::shared_ptr<SynthBase::RollSession> session_;
      std::function<json()> capture_;
      std::function<void(const json&)> apply_;
      Colour background_, text_, accent_;
      Label title_, status_, seed_label_;
      TextEditor seed_;
      ComboBox style_, drum_, scale_;
      TextButton pool_;
      std::set<int> drums_, scales_;
      std::array<Label, 6> labels_;
      std::array<Slider, 6> sliders_;
      std::array<ToggleButton, preset_randomizer::kNumSections> locks_;
      TextButton previous_ { "Back" }, next_ { "Next" }, keep_ { "KEEP" }, export_ { "Export..." }, vary_ { "Vary" }, roll_ { "Roll" };
      Label kept_label_;
      std::array<SlotButton,6> buttons_;
      std::vector<std::string> history_,kept_;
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
  auto* gui = findParentComponentOfClass<SynthGuiInterface>();
  if (!gui) return;
  auto panel = std::make_unique<RandomizerPanel>(gui->getSynth()->rollSession(),std::move(capture), std::move(apply), std::move(save),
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
