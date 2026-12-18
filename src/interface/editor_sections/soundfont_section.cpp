#include "soundfont_section.h"

#include "soundfont_module.h"
#include <regex>
#include "full_interface.h"
#include "paths.h"
#include "synth_gui_interface.h"
#include "synth_strings.h"
#include "text_look_and_feel.h"

class SoundFontWaveform : public OpenGlImageComponent {
  public:
    SoundFontWaveform() : OpenGlImageComponent("SoundFont waveform") {
      setInterceptsMouseClicks(true, false);
    }

    std::function<void(Point<int>)> popup;
    void mouseDown(const MouseEvent& e) override {
      if (e.mods.isPopupMenu() && popup)
        popup(getBounds().getPosition() + e.getPosition());
    }

    void setRegion(std::shared_ptr<const vital::SoundFontBank> bank, const vital::SoundFontRegion* region) {
      if (bank == bank_ && region == region_)
        return;
      bank_ = std::move(bank);
      region_ = region;
      for (int i = 0; i < int(peaks_.size()); ++i) {
        float peak = 0.0f;
        if (region) {
          const int length = region->end - region->start;
          const int begin = region->start + int(length * (i / double(peaks_.size())));
          const int end = juce::jlimit(begin + 1, region->end,
                                      region->start + int(length * ((i + 1) / double(peaks_.size()))));
          const int step = jmax(1, (end - begin) / 24);
          for (int j = begin; j < end; j += step)
            peak = jmax(peak, std::abs(region->left[j]), std::abs(region->right[j]));
        }
        peaks_[i] = peak;
      }
      const float max_peak = *std::max_element(peaks_.begin(), peaks_.end());
      if (max_peak > 0.0f) {
        for (auto& peak : peaks_)
          peak /= max_peak;
      }
      redrawImage(true);
    }

    void resized() override { redrawImage(true); }

    void setPlayhead(float phase) {
      phase_ = phase;
      const int pixel = phase < 0.0f ? -1 : roundToInt(phase * getWidth());
      if (pixel != last_pixel_) {
        last_pixel_ = pixel;
        redrawImage(true);
      }
    }

    void paintToImage(Graphics& g) override {
      auto* section = findParentComponentOfClass<SynthSection>();
      if (!section || getWidth() < 5 || getHeight() < 3)
        return;
      g.setColour(section->findColour(Skin::kWidgetBackground, true));
      g.fillRoundedRectangle(getLocalBounds().toFloat(), 3.0f);
      g.setColour(section->findColour(Skin::kWidgetPrimary1, true));
      const float centre = getHeight() * 0.5f;
      const float width = float(getWidth() - 4) / peaks_.size();
      for (int i = 0; i < int(peaks_.size()); ++i) {
        const float x = 2.0f + i * width;
        const float half = jmax(0.35f, peaks_[i] * centre * 0.84f);
        g.drawLine(x, centre - half, x, centre + half, jmin(1.5f, width));
      }
      if (phase_ >= 0.0f) {
        g.setColour(Colours::white.withAlpha(0.85f));
        g.drawVerticalLine(jlimit(1, getWidth() - 2, roundToInt(phase_ * getWidth())), 2, getHeight() - 2);
      }
    }

  private:
    std::shared_ptr<const vital::SoundFontBank> bank_;
    const vital::SoundFontRegion* region_ = nullptr;
    float phase_ = -1.0f;
    int last_pixel_ = -1;
    std::array<float, 128> peaks_ {};
};


namespace {
  bool isSoundFontFile(const File& file) { return file.hasFileExtension("sf2;sfz"); }

  Path soundFontKeyIcon() {
    Path icon;
    icon.addEllipse(8.0f, 8.0f, 8.0f, 8.0f);
    for (int i = 0; i < 4; ++i)
      {
        Path spoke;
        spoke.addRectangle(11.0f, 1.0f, 2.0f, 5.0f);
        icon.addPath(spoke, AffineTransform::rotation(i * MathConstants<float>::halfPi, 12.0f, 12.0f));
      }
    Path ring;
    ring.addEllipse(4.5f, 4.5f, 15.0f, 15.0f);
    Path outline;
    PathStrokeType(1.7f).createStrokedPath(outline, ring);
    icon.addPath(outline);
    return icon;
  }

  Path soundFontFormantIcon() {
    Path wave;
    wave.startNewSubPath(1.0f, 13.0f);
    wave.cubicTo(5.0f, 13.0f, 4.0f, 3.0f, 8.0f, 3.0f);
    wave.cubicTo(12.0f, 3.0f, 11.0f, 13.0f, 15.0f, 13.0f);
    wave.cubicTo(19.0f, 13.0f, 18.0f, 7.0f, 22.0f, 7.0f);
    Path icon;
    PathStrokeType(2.0f, PathStrokeType::curved, PathStrokeType::rounded).createStrokedPath(icon, wave);
    return icon;
  }

  class SoundFontLibrary : public Component {
    struct Column : ListBoxModel {
      Column(Component& parent, String title) : list(title, this), label({}, title) {
        label.setColour(Label::textColourId, Colour(0xffc3c3cd));
        list.setColour(ListBox::backgroundColourId, Colour(0xff1e2026));
        list.setRowHeight(26);
        parent.addAndMakeVisible(label);
        parent.addAndMakeVisible(list);
      }
      ~Column() override { list.setModel(nullptr); }
      int getNumRows() override { return values.size(); }
      void paintListBoxItem(int row, Graphics& g, int w, int h, bool selected) override {
        if (selected)
          g.fillAll(Colour(0xff624e86));
        g.setColour(Colour(0xffeeeaf5));
        g.drawFittedText(values[row], 9, 0, w - 16, h, Justification::centredLeft, 1);
      }
      void selectedRowsChanged(int row) override { if (onSelect) onSelect(row); }
      void listBoxItemDoubleClicked(int row, const MouseEvent&) override { returnKeyPressed(row); }
      void returnKeyPressed(int row) override { if (onOpen) onOpen(row); }
      void setBounds(Rectangle<int> area) {
        label.setBounds(area.removeFromTop(24));
        list.setBounds(area);
      }
      void setValues(StringArray new_values) {
        list.deselectAllRows();
        values = std::move(new_values);
        list.updateContent();
        list.repaint();
      }
      ListBox list;
      Label label;
      StringArray values;
      std::function<void(int)> onSelect, onOpen;
    };

    public:
      SoundFontLibrary(std::function<void(const File&)> select_file,
                       std::function<void(std::shared_ptr<const vital::SoundFontBank>, int)> apply)
          : folders_(*this, "Folder"), files_(*this, "SoundFont"), programs_(*this, "Program"),
            select_file_(std::move(select_file)), apply_(std::move(apply)) {
        addAndMakeVisible(explorer_);
        addAndMakeVisible(choose_);
        explorer_.setTooltip("Open an SF2 or SFZ file in the system file picker");
        std::set<File> directories;
        for (const auto& library : LoadSave::getDirectories("Soundfonts")) {
          for (const auto& file : library.findChildFiles(File::findFiles, true, "*.sf2;*.sfz"))
            directories.insert(file.getParentDirectory());
        }
        const auto user = SynthBase::getSoundFontDirectory();
        directories.insert(user);
        StringArray folder_names;
        for (const auto& directory : directories) {
          folder_paths_.add(directory);
          folder_names.add(directory == user ? "User / Soundfonts" :
                           directory.getRelativePathFrom(LoadSave::getDataDirectory()));
        }
        folders_.setValues(std::move(folder_names));
        folders_.onSelect = [this](int row) {
          const auto directory = folder_paths_[row];
          file_paths_.clear();
          if (directory.isDirectory())
            directory.findChildFiles(file_paths_, File::findFiles, false, "*.sf2;*.sfz");
          StringArray names;
          for (const auto& file : file_paths_)
            names.add(file.getFileName());
          files_.setValues(std::move(names));
        };
        files_.onSelect = [this](int row) {
          bank_.reset();
          programs_.setValues({});
          choose_.setEnabled(false);
          select_file_(isPositiveAndBelow(row, file_paths_.size()) ? file_paths_[row] : File());
        };
        programs_.onSelect = [this](int row) { choose_.setEnabled(bank_ != nullptr && row >= 0); };
        programs_.onOpen = [this](int row) {
          if (!bank_ || row < 0)
            return;
          apply_(bank_, row);
          if (auto* window = findParentComponentOfClass<DialogWindow>())
            window->exitModalState(0);
        };
        choose_.onClick = [this] { programs_.returnKeyPressed(programs_.list.getSelectedRow()); };
        choose_.setEnabled(false);
        explorer_.onClick = [this] {
          const int directory = folders_.list.getSelectedRow();
          chooser_ = std::make_unique<FileChooser>("Open SoundFont", folder_paths_[directory], "*.sf2;*.sfz");
          Component::SafePointer<SoundFontLibrary> safe(this);
          chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                               [safe](const FileChooser& chooser) mutable {
            if (safe && chooser.getResult().existsAsFile())
              safe->select_file_(chooser.getResult());
          });
        };
        setSize(700, 410);
        folders_.list.selectRow(folder_paths_.indexOf(user));
      }

      void showBank(std::shared_ptr<const vital::SoundFontBank> bank, int program) {
        StringArray names;
        if (bank) {
          for (const auto& entry : bank->programs)
            names.add(entry.name);
        }
        programs_.setValues(std::move(names));
        bank_ = std::move(bank);
        programs_.list.selectRow(program);
      }

      void resized() override {
        auto area = getLocalBounds().reduced(10);
        auto bar = area.removeFromTop(30);
        explorer_.setBounds(bar.removeFromLeft(116));
        choose_.setBounds(bar.removeFromRight(140));
        area.removeFromTop(5);
        folders_.setBounds(area.removeFromLeft(getWidth() / 4).withTrimmedRight(5));
        files_.setBounds(area.removeFromLeft(area.getWidth() / 2).withTrimmedRight(5));
        programs_.setBounds(area);
      }
    private:
      Column folders_, files_, programs_;
      TextButton explorer_ { "Explorer…" }, choose_ { "Load Program" };
      Array<File> folder_paths_, file_paths_;
      std::function<void(const File&)> select_file_;
      std::function<void(std::shared_ptr<const vital::SoundFontBank>, int)> apply_;
      std::shared_ptr<const vital::SoundFontBank> bank_;
      std::unique_ptr<FileChooser> chooser_;
  };
}

SoundFontSection::SoundFontSection(int index) : SynthSection("SoundFont " + String(index + 1)),
    index_(index), prefix_(vital::soundFontControlPrefix(index)), on_(prefix_ + "on"),
    auto_level_(prefix_ + "auto_level"), keytrack_(prefix_ + "keytrack"), random_(prefix_ + "random_phase"),
    loop_(prefix_ + "loop"), bounce_(prefix_ + "bounce"), formant_(prefix_ + "formant"),
    transpose_(prefix_ + "transpose"), tune_(prefix_ + "tune"), level_(prefix_ + "level"),
    pan_(prefix_ + "pan"), trim_(prefix_ + "trim"), position_(prefix_ + "position") {
  setSkinOverride(Skin::kSample);
  addButton(&on_);
  setActivator(&on_);
  for (auto* button : { &name_, &route_, &auto_level_ })
    addButton(button);
  name_.setClickingTogglesState(false);
  route_.setClickingTogglesState(false);
  auto_level_.setText("AUTO");
  auto_level_.setClickingTogglesState(true);
  auto_level_.setTooltip("Automatically match the program's volume");
  name_.setTooltip("Browse folders, SoundFonts and programs");
  route_.setTooltip("Choose the output or a rack filter");
  auto setup_icon = [&](OpenGlShapeButton& button, const Path& path, const String& tip, bool toggle) {
    button.setShape(path);
    button.setTooltip(tip);
    button.setClickingTogglesState(toggle);
    button.useOnColors(toggle);
    addButton(&button);
  };
  setup_icon(previous_, Paths::prev(), "Previous SoundFont program", false);
  setup_icon(next_, Paths::next(), "Next SoundFont program", false);
  setup_icon(route_previous_, Paths::prev(), "Previous output", false);
  setup_icon(route_next_, Paths::next(), "Next output", false);
  setup_icon(keytrack_, Paths::keyboard(), "Key Tracking: transpose the fixed sample with the keyboard", true);
  setup_icon(random_, Paths::shuffle(), "Random Start Position", true);
  setup_icon(loop_, Paths::loop(), "Loop Playback", true);
  setup_icon(bounce_, Paths::bounce(), "Ping-Pong Playback", true);
  setup_icon(formant_, soundFontFormantIcon(), "Keep Formant", true);
  setup_icon(fixed_, soundFontKeyIcon(), "Fixed Mapping Key", false);
  fixed_.useOnColors(true);
  for (auto* knob : { &transpose_, &tune_, &level_, &pan_, &trim_, &position_ }) {
    addSlider(knob);
    knob->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
    knob->setPopupPlacement(BubbleComponent::below);
  }
  for (auto* pitch : { &transpose_, &tune_ }) {
    pitch->setLookAndFeel(TextLookAndFeel::instance());
    pitch->setMaxDecimalPlaces(0);
    pitch->overrideValue(Skin::kTextComponentOffset, 0.0f);
  }
  position_.setSliderStyle(Slider::LinearBar);
  position_.setTooltip("Map an LFO from 0% at the start to 100% at the end");
  position_.setModulationPlacement(BubbleComponent::above);
  waveform_ = std::make_unique<SoundFontWaveform>();
  waveform_->popup = [this](Point<int> pos) { showWaveformMenu(pos); };
  addAndMakeVisible(waveform_.get());
  addOpenGlComponent(waveform_.get());
  startTimerHz(24);
}

SoundFontSection::~SoundFontSection() {
  stopTimer();
  if (auto* browser = browser_.getComponent())
    if (auto* window = browser->findParentComponentOfClass<DialogWindow>())
      window->exitModalState(0);
  if (loader_)
    loader_->removeAllJobs(true, -1);
  cancelPendingUpdate();
}

void SoundFontSection::resized() {
  const int margin = getWidgetMargin();
  const int title = getTitleWidth();
  const int row = jmax(14, int(findValue(Skin::kLabelBackgroundHeight)));
  auto content = getLocalBounds().withTrimmedLeft(title + margin).reduced(margin);
  on_.setBounds(margin, margin, title - margin, row);
  auto pitch = content.removeFromLeft(content.getWidth() / 5).withTrimmedRight(margin);
  route_.setBounds(pitch.removeFromBottom(row));
  route_previous_.setBounds(route_.getBounds().withWidth(row));
  route_next_.setBounds(route_.getBounds().withLeft(route_.getRight() - row));
  pitch.removeFromTop(row);
  transpose_.setBounds(pitch.removeFromLeft(pitch.getWidth() / 2).reduced(margin));
  tune_.setBounds(pitch.reduced(margin));
  auto icons = content.removeFromRight(content.getWidth() / 6);
  const int icon_height = icons.getHeight() / 3;
  for (const auto& pair : { std::make_pair(&keytrack_, &random_), std::make_pair(&loop_, &bounce_),
                            std::make_pair(&formant_, &fixed_) }) {
    auto area = icons.removeFromTop(icon_height);
    pair.first->setBounds(area.removeFromLeft(area.getWidth() / 2).reduced(1));
    pair.second->setBounds(area.reduced(1));
  }
  auto knobs = content.removeFromRight(content.getWidth() * 35 / 100);
  auto_level_.setBounds(knobs.removeFromBottom(row).reduced(margin, 0));
  placeKnobsInArea(knobs, { &level_, &pan_, &trim_ });
  name_.setBounds(content.removeFromTop(jmax(row, title - margin)));
  previous_.setBounds(name_.getBounds().withWidth(row));
  next_.setBounds(name_.getBounds().withLeft(name_.getRight() - row));
  auto position = content.removeFromBottom(row);
  position_.setBounds(position.withTrimmedLeft(jmin(position.getWidth() / 3, 3 * row)));
  waveform_->setBounds(content);
  SynthSection::resized();
}

void SoundFontSection::paintBackground(Graphics& g) {
  paintContainer(g);
  paintHeadingText(g);
  paintKnobShadows(g);
  g.setColour(findColour(Skin::kWidgetBackground, true));
  g.fillRoundedRectangle(route_.getBounds().toFloat(), 2.0f);
  g.fillRoundedRectangle(name_.getBounds().toFloat(), 3.0f);
  g.fillRoundedRectangle(Rectangle<int>(route_.getX(), getWidgetMargin(), route_.getWidth(),
                                         route_.getY() - 2 * getWidgetMargin()).toFloat(), 3.0f);
  setLabelFont(g);
  drawLabelForComponent(g, "LEVEL", &level_);
  drawLabelForComponent(g, "PAN", &pan_);
  drawLabelForComponent(g, "TRIM", &trim_);
  g.setColour(findColour(Skin::kBodyText, true));
  g.drawText("PITCH", route_.getX(), getWidgetMargin(), route_.getWidth(),
             findValue(Skin::kLabelBackgroundHeight), Justification::centred, false);
  g.drawText("POSITION", waveform_->getX(), position_.getY(), position_.getX() - waveform_->getX(),
             position_.getHeight(), Justification::centred, false);
  paintChildrenBackgrounds(g);
  paintBorder(g);
}

void SoundFontSection::setAllValues(vital::control_map& controls) {
  SynthSection::setAllValues(controls);
  ++load_request_;
  selected_program_ = int(controls.at(prefix_ + "program")->value());
  destination_ = int(controls.at(prefix_ + "destination")->value());
  fixed_key_ = int(controls.at(prefix_ + "fixed_key")->value());
  if (auto* browser = browser_.getComponent())
    if (auto* window = browser->findParentComponentOfClass<DialogWindow>())
      window->exitModalState(0);
  refresh();
}

void SoundFontSection::refresh() {
  auto* gui = findParentComponentOfClass<SynthGuiInterface>();
  const auto bank = gui ? gui->getSynth()->getSoundFont(index_) : nullptr;
  if (bank && !bank->programs.empty()) {
    selected_program_ = jlimit(0, int(bank->programs.size()) - 1, selected_program_);
    name_.setText(bank->programs[selected_program_].name);
  }
  else
    name_.setText(bank ? bank->file.getFileName() + " (missing)" : "Browse SoundFonts");
  const bool fixed = fixed_key_ >= 0;
  fixed_.setToggleState(fixed, dontSendNotification);
  fixed_.setTooltip(fixed ? "Fixed Mapping Key: " + MidiMessage::getMidiNoteName(fixed_key_, true, true, 4) :
                            "Fixed Mapping Key: play one mapped sound on every key");
  keytrack_.setEnabled(fixed);
  formant_.setEnabled(fixed);
  route_.setText(strings::kDestinationNames[destination_]);
  if (onDestinationChanged)
    onDestinationChanged(destination_);
  timerCallback();
}

void SoundFontSection::timerCallback() {
  if (!isShowing())
    return;
  auto* gui = findParentComponentOfClass<SynthGuiInterface>();
  if (!gui)
    return;
  auto* synth = gui->getSynth();
  const auto bank = synth->getSoundFont(index_);
  const auto packed = synth->getSoundFontPlayhead(index_);
  const int key = fixed_key_ >= 0 ? fixed_key_ : packed ? int(packed >> 24) - 1 : 60;
  const int velocity = packed ? (packed >> 16) & 127 : 100;
  const vital::SoundFontRegion* region = nullptr;
  if (bank && isPositiveAndBelow(selected_program_, int(bank->programs.size()))) {
    const auto& program = bank->programs[selected_program_];
    for (const auto index : program.keys[key]) {
      const auto& candidate = program.regions[index];
      if (!candidate.release_trigger && candidate.low_velocity <= velocity && candidate.high_velocity >= velocity) {
        region = &candidate;
        break;
      }
    }
    if (!region && !packed && fixed_key_ < 0 && !program.regions.empty())
      region = &program.regions.front();
  }
  waveform_->setRegion(bank, region);
  const bool playing = (packed & 65535u) != 0;
  waveform_->setPlayhead(playing && region ? ((packed & 65535u) - 1) / 65534.0f : -1.0f);
}

void SoundFontSection::browse() {
  if (auto* existing = browser_.getComponent()) {
    if (auto* window = existing->findParentComponentOfClass<DialogWindow>())
      window->toFront(true);
    return;
  }
  Component::SafePointer<SoundFontSection> safe(this);
  auto* browser = new SoundFontLibrary([safe](const File& file) mutable {
    if (safe)
      safe->queueLoad(file, 0, false);
  }, [safe](std::shared_ptr<const vital::SoundFontBank> bank, int program) mutable {
    if (safe)
      safe->applyBank(std::move(bank), program);
  });
  browser_ = browser;
  if (auto* gui = findParentComponentOfClass<SynthGuiInterface>())
    browser->showBank(gui->getSynth()->getSoundFont(index_), selected_program_);
  DialogWindow::LaunchOptions options;
  options.dialogTitle = "SoundFont Library";
  options.dialogBackgroundColour = Colour(0xff292a32);
  options.componentToCentreAround = findParentComponentOfClass<FullInterface>();
  options.escapeKeyTriggersCloseButton = true;
  options.useNativeTitleBar = true;
  options.resizable = true;
  options.content.setOwned(browser);
  options.launchAsync();
}

void SoundFontSection::queueLoad(const File& file, int program, bool commit) {
  const auto request = ++load_request_;
  if (!isSoundFontFile(file))
    return;
  if (commit)
    name_.setText("Loading " + file.getFileName());
  if (!loader_)
    loader_ = std::make_unique<ThreadPool>(1);
  loader_->removeAllJobs(false, 0);
  loader_->addJob([this, file, request, program, commit] {
    LoadResult loaded;
    loaded.request = request;
    loaded.commit = commit;
    loaded.program = program;
    loaded.bank = vital::SoundFontBank::load(file, loaded.error);
    {
      const ScopedLock lock(result_lock_);
      result_ = std::move(loaded);
    }
    triggerAsyncUpdate();
  });
}

void SoundFontSection::handleAsyncUpdate() {
  LoadResult loaded;
  {
    const ScopedLock lock(result_lock_);
    loaded = std::move(result_);
  }
  if (loaded.request != load_request_)
    return;
  if (!loaded.bank) {
    AlertWindow::showMessageBoxAsync(AlertWindow::WarningIcon, "Could not load SoundFont", loaded.error);
    refresh();
  }
  else if (loaded.commit)
    applyBank(std::move(loaded.bank), loaded.program);
  else if (auto* browser = dynamic_cast<SoundFontLibrary*>(browser_.getComponent()))
    browser->showBank(std::move(loaded.bank), loaded.program);
}

void SoundFontSection::applyBank(std::shared_ptr<const vital::SoundFontBank> bank, int program) {
  auto* gui = findParentComponentOfClass<SynthGuiInterface>();
  if (!gui)
    return;
  auto* synth = gui->getSynth();
  program = jlimit(0, int(bank->programs.size()) - 1, program);
  {
    const ScopedLock lock(synth->getCriticalSection());
    synth->setSoundFont(std::move(bank), index_);
    synth->valueChangedInternal(prefix_ + "program", program);
  }
  selected_program_ = program;
  refresh();
}

void SoundFontSection::selectProgram(int program) {
  if (auto* gui = findParentComponentOfClass<SynthGuiInterface>()) {
    const auto bank = gui->getSynth()->getSoundFont(index_);
    if (bank && !bank->programs.empty()) {
      const int count = int(bank->programs.size());
      applyBank(bank, (program + count) % count);
    }
  }
}

bool SoundFontSection::isInterestedInFileDrag(const StringArray& files) {
  return files.size() == 1 && File::isAbsolutePath(files[0]) && isSoundFontFile(File(files[0]));
}

void SoundFontSection::filesDropped(const StringArray& files, int, int) {
  if (isInterestedInFileDrag(files))
    queueLoad(File(files[0]), 0, true);
}

void SoundFontSection::buttonClicked(Button* button) {
  using namespace vital::constants;
  if (button == &name_) browse();
  else if (button == &previous_ || button == &next_)
    selectProgram(selected_program_ + (button == &next_ ? 1 : -1));
  else if (button == &route_previous_ || button == &route_next_)
    setDestination(stepVoiceDestination(destination_, filter_mask_, button == &route_next_ ? 1 : -1));
  else if (button == &route_) {
    PopupItems choices;
    int destination = kDirectOut;
    do {
      destination = stepVoiceDestination(destination, filter_mask_, 1);
      choices.addItem(destination, strings::kDestinationMenuNames[destination]);
    } while (destination != kDirectOut);
    showPopupSelector(this, route_.getBounds().getBottomLeft(), choices, [this](int choice) {
      if (choice >= 0)
        setDestination(choice);
    });
  }
  else if (button == &fixed_) {
    PopupItems choices;
    choices.addItem(128, "Follow Keyboard");
    choices.addItem(-1, "");
    for (int octave = 0; octave <= 10; ++octave) {
      PopupItems notes("Octave " + std::to_string(octave - 1));
      for (int key = octave * 12; key < jmin(128, (octave + 1) * 12); ++key)
        notes.addItem(key, MidiMessage::getMidiNoteName(key, true, true, 4).toStdString());
      choices.addItem(notes);
    }
    showDualPopupSelector(this, fixed_.getBounds().getBottomLeft(), 240, choices, [this](int choice) {
      if (choice >= 0)
        setFixedKey(choice == 128 ? -1 : choice);
    });
  }
  else
    SynthSection::buttonClicked(button);
}

void SoundFontSection::setFixedKey(int key) {
  if (auto* gui = findParentComponentOfClass<SynthGuiInterface>())
    gui->getSynth()->valueChangedInternal(prefix_ + "fixed_key", key);
  fixed_key_ = key;
  refresh();
}

void SoundFontSection::setDestination(int destination) {
  if (auto* gui = findParentComponentOfClass<SynthGuiInterface>())
    gui->getSynth()->valueChangedInternal(prefix_ + "destination", destination);
  destination_ = destination;
  refresh();
}

void SoundFontSection::toggleFilterInput(int index, bool enabled) {
  setDestination(vital::constants::changeVoiceFilterRoute(destination_, index, enabled));
}

namespace {
  Result writeSoundFontCopy(const File& source, const File& target, const String& author) {
    if (source == target)
      return Result::ok();
    if (!source.existsAsFile() || target.getParentDirectory().createDirectory().failed())
      return Result::fail("The soundfont or output folder could not be opened.");
    TemporaryFile staged(target);
    if (source.hasFileExtension("sf2")) {
      if (!source.copyFileTo(staged.getFile()) || !staged.overwriteTargetFileWithTemporary())
        return Result::fail("Could not copy the SF2 file.");
      return Result::ok();
    }

    // Preserve the SFZ text and opcode ordering, but give every sample a portable path.
    const auto audio_dir = target.getParentDirectory().getNonexistentChildFile(
        target.getFileNameWithoutExtension() + " Audio", "", true);
    if (audio_dir.createDirectory().failed())
      return Result::fail("Could not create the soundfont's audio folder.");
    std::map<File, String> copied;
    File search_root = source.getParentDirectory();
    StringArray lines;
    lines.addLines(source.loadFileAsString());
    String output;
    if (author.isNotEmpty())
      output << "// Saved by " << author.removeCharacters("\r\n") << "\n";
    const std::regex opcode(R"((^|[ 	>])(sample|default_path)=([^=	]+?)(?=[ ]+[a-zA-Z_0-9]+[ ]*=|$|	|<))");
    for (const auto& line : lines) {
      const auto text = line.toStdString();
      const auto comment = text.find("//");
      const auto code = text.substr(0, comment);
      size_t start = 0;
      for (std::sregex_iterator it(code.begin(), code.end(), opcode), end; it != end; ++it) {
        const auto& match = *it;
        const size_t offset = match.position(2);
        output << String(code.substr(start, offset - start));
        const auto kind = match[2].str();
        const auto relative = String(match[3].str()).trim().replaceCharacter('\\', '/');
        if (kind == "default_path") {
          search_root = source.getParentDirectory().getChildFile(relative);
          output << "default_path=./";
        }
        else {
          const auto sample = search_root.getChildFile(relative);
          const auto result = copied.emplace(sample, String());
          auto entry = result.first;
          if (result.second) {
            const String name = String(int(copied.size())) + sample.getFileExtension();
            if (!sample.existsAsFile() || !sample.copyFileTo(audio_dir.getChildFile(name))) {
              audio_dir.deleteRecursively();
              return Result::fail("Could not copy " + sample.getFileName());
            }
            entry->second = audio_dir.getFileName() + "/" + name;
          }
          output << "sample=" << entry->second;
        }
        start = match.position() + match.length();
      }
      output << String(text.substr(start)) << "\n";
    }
    if (copied.empty() || !staged.getFile().replaceWithText(output) || !staged.overwriteTargetFileWithTemporary()) {
      audio_dir.deleteRecursively();
      return Result::fail("Could not save the SFZ mapping and its audio.");
    }
    return Result::ok();
  }
}

void SoundFontSection::showWaveformMenu(Point<int> position) {
  auto* gui = findParentComponentOfClass<SynthGuiInterface>();
  const auto bank = gui ? gui->getSynth()->getSoundFont(index_) : nullptr;
  const String prefix("AURIXON SoundFont\n");
  const auto clipboard = SystemClipboard::getTextFromClipboard();
  PopupItems options;
  options.addItem(0, "Browse SoundFonts");
  if (bank && bank->file.existsAsFile()) {
    options.addItem(1, "Save to Soundfonts");
    options.addItem(2, "Copy");
  }
  if (clipboard.startsWith(prefix))
    options.addItem(3, "Paste");
  showPopupSelector(this, position, options, [this, bank, clipboard, prefix](int choice) {
    if (choice == 0)
      browse();
    else if (choice == 1) {
      if (auto* full = findParentComponentOfClass<FullInterface>())
        full->saveAsset("SoundFont", bank->file.getFileNameWithoutExtension(),
                        bank->file.getFileExtension().substring(1), SynthBase::getSoundFontDirectory(),
                        [file = bank->file](const File& target, const String& author) {
          return writeSoundFontCopy(file, target, author);
        });
    }
    else if (choice == 2) {
      const json asset {{"path", bank->file.getFullPathName().toStdString()}, {"program", selected_program_}};
      SystemClipboard::copyTextToClipboard(prefix + String(asset.dump()));
    }
    else if (choice == 3) {
      try {
        const auto asset = json::parse(clipboard.substring(prefix.length()).toStdString());
        const String path(asset.at("path").get<std::string>());
        if (File::isAbsolutePath(path))
          queueLoad(File(path), asset.value("program", 0), true);
      }
      catch (const json::exception&) {}
    }
  });
}
