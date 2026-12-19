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

#include "sample_section.h"

#include "load_save.h"
#include "full_interface.h"
#include "skin.h"
#include "fonts.h"
#include "paths.h"
#include "sample_viewer.h"
#include "synth_button.h"
#include "synth_gui_interface.h"
#include "synth_slider.h"
#include "synth_strings.h"
#include "text_look_and_feel.h"

#include <array>

namespace {
  Path sampleFormantIcon() {
    Path contour;
    contour.startNewSubPath(1.0f, 13.0f);
    contour.cubicTo(4.0f, 13.0f, 4.0f, 4.0f, 7.0f, 4.0f);
    contour.cubicTo(10.0f, 4.0f, 10.0f, 12.0f, 13.0f, 12.0f);
    contour.cubicTo(16.0f, 12.0f, 16.0f, 6.0f, 19.0f, 6.0f);
    contour.cubicTo(22.0f, 6.0f, 22.0f, 13.0f, 25.0f, 13.0f);
    Path icon;
    PathStrokeType(2.0f, PathStrokeType::curved, PathStrokeType::rounded).createStrokedPath(icon, contour);
    return icon;
  }

  Path sampleRootIcon() {
    Path circle;
    circle.addEllipse(4.5f, 4.5f, 15.0f, 15.0f);
    Path icon;
    PathStrokeType(1.7f).createStrokedPath(icon, circle);
    icon.addEllipse(9.7f, 9.7f, 4.6f, 4.6f);
    icon.addRectangle(11.25f, 1.0f, 1.5f, 5.0f);
    icon.addRectangle(11.25f, 18.0f, 1.5f, 5.0f);
    icon.addRectangle(1.0f, 11.25f, 5.0f, 1.5f);
    icon.addRectangle(18.0f, 11.25f, 5.0f, 1.5f);
    return icon;
  }
}

SampleSection::SampleSection(int slot) : SynthSection("SMP " + String(slot + 1)), sample_(nullptr),
                                            sampler_slot_(slot), control_prefix_(vital::sampleControlPrefix(slot)) {
  transpose_quantize_button_ = std::make_unique<TransposeQuantizeButton>();
  addOpenGlComponent(transpose_quantize_button_.get());
  transpose_quantize_button_->addQuantizeListener(this);

  transpose_ = std::make_unique<SynthSlider>(control_prefix_ + "transpose");
  addSlider(transpose_.get());
  transpose_->setLookAndFeel(TextLookAndFeel::instance());
  transpose_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  transpose_->setSensitivity(kTransposeMouseSensitivity);
  transpose_->setTextEntrySizePercent(1.0f, 0.7f);
  transpose_->setShiftIndexAmount(vital::kNotesPerOctave);
  transpose_->overrideValue(Skin::kTextComponentOffset, 0.0f);
  transpose_->setModulationBarRight(false);

  tune_ = std::make_unique<SynthSlider>(control_prefix_ + "tune");
  addSlider(tune_.get());
  tune_->setLookAndFeel(TextLookAndFeel::instance());
  tune_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
  tune_->setMaxDisplayCharacters(3);
  tune_->setMaxDecimalPlaces(0);
  tune_->setTextEntrySizePercent(1.0f, 0.7f);
  tune_->overrideValue(Skin::kTextComponentOffset, 0.0f);

  level_ = std::make_unique<SynthSlider>(control_prefix_ + "level");
  addSlider(level_.get());
  level_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  pan_ = std::make_unique<SynthSlider>(control_prefix_ + "pan");
  addSlider(pan_.get());
  pan_->setBipolar();
  pan_->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);

  position_ = std::make_unique<SynthSlider>(control_prefix_ + "position");
  addSlider(position_.get());
  position_->setSliderStyle(Slider::LinearBar);
  position_->setPopupPrefix("Position: ");
  position_->setTooltip("Modulate the playhead from the start (0%) to the end (100%)");
  position_->setPopupPlacement(BubbleComponent::above);
  position_->setModulationPlacement(BubbleComponent::above);

  formant_ = std::make_unique<OpenGlShapeButton>(control_prefix_ + "formant");
  formant_->setShape(sampleFormantIcon());
  formant_->useOnColors(true);
  formant_->setClickingTogglesState(true);
  formant_->setTooltip("Preserve the formants of pitched samples when changing note");
  addButton(formant_.get());

  auto_root_ = std::make_unique<OpenGlShapeButton>(control_prefix_ + "auto_root");
  auto_root_->setShape(sampleRootIcon());
  auto_root_->useOnColors(true);
  auto_root_->setClickingTogglesState(true);
  auto_root_->setTooltip("Detect the sample's root note and tune it to the key you play");
  addButton(auto_root_.get());

  sample_viewer_ = std::make_unique<SampleViewer>(slot);
  addOpenGlComponent(sample_viewer_.get());
  addAndMakeVisible(sample_viewer_.get());
  sample_viewer_->addListener(this);
  sample_viewer_->addMouseListener(this, false);

  preset_selector_ = std::make_unique<PresetSelector>();
  addSubSection(preset_selector_.get());
  preset_selector_->addListener(this);
  setPresetSelector(preset_selector_.get());

  destination_selector_ = std::make_unique<ShapeButton>("Destination", Colour(0xff666666),
                                                        Colour(0xffaaaaaa), Colour(0xff888888));

  current_destination_ = 0;
  destination_control_name_ = control_prefix_ + "destination";
  destination_text_ = std::make_unique<PlainTextComponent>("Destination Text", "---");
  addOpenGlComponent(destination_text_.get());

  addAndMakeVisible(destination_selector_.get());
  destination_selector_->addListener(this);
  destination_selector_->setTriggeredOnMouseDown(true);
  destination_selector_->setShape(Path(), true, true, true);

  prev_destination_ = std::make_unique<OpenGlShapeButton>("Prev Destination");
  addAndMakeVisible(prev_destination_.get());
  addOpenGlComponent(prev_destination_->getGlComponent());
  prev_destination_->addListener(this);
  prev_destination_->setShape(Paths::prev());

  next_destination_ = std::make_unique<OpenGlShapeButton>("Next Destination");
  addAndMakeVisible(next_destination_.get());
  addOpenGlComponent(next_destination_->getGlComponent());
  next_destination_->addListener(this);
  next_destination_->setShape(Paths::next());

  keytrack_ = std::make_unique<OpenGlShapeButton>(control_prefix_ + "keytrack");
  keytrack_->useOnColors(true);
  keytrack_->setTooltip("Key Tracking: transpose the sample with the keyboard");
  keytrack_->setClickingTogglesState(true);
  addButton(keytrack_.get());
  keytrack_->addListener(this);
  keytrack_->setShape(Paths::keyboard());

  random_phase_ = std::make_unique<OpenGlShapeButton>(control_prefix_ + "random_phase");
  random_phase_->useOnColors(true);
  random_phase_->setTooltip("Random Start Position");
  random_phase_->setClickingTogglesState(true);
  addButton(random_phase_.get());
  random_phase_->addListener(this);
  random_phase_->addListener(this);
  random_phase_->setShape(Paths::shuffle());

  loop_ = std::make_unique<OpenGlShapeButton>(control_prefix_ + "loop");
  loop_->useOnColors(true);
  loop_->setTooltip("Loop Playback");
  loop_->setClickingTogglesState(true);
  addButton(loop_.get());
  loop_->addListener(this);
  loop_->setShape(Paths::loop());

  bounce_ = std::make_unique<OpenGlShapeButton>(control_prefix_ + "bounce");
  bounce_->useOnColors(true);
  bounce_->setTooltip("Ping-Pong Playback");
  bounce_->setClickingTogglesState(true);
  addButton(bounce_.get());
  bounce_->addListener(this);
  bounce_->setShape(Paths::bounce());

  on_ = std::make_unique<SynthButton>(control_prefix_ + "on");
  addButton(on_.get());
  setActivator(on_.get());
  setSkinOverride(Skin::kSample);
}

SampleSection::~SampleSection() = default;

void SampleSection::parentHierarchyChanged() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();

  if (sample_ == nullptr && parent) {
    sample_ = parent->getSynth()->getSample(sampler_slot_);
    sample_viewer_->setSample(sample_);
    sample_viewer_->repaintAudio();
    reset();
  }
}

void SampleSection::paintBackground(Graphics& g) {
  if (getWidth() == 0)
    return;

  paintContainer(g);
  paintHeadingText(g);

  paintKnobShadows(g);

  setLabelFont(g);
  drawLabelForComponent(g, TRANS("PAN"), pan_.get());
  drawLabelForComponent(g, TRANS("LEVEL"), level_.get());
  int widget_margin = findValue(Skin::kWidgetMargin);
  int section_width = getWidth() * 0.19f;
  int component_width = section_width - 2 * widget_margin;

  int pitch_x = findValue(Skin::kTitleWidth);
  int section2_x = getWidth() - 2 * section_width + widget_margin;
  int label_height = findValue(Skin::kLabelBackgroundHeight);
  int top_row_y = widget_margin;
  int text_component_height = destination_selector_->getY() - top_row_y - widget_margin;
  paintJointControl(g, pitch_x + widget_margin, top_row_y, component_width, text_component_height, "");

  g.drawText("PITCH", pitch_x + widget_margin, widget_margin, component_width, label_height,
             Justification::centred, false);

  float label_rounding = findValue(Skin::kLabelBackgroundRounding) * 0.5f;
  g.setColour(findColour(Skin::kTextComponentBackground, true));

  g.fillRoundedRectangle(destination_selector_->getBounds().toFloat(), label_rounding);

  int buttons_x = section2_x + section_width;
  g.fillRoundedRectangle(buttons_x, widget_margin, component_width, getHeight() - 2 * widget_margin, label_rounding);

  g.setColour(findColour(Skin::kWidgetBackground, true));
  g.fillRoundedRectangle(sample_viewer_->getX(), widget_margin,
                         sample_viewer_->getWidth(), getHeight() - 2 * widget_margin,
                         findValue(Skin::kWidgetRoundedCorner));

  const Rectangle<int> position_label(sample_viewer_->getX() + widget_margin, position_->getY(),
                                      position_->getX() - sample_viewer_->getX() - 2 * widget_margin,
                                      position_->getHeight());
  if (!position_label.isEmpty()) {
    setLabelFont(g);
    g.drawFittedText("POSITION", position_label, Justification::centredLeft, 1);
  }

  paintChildrenBackgrounds(g);
  paintBorder(g);
}

void SampleSection::setActive(bool active) {
  sample_viewer_->setActive(active);
  SynthSection::setActive(active);
}

void SampleSection::resized() {
  SynthSection::resized();

  preset_selector_->setColour(Skin::kIconButtonOff, findColour(Skin::kUiButton, true));
  preset_selector_->setColour(Skin::kIconButtonOffHover, findColour(Skin::kUiButtonHover, true));
  preset_selector_->setColour(Skin::kIconButtonOffPressed, findColour(Skin::kUiButtonPressed, true));

  destination_text_->setColor(findColour(Skin::kBodyText, true));

  int title_width = getTitleWidth();
  int widget_margin = findValue(Skin::kWidgetMargin);
  int pitch_x = title_width;
  int pitch_width = getWidth() * 0.19f;
  int sample_x = pitch_x + pitch_width;
  int section2_x = getWidth() - 2 * pitch_width + widget_margin;
  int slider_x = section2_x + widget_margin - getSliderWidth() + getSliderOverlapWithSpace();

  int sample_width = slider_x - sample_x + getSliderOverlapWithSpace();
  int label_height = findValue(Skin::kLabelBackgroundHeight);
  int top_row_y = widget_margin;
  int level_pan_width = pitch_width;

  int destination_x = pitch_x + widget_margin;
  int destination_y = getHeight() - label_height - widget_margin;
  destination_selector_->setBounds(destination_x, destination_y, pitch_width - 2 * widget_margin, label_height);
  destination_text_->setBounds(destination_selector_->getBounds());
  destination_text_->setTextSize(findValue(Skin::kLabelHeight));

  prev_destination_->setBounds(destination_x, destination_y, label_height, label_height);
  next_destination_->setBounds(destination_selector_->getRight() - label_height, destination_y,
                               label_height, label_height);

  int text_component_height = destination_selector_->getY() - top_row_y - widget_margin;
  const int pitch_left = pitch_x + widget_margin;
  const int pitch_right = pitch_x + pitch_width - widget_margin;
  const int pitch_control = jmax(0, (pitch_right - pitch_left) * 3 / 10);
  transpose_->setBounds(pitch_left, top_row_y, pitch_control, text_component_height);
  tune_->setBounds(pitch_right - pitch_control, top_row_y, pitch_control, text_component_height);
  transpose_quantize_button_->setBounds(pitch_left + pitch_control, top_row_y + text_component_height / 2 - label_height,
                                        jmax(0, pitch_right - pitch_left - 2 * pitch_control),
                                        2 * label_height);

  placeKnobsInArea(Rectangle<int>(section2_x, 0, level_pan_width, getHeight()), { level_.get(), pan_.get() });

  const int bar_height = std::max(16, label_height);
  const int position_y = getHeight() - widget_margin - bar_height;
  const int waveform_y = title_width - widget_margin;
  sample_viewer_->setBounds(sample_x, waveform_y, sample_width, std::max(1, position_y - waveform_y));
  preset_selector_->setBounds(sample_x, widget_margin, sample_width, title_width - 2 * widget_margin);
  const int label_width = std::min(sample_width / 3, bar_height * 4);
  position_->setBounds(sample_x + label_width, position_y,
                       std::max(1, sample_width - label_width - widget_margin), bar_height);

  destination_text_->setBounds(destination_selector_->getBounds());
  destination_text_->setTextSize(findValue(Skin::kLabelHeight));

  int buttons_x = section2_x + level_pan_width;
  int buttons_width = getWidth() - buttons_x - widget_margin;
  int buttons_height = getHeight() - 2 * widget_margin;
  const std::array<std::array<OpenGlShapeButton*, 2>, 3> buttons {{
    {keytrack_.get(), random_phase_.get()}, {loop_.get(), bounce_.get()}, {formant_.get(), auto_root_.get()}
  }};
  Rectangle<int> button_grid(buttons_x, widget_margin, buttons_width, buttons_height);
  for (const auto& row : buttons) {
    auto area = button_grid.removeFromTop(buttons_height / int(buttons.size()));
    row[0]->setBounds(area.removeFromLeft(area.getWidth() / 2).reduced(widget_margin / 2));
    row[1]->setBounds(area.reduced(widget_margin / 2));
  }
}

void SampleSection::reset() {
  SynthSection::reset();
  preset_selector_->setText(sample_viewer_->getName());
  sample_viewer_->repaintAudio();
  updateRootTooltip();
}

void SampleSection::loadFile(const File& file) {
  static constexpr int kMaxFileSamples = 17640000;
  preset_selector_->setText(file.getFileNameWithoutExtension());
  sample_->setLastBrowsedFile(file.getFullPathName().toStdString());

  std::unique_ptr<AudioFormatReader> format_reader(sample_viewer_->formatManager().createReaderFor(file));

  if (format_reader) {
    int num_samples = (int)std::min<long long>(format_reader->lengthInSamples, kMaxFileSamples);
    if (num_samples < vital::Sample::kMinSize)
      return;
    sample_buffer_.setSize(std::min(2u, format_reader->numChannels), num_samples);
    format_reader->read(&sample_buffer_, 0, num_samples, 0, true, true);
    if (sample_buffer_.getNumChannels() > 1) {
      sample_->loadSample(sample_buffer_.getReadPointer(0), sample_buffer_.getReadPointer(1),
                          num_samples, format_reader->sampleRate);
    }
    else
      sample_->loadSample(sample_buffer_.getReadPointer(0), num_samples, format_reader->sampleRate);
    sample_->setName(file.getFileNameWithoutExtension().toStdString());
    sample_->detectRootNote();
    updateRootTooltip();
  }

  preset_selector_->setText(sample_viewer_->getName());
  sample_viewer_->repaintAudio();
}

void SampleSection::setAllValues(vital::control_map& controls) {
  preset_selector_->setText(sample_viewer_->getName());
  transpose_quantize_button_->setValue(static_cast<int>(controls[control_prefix_ + "transpose_quantize"]->value()));
  SynthSection::setAllValues(controls);
  updateRootTooltip();

  current_destination_ = controls[destination_control_name_]->value();
  setupDestination();
}

void SampleSection::updateRootTooltip() {
  const float root = sample_ ? sample_->getRootNote() : -1.0f;
  auto_root_->setTooltip(root < 0.0f ? "Auto Root: detect pitch and tune the sample to the played key" :
      "Auto Root: " + MidiMessage::getMidiNoteName(roundToInt(root), true, true, 4));
  // A sample saved without a root note can be analysed when Keep Formant is turned on.
  formant_->setEnabled(sample_ != nullptr);
  formant_->setTooltip("Keep Formant: preserve the formants of pitched samples");
  if (sample_ && formant_->getToggleState() && root < 0.0f)
    formant_->setTooltip("Keep Formant: no stable pitch detected in this sample");
}

void SampleSection::buttonClicked(Button* clicked_button) {
  if (clicked_button == auto_root_.get() || clicked_button == formant_.get()) {
    if (clicked_button->getToggleState() && sample_ && sample_->getRootNote() < 0.0f)
      sample_->detectRootNote();
    updateRootTooltip();
    if (clicked_button == auto_root_.get() && clicked_button->getToggleState() &&
        sample_ && sample_->getRootNote() < 0.0f) {
      clicked_button->setTooltip("Enabled. No stable pitch detected in this sample");
    }
  }
  if (clicked_button == destination_selector_.get()) {
    PopupItems options;
    int num_source_destinations = vital::constants::kNumSourceDestinations;
    for (int i = 0; i < num_source_destinations; ++i) {
      if (i >= vital::constants::kEffects ||
          (i == vital::constants::kDualFilters ? (filter_mask_ & 3) == 3 : (filter_mask_ & (1 << i))))
        options.addItem(i, strings::kDestinationMenuNames[i]);
    }
    for (int filter = 2; filter < vital::kNumFilters; ++filter) {
      if (filter_mask_ & (1 << filter)) {
        int id = vital::constants::kFilter3Destination + filter - 2;
        options.addItem(id, strings::kDestinationMenuNames[id]);
      }
    }

    showPopupSelector(this, Point<int>(clicked_button->getX(), clicked_button->getBottom()),options,
                      [=](int selection) { setDestinationSelected(selection); });
  }
  else if (clicked_button == prev_destination_.get()) {
    setDestinationSelected(vital::constants::stepVoiceDestination(current_destination_, filter_mask_, -1));
  }
  else if (clicked_button == next_destination_.get()) {
    setDestinationSelected(vital::constants::stepVoiceDestination(current_destination_, filter_mask_, 1));
  }
  else
    SynthSection::buttonClicked(clicked_button);
}

void SampleSection::setDestinationSelected(int selection) {
  current_destination_ = selection;
  setupDestination();

  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent)
    parent->getSynth()->valueChangedInternal(destination_control_name_, current_destination_);
}

void SampleSection::setupDestination() {
  for (Listener* listener : listeners_)
    listener->sampleDestinationChanged(this, current_destination_);

  destination_text_->setText(strings::kDestinationNames[current_destination_]);
}

void SampleSection::toggleFilterInput(int filter_index, bool on) {
  setDestinationSelected(vital::constants::changeVoiceFilterRoute(current_destination_, filter_index, on));
}

void SampleSection::prevClicked() {
  File sample_file = LoadSave::getShiftedFile(LoadSave::kSampleFolderName, vital::kSampleExtensionsList,
                                              LoadSave::kAdditionalSampleFoldersName, getCurrentFile(), -1);
  if (sample_file.exists())
    loadFile(sample_file);
  
  updatePopupBrowser(this);
}

void SampleSection::nextClicked() {
  File sample_file = LoadSave::getShiftedFile(LoadSave::kSampleFolderName, vital::kSampleExtensionsList,
                                              LoadSave::kAdditionalSampleFoldersName, getCurrentFile(), 1);
  if (sample_file.exists())
    loadFile(sample_file);
  
  updatePopupBrowser(this);
}

void SampleSection::textMouseDown(const MouseEvent& e) {
  static constexpr int kBrowserWidth = 450;
  static constexpr int kBrowserHeight = 300;

  Rectangle<int> bounds(preset_selector_->getRight(), preset_selector_->getY(),
                        kBrowserWidth * size_ratio_, kBrowserHeight * size_ratio_);
  bounds = getLocalArea(this, bounds);
  showPopupBrowser(this, bounds, LoadSave::getSampleDirectories(), vital::kSampleExtensionsList,
                   LoadSave::kSampleFolderName, LoadSave::kAdditionalSampleFoldersName);
}

void SampleSection::quantizeUpdated() {
  int value = transpose_quantize_button_->getValue();
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent)
    parent->getSynth()->valueChangedInternal(control_prefix_ + "transpose_quantize", value);
}

void SampleSection::mouseDown(const MouseEvent& event) {
  if (event.eventComponent != sample_viewer_.get() || !event.mods.isPopupMenu() || !sample_)
    return;
  const String prefix("AURIXON Sample\n");
  const String clipboard = SystemClipboard::getTextFromClipboard();
  PopupItems menu;
  menu.addItem(0, "Save to Samples");
  menu.addItem(1, "Copy");
  if (clipboard.startsWith(prefix))
    menu.addItem(2, "Paste");
  showPopupSelector(this, event.getEventRelativeTo(this).getPosition(), menu, [this, prefix, clipboard](int item) {
    if (!sample_)
      return;
    if (item == 1)
      SystemClipboard::copyTextToClipboard(prefix + String(sample_->stateToJson().dump()));
    else if (item == 2) {
      try {
        auto data = json::parse(clipboard.substring(prefix.length()).toStdString());
        const auto length = data.value("length", 0);
        if (length < vital::Sample::kMinSize || length > 17640000 || data.value("sample_rate", 0) <= 0)
          return;
        sample_->jsonToState(std::move(data));
        if (auto* gui = findParentComponentOfClass<SynthGuiInterface>())
          gui->getSynth()->valueChangedInternal(control_prefix_ + "position", position_->getValue());
        reset();
      }
      catch (const json::exception&) {}
    }
    else if (item == 0) {
      auto* full = findParentComponentOfClass<FullInterface>();
      if (!full)
        return;
      const auto data = sample_->stateToJson();
      full->saveAsset("Sample", String(sample_->getName()), "wav", LoadSave::getUserSampleDirectory(),
                      [data](const File& target, const String& author) {
        const int length = data.at("length");
        const int channels = data.count("samples_stereo") ? 2 : 1;
        AudioBuffer<float> audio(channels, length);
        for (int channel = 0; channel < channels; ++channel) {
          MemoryOutputStream pcm;
          const auto bytes = data.at(channel ? "samples_stereo" : "samples").get<std::string>();
          if (!Base64::convertFromBase64(pcm, String(bytes)) || pcm.getDataSize() != length * sizeof(int16_t))
            return Result::fail("Invalid sample data.");
          const auto* values = static_cast<const int16_t*>(pcm.getData());
          for (int i = 0; i < length; ++i)
            audio.setSample(channel, i, values[i] / 32768.0f);
        }
        TemporaryFile staged(target);
        auto stream = staged.getFile().createOutputStream();
        WavAudioFormat wav;
        StringPairArray metadata;
        if (author.isNotEmpty())
          metadata.set("IART", author);
        auto writer = std::unique_ptr<AudioFormatWriter>(
            wav.createWriterFor(stream.get(), data.at("sample_rate").get<int>(), channels, 16, metadata, 0));
        if (!writer)
          return Result::fail("Could not open the WAV output.");
        stream.release();
        const bool wrote = writer->writeFromAudioSampleBuffer(audio, 0, length);
        writer.reset();
        return wrote && staged.overwriteTargetFileWithTemporary() ? Result::ok() : Result::fail("Could not save the WAV.");
      });
    }
  });
}
