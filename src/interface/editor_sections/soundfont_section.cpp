#include "soundfont_section.h"

#include "soundfont_module.h"
#include "synth_gui_interface.h"
#include "synth_strings.h"
#include "text_look_and_feel.h"

class SoundFontWaveform : public OpenGlImageComponent {
  public:
    SoundFontWaveform() : OpenGlImageComponent("SoundFont waveform") {
      setInterceptsMouseClicks(false, false);
    }

    void setRegion(const vital::SoundFontRegion* region) {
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
    }

  private:
    std::array<float, 96> peaks_ {};
};

SoundFontSection::SoundFontSection() : SynthSection("SoundFont") {
  setSkinOverride(Skin::kSample);
  addButton(&on_);
  setActivator(&on_);
  for (auto* control : { &file_, &program_, &route_, &auto_level_ }) {
    control->setUiButton(true);
    addButton(control);
  }
  auto_level_.setText("AUTO");
  auto_level_.setClickingTogglesState(true);
  auto_level_.setTooltip("Automatically match the program's level. Trim remains available.");
  file_.setTooltip("Open an SF2 or SFZ from User/Soundfonts");
  program_.setTooltip("Select a program in this SoundFont");
  for (auto* knob : { &transpose_, &tune_, &level_, &pan_, &trim_ }) {
    addSlider(knob);
    knob->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
    knob->setPopupPlacement(BubbleComponent::below);
  }
  transpose_.setLookAndFeel(TextLookAndFeel::instance());
  transpose_.setMaxDecimalPlaces(0);
  tune_.setLookAndFeel(TextLookAndFeel::instance());
  tune_.setMaxDecimalPlaces(0);
  waveform_ = std::make_unique<SoundFontWaveform>();
  addAndMakeVisible(waveform_.get());
  addOpenGlComponent(waveform_.get());
}

SoundFontSection::~SoundFontSection() {
  if (loader_)
    loader_->removeAllJobs(true, -1);
  cancelPendingUpdate();
}

void SoundFontSection::resized() {
  const int margin = getWidgetMargin();
  const int title_width = getTitleWidth();
  const int label = findValue(Skin::kLabelBackgroundHeight);
  auto content = getLocalBounds().withTrimmedLeft(title_width + margin).reduced(margin);
  on_.setBounds(margin, margin, title_width - margin, jmax(12, label));
  auto pitch = content.removeFromLeft(jmax(65, content.getWidth() / 6));
  transpose_.setBounds(pitch.removeFromLeft(pitch.getWidth() / 2).reduced(margin, label));
  tune_.setBounds(pitch.reduced(margin, label));
  auto knobs = content.removeFromRight(jmax(120, content.getWidth() / 3));
  auto_level_.setBounds(knobs.removeFromBottom(label + margin).reduced(margin, 0));
  placeKnobsInArea(knobs, { &level_, &pan_, &trim_ });
  auto buttons = content.reduced(margin, 0);
  const int row = jmax(1, jmin(label + margin, (buttons.getHeight() - margin * 2) / 4));
  file_.setBounds(buttons.removeFromTop(row));
  buttons.removeFromTop(margin);
  auto bottom = buttons.removeFromBottom(row);
  route_.setBounds(bottom.removeFromRight(bottom.getWidth() / 3));
  program_.setBounds(bottom.withTrimmedRight(margin));
  waveform_->setBounds(buttons.withTrimmedBottom(margin));
  SynthSection::resized();
}

void SoundFontSection::paintBackground(Graphics& g) {
  paintContainer(g);
  paintHeadingText(g);
  paintKnobShadows(g);
  setLabelFont(g);
  drawLabelForComponent(g, "LEVEL", &level_);
  drawLabelForComponent(g, "PAN", &pan_);
  drawLabelForComponent(g, "TRIM", &trim_);
  g.drawText("PITCH", transpose_.getX(), getWidgetMargin(), tune_.getRight() - transpose_.getX(),
             findValue(Skin::kLabelBackgroundHeight), Justification::centred, false);
  paintChildrenBackgrounds(g);
  paintBorder(g);
}

void SoundFontSection::setAllValues(vital::control_map& controls) {
  SynthSection::setAllValues(controls);
  ++load_request_;
  selected_program_ = int(controls.at("soundfont_program")->value());
  destination_ = int(controls.at("soundfont_destination")->value());
  refresh();
}

void SoundFontSection::refresh() {
  auto* gui = findParentComponentOfClass<SynthGuiInterface>();
  const auto bank = gui ? gui->getSynth()->getSoundFont() : nullptr;
  file_.setText(bank ? bank->file.getFileName() : "Choose SoundFont");
  const vital::SoundFontRegion* region = nullptr;
  if (bank && !bank->programs.empty()) {
    selected_program_ = jlimit(0, int(bank->programs.size()) - 1, selected_program_);
    const auto& program = bank->programs[selected_program_];
    program_.setText(program.name);
    if (!program.regions.empty())
      region = &program.regions.front();
  }
  else
    program_.setText(bank ? "Missing or unreadable file" : "No program loaded");
  waveform_->setRegion(region);
  route_.setText(strings::kDestinationNames[destination_]);
  if (onDestinationChanged)
    onDestinationChanged(destination_);
}

void SoundFontSection::browse() {
  const auto directory = SynthBase::getSoundFontDirectory();
  directory.createDirectory();
  FileChooser chooser("Choose a SoundFont", directory, "*.sf2;*.sfz");
  if (!chooser.browseForFileToOpen())
    return;
  const auto file = chooser.getResult();
  const auto request = ++load_request_;
  file_.setText("Loading " + file.getFileName());
  if (!loader_)
    loader_ = std::make_unique<ThreadPool>(1);
  loader_->addJob([this, file, request] {
    LoadResult loaded;
    loaded.request = request;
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
  auto* gui = findParentComponentOfClass<SynthGuiInterface>();
  if (gui && loaded.bank) {
    auto* synth = gui->getSynth();
    {
      const ScopedLock lock(synth->getCriticalSection());
      synth->setSoundFont(std::move(loaded.bank));
      synth->valueChangedInternal("soundfont_program", 0);
    }
    selected_program_ = 0;
  }
  else if (!loaded.bank)
    AlertWindow::showMessageBoxAsync(AlertWindow::WarningIcon, "Could not load SoundFont", loaded.error);
  refresh();
}

void SoundFontSection::buttonClicked(Button* button) {
  if (button == &file_) {
    browse();
    return;
  }
  if (button == &program_) {
    auto* gui = findParentComponentOfClass<SynthGuiInterface>();
    const auto bank = gui ? gui->getSynth()->getSoundFont() : nullptr;
    if (bank == nullptr || bank->programs.size() <= 1)
      return;
    PopupItems choices;
    for (int i = 0; i < int(bank->programs.size()); ++i)
      choices.addItem(i, bank->programs[i].name.toStdString());
    showPopupSelector(this, program_.getBounds().getBottomLeft(), choices, [this](int choice) {
      if (choice >= 0) {
        if (auto* parent = findParentComponentOfClass<SynthGuiInterface>())
          parent->getSynth()->valueChangedInternal("soundfont_program", choice);
        selected_program_ = choice;
        refresh();
      }
    });
    return;
  }
  if (button == &route_) {
    using namespace vital::constants;
    PopupItems choices;
    int destination = kDirectOut;
    do {
      destination = stepVoiceDestination(destination, filter_mask_, 1);
      choices.addItem(destination, strings::kDestinationMenuNames[destination]);
    } while (destination != kDirectOut);
    showPopupSelector(this, route_.getBounds().getBottomLeft(), choices, [this](int destination) {
      if (destination >= 0)
        setDestination(destination);
    });
    return;
  }
  SynthSection::buttonClicked(button);
}

void SoundFontSection::setDestination(int destination) {
  if (auto* gui = findParentComponentOfClass<SynthGuiInterface>())
    gui->getSynth()->valueChangedInternal("soundfont_destination", destination);
  destination_ = destination;
  refresh();
}

void SoundFontSection::toggleFilterInput(int index, bool enabled) {
  setDestination(vital::constants::changeVoiceFilterRoute(destination_, index, enabled));
}
