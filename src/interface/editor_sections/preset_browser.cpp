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

#include "preset_browser.h"

#include "skin.h"
#include "fonts.h"
#include "load_save.h"
#include "paths.h"
#include "synth_gui_interface.h"
#include "open_gl_component.h"
#include "open_gl_image.h"
#include "synth_section.h"
#include "synth_strings.h"
#include "text_look_and_feel.h"

namespace {
  // Unity build: popup_browser.cpp shares this anonymous namespace and calls it.
  template<class Comparator>
  void sortFileArray(Array<File>& file_array) {
    Comparator comparator;
    file_array.sort(comparator, true);
  }

  const std::string kPresetStoreUrl = "";

  class FileNameFilter : public TextEditor::InputFilter {
    public:
      FileNameFilter() : TextEditor::InputFilter() { }

      String filterNewText(TextEditor& editor, const String& new_input) override {
        return new_input.removeCharacters("<>?*/|\\[]\":");
      }
  };

  String sanitizeField(const String& value) {
    return value.replaceCharacters("\t\r\n", "   ").trim();
  }

  juce::int64 parseLargeInt(const String& text) {
    return static_cast<juce::int64>(std::strtoll(text.toRawUTF8(), nullptr, 10));
  }

  // Pulls the string value that follows a given quoted key, tolerating spaces
  // around the colon. Returns an empty string when the key is absent.
  String extractQuotedValue(const String& text, const String& key) {
    int key_index = text.indexOf(key);
    if (key_index < 0)
      return "";

    int index = key_index + key.length();
    while (index < text.length()) {
      juce_wchar character = text[index];
      if (character != ' ' && character != '\t' && character != ':' && character != '\r' && character != '\n')
        break;
      ++index;
    }

    if (index >= text.length() || text[index] != '"')
      return "";

    int end = text.indexOfChar(index + 1, '"');
    if (end < 0)
      return "";

    return text.substring(index + 1, end);
  }
}

PresetInfoCache::PresetInfoCache() {
  snapshot_ = std::make_shared<const Map>();
}

std::string PresetInfoCache::key(const File& preset) {
  return preset.getFullPathName().toStdString();
}

File PresetInfoCache::getIndexFile() {
  return LoadSave::getUserDirectory().getChildFile("preset_index.tsv");
}

PresetInfo PresetInfoCache::scanFile(const File& preset) {
  // One open and one read per preset instead of the two opens the old
  // getAuthorFromFile/getStyleFromFile pair cost. Both keys live in the first
  // few hundred bytes of a preset, so a 4 KB head is enough for essentially
  // every file.
  static constexpr int kHeadBytes = 4096;

  PresetInfo info;
  info.name_lower = preset.getFileNameWithoutExtension().toLowerCase().toStdString();

  String head;
  {
    FileInputStream stream(preset);
    if (stream.openedOk()) {
      MemoryBlock block;
      stream.readIntoMemoryBlock(block, kHeadBytes);
      head = block.toString();
    }
  }

  String author = extractQuotedValue(head, "\"author\"");
  String style = extractQuotedValue(head, "\"preset_style\"");

  // Only pay for a full parse when the head did not carry the key.
  if (author.isEmpty() && !head.contains("\"author\""))
    author = LoadSave::getAuthorFromFile(preset);
  if (style.isEmpty() && !head.contains("\"preset_style\""))
    style = LoadSave::getStyleFromFile(preset);

  info.author = author.toStdString();
  info.author_lower = author.toLowerCase().toStdString();
  info.style = style.trim().toStdString();
  info.style_lower = info.style.empty() ? std::string() : String(info.style).toLowerCase().toStdString();
  info.modified_time = preset.getLastModificationTime().toMilliseconds();
  info.creation_time = preset.getCreationTime().toMilliseconds();
  info.scanned = true;
  return info;
}

void PresetInfoCache::publish(std::shared_ptr<const Map> map) {
  std::atomic_store(&snapshot_, std::move(map));
}

bool PresetInfoCache::lookup(const std::string& path, PresetInfo& info) const {
  std::shared_ptr<const Map> map = snapshot();
  if (map == nullptr)
    return false;

  Map::const_iterator entry = map->find(path);
  if (entry == map->end() || !entry->second.scanned)
    return false;

  info = entry->second;
  return true;
}

void PresetInfoCache::readIndexFile(const File& file, Map& map) {
  if (!file.existsAsFile())
    return;

  FileInputStream stream(file);
  if (!stream.openedOk())
    return;

  while (!stream.isExhausted()) {
    String line = stream.readNextLine();
    if (line.isEmpty())
      continue;

    StringArray fields;
    fields.addTokens(line, "\t", "");
    if (fields.size() < 5)
      continue;

    std::string path = fields[0].toStdString();
    if (path.empty())
      continue;

    PresetInfo info;
    info.name_lower = File(path).getFileNameWithoutExtension().toLowerCase().toStdString();
    info.modified_time = parseLargeInt(fields[1]);
    info.creation_time = parseLargeInt(fields[2]);
    info.author = fields[3].toStdString();
    info.author_lower = fields[3].toLowerCase().toStdString();
    info.style = fields[4].toStdString();
    info.style_lower = fields[4].toLowerCase().toStdString();
    info.scanned = true;
    map[path] = std::move(info);
  }
}

void PresetInfoCache::loadIndex() {
  std::shared_ptr<Map> map = std::make_shared<Map>();
  map->reserve(16384);
  readIndexFile(getIndexFile(), *map);
  publish(std::move(map));
}

void PresetInfoCache::saveIndex() const {
  std::shared_ptr<const Map> map = snapshot();
  if (map == nullptr || map->empty())
    return;

  File file = getIndexFile();
  file.getParentDirectory().createDirectory();

  // Merge instead of overwrite: the AURIXON and LEGACY browsers keep separate
  // file sets and separate caches but share this one index.
  Map merged;
  readIndexFile(file, merged);

  for (const auto& entry : *map) {
    if (entry.second.scanned)
      merged[entry.first] = entry.second;
  }

  String content;
  content.preallocateBytes(static_cast<size_t>(merged.size()) * 128);
  for (const auto& entry : merged) {
    const PresetInfo& info = entry.second;
    content += String(entry.first) + "\t" +
               String(info.modified_time) + "\t" +
               String(info.creation_time) + "\t" +
               sanitizeField(String(info.author)) + "\t" +
               sanitizeField(String(info.style)) + "\n";
  }

  // replaceWithText writes a temp file and swaps it in, so a crash mid-write
  // cannot leave a half index behind.
  file.replaceWithText(content);
}

void PresetIndexScan::run() {
  std::shared_ptr<PresetInfoCache::Map> map = std::make_shared<PresetInfoCache::Map>();
  if (known_ != nullptr)
    *map = *known_;
  map->reserve(map->size() + files_.size());

  int scanned = 0;
  for (const File& file : files_) {
    if (threadShouldExit())
      return;

    std::string key = PresetInfoCache::key(file);

    // Whoever is already in the index and still has the same modification time
    // is up to date. Only the rest cost an open.
    bool needs_scan = true;
    if (known_ != nullptr) {
      PresetInfoCache::Map::const_iterator entry = known_->find(key);
      if (entry != known_->end() && entry->second.scanned &&
          entry->second.modified_time == file.getLastModificationTime().toMilliseconds())
        needs_scan = false;
    }

    if (!needs_scan)
      continue;

    (*map)[key] = PresetInfoCache::scanFile(file);

    // Publish in batches so a cold first scan fills the columns as it goes
    // instead of dumping six thousand rows of results at the end.
    if (++scanned % 256 == 0)
      publish(*map);
  }

  publish(*map);
  cache_->saveIndex();
}

void PresetIndexScan::publish(PresetInfoCache::Map& map) {
  cache_->publish(std::make_shared<const PresetInfoCache::Map>(map));

  Component::SafePointer<PresetList> owner = owner_;
  MessageManager::callAsync([owner]() {
    if (PresetList* list = owner.getComponent())
      list->presetIndexUpdated();
  });
}

PresetList::PresetList() : SynthSection("Preset List"),
    num_view_presets_(0), legacy_(false), hover_preset_(-1), click_preset_(-1), cache_position_(0),
    highlight_(Shaders::kColorFragment), hover_(Shaders::kColorFragment),
    view_position_(0), sort_column_(kName), sort_ascending_(true), index_scan_stale_(false) {
  selected_index_cache_ = -1;
  preset_info_cache_ = std::make_shared<PresetInfoCache>();
  addAndMakeVisible(browse_area_);
  browse_area_.setInterceptsMouseClicks(false, false);
  highlight_.setTargetComponent(&browse_area_);
  hover_.setTargetComponent(&browse_area_);

  scroll_bar_ = std::make_unique<OpenGlScrollBar>();
  addAndMakeVisible(scroll_bar_.get());
  addOpenGlComponent(scroll_bar_->getGlComponent());
  scroll_bar_->addListener(this);

#if !defined(NO_TEXT_ENTRY)
  rename_editor_ = std::make_unique<OpenGlTextEditor>("Search");
  rename_editor_->addListener(this);
  rename_editor_->setSelectAllWhenFocused(true);
  rename_editor_->setMultiLine(false, false);
  rename_editor_->setJustification(Justification::centredLeft);
  rename_editor_->setInputFilter(new FileNameFilter(), true);
  addChildComponent(rename_editor_.get());
  addOpenGlComponent(rename_editor_->getImageComponent());
#endif

  highlight_.setAdditive(true);
  hover_.setAdditive(true);

  favorites_ = LoadSave::getFavorites();
}

void PresetList::paintBackground(Graphics& g) {
  int title_width = getTitleWidth();
  g.setColour(findColour(Skin::kWidgetBackground, true));
  g.fillRoundedRectangle(getLocalBounds().toFloat(), findValue(Skin::kBodyRounding));

  int star_width = kStarWidthPercent * getWidth();
  int name_width = kNameWidthPercent * getWidth();
  int style_width = kStyleWidthPercent * getWidth();
  int author_width = kAuthorWidthPercent * getWidth();
  int date_width = kDateWidthPercent * getWidth();
  int row_height = getRowHeight();
  int text_padding = row_height / 2;

  g.saveState();
  g.setColour(findColour(Skin::kBody, true));
  g.reduceClipRegion(getLocalBounds().removeFromTop(title_width));
  Rectangle<float> top = getLocalBounds().toFloat().removeFromTop(title_width * 2.0f);
  g.fillRoundedRectangle(top, findValue(Skin::kBodyRounding));
  g.restoreState();

  Colour lighten = findColour(Skin::kLightenScreen, true);
  scroll_bar_->setColor(lighten);
  g.setColour(lighten);
  g.fillRect(star_width, 0, 1, title_width);
  g.fillRect(star_width + name_width, 0, 1, title_width);
  g.fillRect(star_width + name_width + style_width, 0, 1, title_width);
  g.fillRect(getWidth() - date_width, 0, 1, title_width);

  g.setColour(findColour(Skin::kTextComponentText, true));
  g.setFont(Fonts::instance()->proportional_regular().withPointHeight(title_width * 0.5f));

  Path star = Paths::star();
  float star_draw_width = title_width * 0.8f;
  float star_y = (title_width - star_draw_width) / 2.0f;
  Rectangle<float> star_bounds((star_width - star_draw_width) / 2.0f, star_y, star_draw_width, star_draw_width);
  g.fillPath(star, star.getTransformToScaleToFit(star_bounds, true));

  g.drawText("Name", text_padding + star_width, 0, name_width, title_width, Justification::centredLeft);
  int style_x = star_width + name_width + text_padding;
  g.drawText("Style", style_x, 0, style_width, title_width, Justification::centredLeft);
  int author_x = star_width + name_width + text_padding + style_width;
  g.drawText("Author", author_x, 0, author_width, title_width, Justification::centredLeft);
  g.drawText("Date", getWidth() - date_width, 0, date_width - text_padding, title_width, Justification::centredRight);

  paintBorder(g);
  setWantsKeyboardFocus(true);
  setMouseClickGrabsKeyboardFocus(true);
}

void PresetList::resized() {
  static constexpr float kScrollBarWidth = 15.0f;

  int scroll_bar_width = kScrollBarWidth * getSizeRatio();
  int title_width = getTitleWidth();
  int scroll_bar_height = getHeight() - title_width;
  scroll_bar_->setBounds(getWidth() - scroll_bar_width, title_width, scroll_bar_width, scroll_bar_height);
  setScrollBarRange();

  browse_area_.setBounds(0, title_width, getWidth(), getHeight() - title_width);
}

void PresetList::sort() {
  if (preset_rows_.empty())
    return;

  // Keys are already lowercased and already Strings, so a comparison costs a
  // compare and nothing else. The old comparators rebuilt both file names from
  // scratch inside every single comparison.
  bool ascending = sort_ascending_;
  Column column = sort_column_;

  std::stable_sort(preset_rows_.begin(), preset_rows_.end(),
                   [column, ascending](const Row& first, const Row& second) {
    // Rows with nothing in the sort column sink to the bottom in both
    // directions, otherwise a hundred author-less presets open the list.
    if (column == kAuthor || column == kStyle) {
      const String& first_key = column == kAuthor ? first.author_lower : first.style_lower;
      const String& second_key = column == kAuthor ? second.author_lower : second.style_lower;
      if (first_key.isEmpty() != second_key.isEmpty())
        return second_key.isEmpty();
    }

    int result = 0;
    switch (column) {
      case kStar:
        if (first.favorite != second.favorite)
          result = first.favorite ? -1 : 1;
        break;
      case kAuthor:
        result = first.author_lower.compareNatural(second.author_lower);
        break;
      case kStyle:
        result = first.style_lower.compareNatural(second.style_lower);
        break;
      case kDate:
        if (first.created != second.created)
          result = first.created > second.created ? -1 : 1;
        break;
      case kName:
      default:
        result = first.name_lower.compareNatural(second.name_lower);
        break;
    }

    if (result == 0)
      result = first.name_lower.compareNatural(second.name_lower);

    return ascending ? result < 0 : result > 0;
  });
}

void PresetList::setPresets(Array<File> presets) {
  preset_rows_.clear();
  preset_rows_.reserve(presets.size());
  for (const File& preset : presets) {
    Row row;
    row.file = preset;
    row.path = preset.getFullPathName().toStdString();
    row.name_lower = preset.getFileNameWithoutExtension().toLowerCase();
    row.folder_lower = preset.getParentDirectory().getFileName().toLowerCase();
    row.favorite = favorites_.count(row.path) > 0;
    PresetInfo info;
    if (preset_info_cache_->lookup(row.path, info)) {
      row.author = String(info.author);
      row.author_lower = String(info.author_lower);
      row.style = String(info.style);
      row.style_lower = String(info.style_lower);
      row.created = info.creation_time;
      row.scanned = true;
    }
    preset_rows_.push_back(std::move(row));
  }

  sort();
  startIndexScan();
  filter(filter_string_, filter_styles_);
  redoCache();
  updateSelectedIndex();
}

void PresetList::mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel) {
  view_position_ -= wheel.deltaY * kScrollSensitivity;
  view_position_ = std::max(0.0f, view_position_);
  int title_width = getTitleWidth();
  float scaled_height = getHeight() - title_width;
  int scrollable_range = getScrollableRange();
  view_position_ = std::min(view_position_, 1.0f * scrollable_range - scaled_height);
  viewPositionChanged();
  setScrollBarRange();
  finishRename();
}

int PresetList::getRowFromPosition(float mouse_position) {
  int title_width = getTitleWidth();
  
  return floorf((mouse_position + getViewPosition() - title_width) / getRowHeight());
}

void PresetList::mouseMove(const MouseEvent& e) {
  hover_preset_ = getRowFromPosition(e.position.y);
  if (hover_preset_ >= numFiltered())
    hover_preset_ = -1;
}

void PresetList::mouseExit(const MouseEvent& e) {
  hover_preset_ = -1;
}

void PresetList::respondToMenuCallback(int result) {
  if (click_preset_ < 0 || click_preset_ >= numFiltered())
    return;

  File preset = filteredPresetAt(click_preset_);
  if (result == kOpenFileLocation)
    preset.revealToUser();
  else if (result == kRename && rename_editor_) {
    renaming_preset_ = preset;
    int y = getTitleWidth() + click_preset_ * getRowHeight() - getViewPosition();
    rename_editor_->setBounds(kStarWidthPercent * getWidth(), y, kNameWidthPercent * getWidth(), getRowHeight());
    rename_editor_->setColour(CaretComponent::caretColourId, findColour(Skin::kTextEditorCaret, true));
    rename_editor_->setColour(TextEditor::textColourId, findColour(Skin::kBodyText, true));
    rename_editor_->setColour(TextEditor::highlightedTextColourId, findColour(Skin::kBodyText, true));
    rename_editor_->setColour(TextEditor::highlightColourId, findColour(Skin::kTextEditorSelection, true));
    rename_editor_->setText(renaming_preset_.getFileNameWithoutExtension());
    rename_editor_->setVisible(true);
    rename_editor_->grabKeyboardFocus();
    rename_editor_->selectAll();
  }
  else if (result == kDelete) {
    for (Listener* listener : listeners_)
      listener->deleteRequested(preset);
  }
}

void PresetList::menuClick(const MouseEvent& e) {
  float click_y_position = e.position.y;
  int row = getRowFromPosition(click_y_position);

  if (row >= 0 && hover_preset_ >= 0) {
    click_preset_ = hover_preset_;
    PopupItems options;
    options.addItem(kOpenFileLocation, "Open File Location");

    File preset = filteredPresetAt(click_preset_);
    if (preset.exists() && preset.hasWriteAccess()) {
      options.addItem(kRename, "Rename");
      options.addItem(kDelete, "Delete");
    }

    showPopupSelector(this, e.getPosition(), options, [=](int selection) { respondToMenuCallback(selection); });
  }
}

void PresetList::leftClick(const MouseEvent& e) {
  int title_width = getTitleWidth();
  float click_y_position = e.position.y;
  float click_x_position = e.position.x;
  int row = getRowFromPosition(click_y_position);
  int star_right = kStarWidthPercent * getWidth();

  if (click_y_position <= title_width) {
    int name_right = star_right + kNameWidthPercent * getWidth();
    int style_right = name_right + kStyleWidthPercent * getWidth();
    int author_right = style_right + kAuthorWidthPercent * getWidth();
    Column clicked_column;

    if (click_x_position < star_right)
      clicked_column = kStar;
    else if (click_x_position < name_right)
      clicked_column = kName;
    else if (click_x_position < style_right)
      clicked_column = kStyle;
    else if (click_x_position < author_right)
      clicked_column = kAuthor;
    else
      clicked_column = kDate;

    if (clicked_column == sort_column_)
      sort_ascending_ = !sort_ascending_;
    else
      sort_ascending_ = true;
    sort_column_ = clicked_column;
    sort();
    // Indices are positions in preset_rows_, so they have to be rebuilt after the sort.
    filter(filter_string_, filter_styles_);
    redoCache();
  }
  else if (row < numFiltered() && row >= 0) {
    File preset = filteredPresetAt(row);
    if (click_x_position < star_right) {
      std::string path = preset.getFullPathName().toStdString();
      Row& preset_row = preset_rows_[filtered_indices_[row]];
      if (favorites_.count(path)) {
        favorites_.erase(path);
        preset_row.favorite = false;
        LoadSave::removeFavorite(preset);
      }
      else {
        favorites_.insert(path);
        preset_row.favorite = true;
        LoadSave::addFavorite(preset);
      }
      if (sort_column_ == kStar) {
        sort();
        filter(filter_string_, filter_styles_);
      }
      redoCache();
    }
    else {
      selected_preset_ = preset;
      updateSelectedIndex();

      for (Listener* listener : listeners_)
        listener->newPresetSelected(preset);
    }
  }
}

void PresetList::mouseDown(const MouseEvent& e) {
  if (e.mods.isMiddleButtonDown()) {
    const int row = getRowFromPosition(e.position.y);
    if (row >= 0 && row < numFiltered()) {
      if (auto* parent = findParentComponentOfClass<SynthGuiInterface>())
        parent->getSynth()->auditionPreset(filteredPresetAt(row));
    }
  }
  else if (e.mods.isPopupMenu())
    menuClick(e);
  else
    leftClick(e);
}

void PresetList::textEditorReturnKeyPressed(TextEditor& text_editor) {
  if (renaming_preset_.exists())
    finishRename();
}

void PresetList::textEditorFocusLost(TextEditor& text_editor) {
  if (renaming_preset_.exists())
    finishRename();
}

void PresetList::textEditorEscapeKeyPressed(TextEditor& editor) {
  rename_editor_->setVisible(false);
}

void PresetList::scrollBarMoved(ScrollBar* scroll_bar, double range_start) {
  view_position_ = range_start;
  viewPositionChanged();
}

void PresetList::setScrollBarRange() {
  static constexpr float kScrollStepRatio = 0.05f;

  int title_width = getTitleWidth();
  float scaled_height = getHeight() - title_width;
  scroll_bar_->setRangeLimits(0.0f, getScrollableRange());
  scroll_bar_->setCurrentRange(getViewPosition(), scaled_height, dontSendNotification);
  scroll_bar_->setSingleStepSize(scroll_bar_->getHeight() * kScrollStepRatio);
  scroll_bar_->cancelPendingUpdate();
}

void PresetList::finishRename() {
  String text = rename_editor_->getText();
  rename_editor_->setVisible(false);
  if (text.trim().isEmpty() || !renaming_preset_.exists())
    return;

  File parent = renaming_preset_.getParentDirectory();
  File new_file = parent.getChildFile(text + renaming_preset_.getFileExtension());
  renaming_preset_.moveFileTo(new_file);
  renaming_preset_ = File();

  reloadPresets();
}

void PresetList::reloadPresets() {
  Array<File> presets;
  if (current_folder_.exists() && current_folder_.isDirectory())
    current_folder_.findChildFiles(presets, File::findFiles, true, vital::kPresetExtensionsList);
  else if (legacy_)
    LoadSave::getAllLegacyPresets(presets);
  else
    LoadSave::getAllPresets(presets);

  setPresets(presets);
}

void PresetList::startIndexScan() {
  // Every row goes to the scan thread, not just the unscanned ones: the thread
  // stats them off the message thread and only opens the presets that are new
  // or whose modification time moved. A warm start therefore costs one stat per
  // preset and zero opens.
  if (preset_rows_.empty())
    return;

  std::vector<File> files;
  files.reserve(preset_rows_.size());
  for (const Row& row : preset_rows_)
    files.push_back(row.file);

  if (index_scan_ == nullptr) {
    preset_info_cache_->loadIndex();
    index_scan_ = std::make_unique<PresetIndexScan>(preset_info_cache_,
                                                   Component::SafePointer<PresetList>(this));
  }

  // A scan already in flight will publish and call back; one more pass after
  // that picks up whatever this reload added. Restarting from here would join a
  // thread that is mid-file.
  if (index_scan_->isThreadRunning()) {
    index_scan_stale_ = true;
    return;
  }

  index_scan_->start(std::move(files), preset_info_cache_->snapshot());
}

void PresetList::presetIndexUpdated() {
  for (Row& row : preset_rows_) {
    PresetInfo info;
    if (preset_info_cache_->lookup(row.path, info)) {
      row.author = String(info.author);
      row.author_lower = String(info.author_lower);
      row.style = String(info.style);
      row.style_lower = String(info.style_lower);
      row.created = info.creation_time;
      row.scanned = true;
    }
  }

  sort();
  filter(filter_string_, filter_styles_);
  redoCache();

  if (index_scan_stale_) {
    index_scan_stale_ = false;
    startIndexScan();
  }
}

void PresetList::shiftSelectedPreset(int indices) {
  int num_presets = numFiltered();
  if (num_presets == 0)
    return;

  int new_index = (getSelectedIndex() + num_presets + indices) % num_presets;
  selected_preset_ = filteredPresetAt(new_index);
  selected_index_cache_ = new_index;
  for (Listener* listener : listeners_)
    listener->newPresetSelected(selected_preset_);
}

void PresetList::selectRandomPreset() {
  const int count = numFiltered();
  if (count == 0)
    return;
  const int current = getSelectedIndex();
  const bool avoid_current = count > 1 && current >= 0 && current < count;
  int next = Random::getSystemRandom().nextInt(count - static_cast<int>(avoid_current));
  if (avoid_current && next >= current)
    ++next;
  shiftSelectedPreset(next - current);
  view_position_ = jlimit(0, std::max(0, getScrollableRange() - getHeight()), next * getRowHeight());
  viewPositionChanged();
  setScrollBarRange();
}

void PresetList::redoCache() {
  if (getWidth() <= 0 || getHeight() <= 0)
    return;

  int max = numFiltered() - kNumCachedRows;
  int position = std::max(0, std::min<int>(cache_position_, max));
  loadBrowserCache(position, position + kNumCachedRows);
}

void PresetList::filter(String filter_string, const std::set<std::string>& styles) {
  filter_string_ = filter_string.toLowerCase();
  filter_styles_ = styles;

  StringArray tokens;
  tokens.addTokens(filter_string_, " ", "");
  tokens.removeEmptyStrings();

  filter_tokens_.clear();
  filter_tokens_.reserve(tokens.size());
  for (int t = 0; t < tokens.size(); ++t)
    filter_tokens_.push_back(tokens[t]);

  filtered_indices_.clear();
  filtered_indices_.reserve(preset_rows_.size());

  // No filesystem call and no allocation inside this loop. Everything it tests
  // was resolved when the index was built, so a full pass over six thousand
  // rows costs well under a millisecond and typing never blocks the message
  // thread.
  for (int i = 0; i < static_cast<int>(preset_rows_.size()); ++i) {
    const Row& row = preset_rows_[i];

    if (!styles.empty()) {
      if (row.style_lower.isEmpty() || styles.count(row.style_lower.toStdString()) == 0)
        continue;
    }

    bool match = true;
    for (int t = 0; t < tokens.size(); ++t) {
      const String& token = tokens[t];
      if (!row.name_lower.contains(token) && !row.author_lower.contains(token) &&
          !row.style_lower.contains(token) && !row.folder_lower.contains(token)) {
        match = false;
        break;
      }
    }

    if (match)
      filtered_indices_.push_back(i);
  }

  num_view_presets_ = static_cast<int>(filtered_indices_.size());

  setScrollBarRange();
  updateSelectedIndex();

  for (Listener* listener : listeners_)
    listener->presetCountChanged(num_view_presets_, static_cast<int>(preset_rows_.size()));
}

void PresetList::updateSelectedIndex() {
  // The render thread reads this cache; filtered_indices_ belongs to the
  // message thread and gets rebuilt on every filter, so it must not be walked
  // from renderOpenGlComponents.
  selected_index_cache_ = -1;
  for (int i = 0; i < numFiltered(); ++i) {
    if (selected_preset_ == filteredPresetAt(i)) {
      selected_index_cache_ = i;
      return;
    }
  }
}
int PresetList::getScrollableRange() {
  int row_height = getRowHeight();
  int title_width = getTitleWidth();
  int presets_height = row_height * numFiltered();
  return std::max(presets_height, getHeight() - title_width);
}

void PresetList::initOpenGlComponents(OpenGlWrapper& open_gl) {
  for (int i = 0; i < kNumCachedRows; ++i) {
    rows_[i].setScissor(true);
    rows_[i].init(open_gl);
    rows_[i].setColor(Colours::white);
  }

  highlight_.init(open_gl);
  hover_.init(open_gl);
  SynthSection::initOpenGlComponents(open_gl);
}

void PresetList::viewPositionChanged() {
  int row_height = getRowHeight();

  int last_cache_position = cache_position_;
  cache_position_ = getViewPosition() / row_height;
  int max = numFiltered() - kNumCachedRows;
  cache_position_ = std::max(0, std::min<int>(cache_position_, max));

  if (std::abs(cache_position_ - last_cache_position) >= kNumCachedRows)
    redoCache();
  else if (last_cache_position < cache_position_)
    loadBrowserCache(last_cache_position + kNumCachedRows, cache_position_ + kNumCachedRows);
  else if (last_cache_position > cache_position_)
    loadBrowserCache(cache_position_, last_cache_position);
}

void PresetList::loadBrowserCache(int start_index, int end_index) {
  int mult = getPixelMultiple();
  int row_height = getRowHeight() * mult;
  int image_width = getWidth() * mult;

  int text_padding = row_height / 2.0f;
  int star_x = text_padding;
  int star_width = kStarWidthPercent * image_width;
  int name_x = star_x + star_width;
  int name_width = kNameWidthPercent * image_width;
  int style_x = name_x + name_width;
  int style_width = kStyleWidthPercent * image_width;
  int author_x = style_x + style_width;
  int author_width = kAuthorWidthPercent * image_width;
  int date_width = kDateWidthPercent * image_width;
  int date_x = image_width - date_width + text_padding;

  end_index = std::min(numFiltered(), end_index);
  Font font = Fonts::instance()->proportional_light().withPointHeight(row_height * 0.5f);

  Path star = Paths::star();
  float star_draw_width = row_height * 0.8f;
  float star_y = (row_height - star_draw_width) / 2.0f;
  Rectangle<float> star_bounds((star_width - star_draw_width) / 2.0f, star_y, star_draw_width, star_draw_width);
  star.applyTransform(star.getTransformToScaleToFit(star_bounds, true));
  PathStrokeType star_stroke(1.0f, PathStrokeType::curved);

  Colour text_color = findColour(Skin::kTextComponentText, true);
  Colour star_unselected = text_color.withMultipliedAlpha(0.5f);
  Colour star_selected = findColour(Skin::kWidgetPrimary1, true);

  for (int i = start_index; i < end_index; ++i) {
    Image row_image(Image::ARGB, image_width, row_height, true);
    Graphics g(row_image);

    const Row& row = preset_rows_[filtered_indices_[i]];
    String name = row.file.getFileNameWithoutExtension();
    String author = row.author;
    String style = row.style;
    if (!style.isEmpty())
      style = style.substring(0, 1).toUpperCase() + style.substring(1);
    String date = row.created > 0 ? Time(row.created).toString(true, false, false) : String();

    if (row.favorite) {
      g.setColour(star_selected);
      g.fillPath(star);
    }
    else
      g.setColour(star_unselected);

    g.strokePath(star, star_stroke);

    // Matched text gets a tinted band behind it so the reason a row survived
    // the filter is visible at a glance. Drawn under the text, so it never
    // fights readability.
    if (!filter_tokens_.empty()) {
      Colour highlight = findColour(Skin::kWidgetPrimary1, true).withAlpha(0.22f);
      g.setColour(highlight);
      highlightTokens(g, font, name, name_x, name_width - 2 * text_padding, row_height);
      highlightTokens(g, font, author, author_x, author_width - 2 * text_padding, row_height);
      highlightTokens(g, font, style, style_x, style_width - 2 * text_padding, row_height);
    }

    g.setColour(text_color);
    g.setFont(font);
    g.drawText(name, name_x, 0, name_width   - 2 * text_padding, row_height, Justification::centredLeft, true);
    g.drawText(style, style_x, 0, style_width - 2 * text_padding, row_height, Justification::centredLeft, true);
    g.drawText(author, author_x, 0, author_width - 2 * text_padding, row_height, Justification::centredLeft, true);
    g.drawText(date, date_x, 0, date_width - 2 * text_padding, row_height, Justification::centredRight, true);

    rows_[i % kNumCachedRows].setOwnImage(row_image);
  }
}

void PresetList::highlightTokens(Graphics& g, const Font& font, const String& text,
                                 int x, int width, int height) {
  if (text.isEmpty() || width <= 0)
    return;

  String lower = text.toLowerCase();
  int right = x + width;
  for (const String& token : filter_tokens_) {
    if (token.isEmpty())
      continue;

    int from = 0;
    while (from < lower.length()) {
      int hit = lower.indexOf(from, token);
      if (hit < 0)
        break;

      int start_x = x + font.getStringWidth(text.substring(0, hit));
      if (start_x >= right)
        break;

      int end_x = start_x + font.getStringWidth(text.substring(hit, hit + token.length()));
      int clipped_end = std::min(end_x, right);
      if (clipped_end > start_x)
        g.fillRect(start_x, 0, clipped_end - start_x, height);

      from = hit + token.length();
    }
  }
}

void PresetList::moveQuadToRow(OpenGlQuad& quad, int row, float y_offset) {
  int row_height = getRowHeight();
  float view_height = getHeight() - (int)getTitleWidth();
  float open_gl_row_height = 2.0f * row_height / view_height;
  float offset = row * open_gl_row_height;

  float y = 1.0f + y_offset - offset;
  quad.setQuad(0, -1.0f, y - open_gl_row_height, 2.0f, open_gl_row_height);
}

void PresetList::renderOpenGlComponents(OpenGlWrapper& open_gl, bool animate) {
  int title_width = getTitleWidth();
  float view_height = getHeight() - title_width;
  int row_height = getRowHeight();
  int num_presets = num_view_presets_;

  int view_position = getViewPosition();
  float y_offset = 2.0f * view_position / view_height;

  Rectangle<int> view_bounds(0, title_width, getWidth(), getHeight() - title_width);
  OpenGlComponent::setViewPort(this, view_bounds, open_gl);

  float image_width = vital::utils::nextPowerOfTwo(getWidth());
  float image_height = vital::utils::nextPowerOfTwo(row_height);
  float width_ratio = image_width / getWidth();
  float height_ratio = image_height / row_height;

  float open_gl_row_height = height_ratio * 2.0f * row_height / view_height;
  int cache_position = std::max(0, std::min(cache_position_, num_presets - kNumCachedRows));
  for (int i = 0; i < kNumCachedRows && i < num_presets; ++i) {
    int row = cache_position + i;
    int cache_index = row % kNumCachedRows;
    float offset = (2.0f * row_height * row) / view_height;
    float y = 1.0f + y_offset - offset;

    Rectangle<int> row_bounds(0, row_height * row - view_position + title_width, getWidth(), row_height);
    OpenGlComponent::setScissorBounds(this, row_bounds, open_gl);

    rows_[cache_index].setTopLeft(-1.0f, y);
    rows_[cache_index].setTopRight(-1.0f + 2.0f * width_ratio, y);
    rows_[cache_index].setBottomLeft(-1.0f, y - open_gl_row_height);
    rows_[cache_index].setBottomRight(-1.0f + 2.0f * width_ratio, y - open_gl_row_height);
    rows_[cache_index].drawImage(open_gl);
  }

  int selected_index = getSelectedIndex();
  if (selected_index >= 0) {
    moveQuadToRow(highlight_, selected_index, y_offset);
    highlight_.setColor(findColour(Skin::kWidgetPrimary1, true).darker(0.8f));
    highlight_.render(open_gl, animate);
  }

  if (hover_preset_ >= 0) {
    moveQuadToRow(hover_, hover_preset_, y_offset);
    hover_.setColor(findColour(Skin::kLightenScreen, true));
    hover_.render(open_gl, animate);
  }

  SynthSection::renderOpenGlComponents(open_gl, animate);
}

void PresetList::destroyOpenGlComponents(OpenGlWrapper& open_gl) {
  for (int i = 0; i < kNumCachedRows; ++i)
    rows_[i].destroy(open_gl);

  highlight_.destroy(open_gl);
  hover_.destroy(open_gl);
  SynthSection::destroyOpenGlComponents(open_gl);
}

PresetBrowser::PresetBrowser(bool legacy) : SynthSection("preset_browser"), legacy_(legacy) {
  save_section_ = nullptr;
  delete_section_ = nullptr;

  addKeyListener(this);

  preset_list_ = std::make_unique<PresetList>();
  preset_list_->setLegacy(legacy_);
  preset_list_->addListener(this);
  addSubSection(preset_list_.get());

  folder_list_ = std::make_unique<SelectionList>();
  folder_list_->addFavoritesOption();
  folder_list_->addListener(this);
  addSubSection(folder_list_.get());
  folder_list_->setPassthroughFolderName(LoadSave::kPresetFolderName);
  std::vector<File> directories = legacy_ ? LoadSave::getLegacyPresetDirectories()
                                          : LoadSave::getPresetDirectories();
  Array<File> selections;
  for (const File& directory : directories)
    selections.add(directory);
  folder_list_->setSelections(selections);

  for (int i = 0; i < LoadSave::kNumPresetStyles; ++i) {
    style_buttons_[i] = std::make_unique<OpenGlToggleButton>(strings::kPresetStyleNames[i]);
    style_buttons_[i]->addListener(this);
    style_buttons_[i]->setLookAndFeel(TextLookAndFeel::instance());
    addAndMakeVisible(style_buttons_[i].get());
    addOpenGlComponent(style_buttons_[i]->getGlComponent());
  }

  store_button_ = std::make_unique<OpenGlToggleButton>("Store");
  addButton(store_button_.get());
  store_button_->setUiButton(true);
  store_button_->setVisible(false);

  random_button_ = std::make_unique<OpenGlShapeButton>("Random preset");
  random_button_->setTooltip("Open a random preset from the current results");
  random_button_->setShape(Paths::dice());
  addButton(random_button_.get());

  preset_text_ = std::make_unique<PlainTextComponent>("Preset", "Preset name");
  addOpenGlComponent(preset_text_.get());
  preset_text_->setFontType(PlainTextComponent::kLight);
  preset_text_->setJustification(Justification::centredLeft);

  author_text_ = std::make_unique<PlainTextComponent>("Author", "Author");
  addOpenGlComponent(author_text_.get());
  author_text_->setFontType(PlainTextComponent::kLight);
  author_text_->setJustification(Justification::centredLeft);

#if !defined(NO_TEXT_ENTRY)
  search_box_ = std::make_unique<OpenGlTextEditor>("Search");
  search_box_->addListener(this);
  search_box_->setSelectAllWhenFocused(true);
  search_box_->setMultiLine(false, false);
  search_box_->setJustification(Justification::centredLeft);
  addAndMakeVisible(search_box_.get());
  addOpenGlComponent(search_box_->getImageComponent());

  comments_ = std::make_unique<OpenGlTextEditor>("Comments");
  comments_->setSelectAllWhenFocused(false);
  comments_->setJustification(Justification::topLeft);
  comments_->setReadOnly(true);
  addAndMakeVisible(comments_.get());
  addOpenGlComponent(comments_->getImageComponent());
  comments_->setMultiLine(true, true);
#endif

  setWantsKeyboardFocus(true);
  setMouseClickGrabsKeyboardFocus(true);
  setSkinOverride(Skin::kPresetBrowser);
}

PresetBrowser::~PresetBrowser() { }

void PresetBrowser::paintBackground(Graphics& g) {
  Rectangle<int> search_rect = getSearchRect();
  Rectangle<int> info_rect = getInfoRect();
  paintBody(g, search_rect);
  paintBorder(g, search_rect);
  paintBody(g, info_rect);
  paintBorder(g, info_rect);

  int left_padding = kLeftPadding * size_ratio_;
  int top_padding = kTopPadding * size_ratio_;
  int middle_padding = kMiddlePadding * size_ratio_;

  int text_x = info_rect.getX() + left_padding;
  int text_width = info_rect.getWidth() - 2 * left_padding;
  int name_y = info_rect.getY() + top_padding;
  int name_height = kNameFontHeight * size_ratio_;
  int author_y = name_y + name_height + middle_padding;
  int author_height = kAuthorFontHeight * size_ratio_;
  int comments_y = author_y + author_height + 2 * middle_padding;

  g.setColour(findColour(Skin::kLightenScreen, true));
  g.drawRect(text_x, author_y, text_width, 1);
  g.drawRect(text_x, comments_y, text_width, 1);

  // Result count, sized off the live search box so it always sits in the gap
  // between the field and the right padding.
  if (search_box_ && preset_count_total_ > 0) {
    Rectangle<int> box = search_box_->getBounds();
    int count_x = box.getRight() + middle_padding;
    int count_width = random_button_->getX() - middle_padding - count_x;
    if (count_width > 0) {
      String count = preset_count_shown_ == preset_count_total_
          ? String(preset_count_total_)
          : String(preset_count_shown_) + "/" + String(preset_count_total_);
      Colour count_color = findColour(Skin::kBodyText, true);
      g.setColour(count_color.withMultipliedAlpha(0.55f));
      g.setFont(Fonts::instance()->proportional_regular().withPointHeight(box.getHeight() * 0.42f));
      g.drawText(count, count_x, box.getY(), count_width, box.getHeight(),
                 Justification::centredRight, false);
    }
  }

  g.setColour(findColour(Skin::kWidgetBackground, true));
  int rounding = findValue(Skin::kWidgetRoundedCorner);
  Rectangle<float> folder_bounds = folder_list_->getBounds().toFloat().expanded(1);
  g.fillRoundedRectangle(folder_bounds, rounding);

  paintChildrenBackgrounds(g);
}

void PresetBrowser::paintBackgroundShadow(Graphics& g) {
  paintTabShadow(g, getSearchRect());
  paintTabShadow(g, getInfoRect());
}

void PresetBrowser::resized() {
  static constexpr float kBrowseWidthRatio = 0.68f;
  static constexpr float kSearchBoxRowHeightRatio = 1.3f;

  SynthSection::resized();

  Colour empty_color = findColour(Skin::kBodyText, true);
  empty_color = empty_color.withAlpha(0.5f * empty_color.getFloatAlpha());

  if (search_box_) {
    search_box_->setTextToShowWhenEmpty(TRANS("Search"), empty_color);
    search_box_->setColour(CaretComponent::caretColourId, findColour(Skin::kTextEditorCaret, true));
    search_box_->setColour(TextEditor::textColourId, findColour(Skin::kBodyText, true));
    search_box_->setColour(TextEditor::highlightedTextColourId, findColour(Skin::kBodyText, true));
    search_box_->setColour(TextEditor::highlightColourId, findColour(Skin::kTextEditorSelection, true));
  }
  if (comments_) {
    comments_->setColour(TextEditor::textColourId, findColour(Skin::kBodyText, true));
    comments_->setColour(TextEditor::highlightedTextColourId, findColour(Skin::kBodyText, true));
    comments_->setColour(TextEditor::highlightColourId, findColour(Skin::kTextEditorSelection, true));
  }

  int padding = findValue(Skin::kLargePadding);
  int preset_list_width = getWidth() * kBrowseWidthRatio;
  preset_list_->setBounds(getWidth() - preset_list_width - padding, 0, preset_list_width, getHeight());
  if (isVisible())
    preset_list_->redoCache();

  Rectangle<int> search_rect = getSearchRect();
  Rectangle<int> info_rect = getInfoRect();
  int top_padding = kTopPadding * size_ratio_;
  int left_padding = kLeftPadding * size_ratio_;
  int middle_padding = kMiddlePadding * size_ratio_;

  int name_y = info_rect.getY() + top_padding;
  int name_height = kNameFontHeight * size_ratio_;
  int author_y = name_y + name_height + middle_padding;
  int author_height = kAuthorFontHeight * size_ratio_;
  int text_x = info_rect.getX() + left_padding;
  int text_width = info_rect.getWidth() - 2 * left_padding;
  preset_text_->setTextSize(name_height);
  preset_text_->setBounds(text_x, name_y - middle_padding, text_width, name_height + 2 * middle_padding);
  author_text_->setTextSize(author_height);
  author_text_->setBounds(text_x, author_y, text_width / 2, author_height + 2 * middle_padding);

  int style_filter_y = search_rect.getY() + top_padding;
  int widget_margin = getWidgetMargin();
  if (search_box_) {
    int search_box_height = kSearchBoxRowHeightRatio * preset_list_->getRowHeight();
    int search_box_x = search_rect.getX() + left_padding;
    // Leave room on the right for the result count.
    int count_width = text_width * 0.30f;
    int search_box_width = std::max(0, text_width - count_width - widget_margin);
    const int dice_size = std::min(search_box_height, count_width / 2);
    random_button_->setBounds(search_rect.getRight() - left_padding - dice_size,
                              search_rect.getY() + top_padding, dice_size, search_box_height);
    search_box_->setBounds(search_box_x, search_rect.getY() + top_padding, search_box_width, search_box_height);

    style_filter_y = search_box_->getBottom() + top_padding;
  }

  int style_button_height = preset_list_->getRowHeight();
  int style_filter_x = search_rect.getX() + left_padding;
  int style_filter_width = search_rect.getWidth() - 2 * left_padding + widget_margin;

  int num_in_row = LoadSave::kNumPresetStyles / 3;
  for (int i = 0; i < LoadSave::kNumPresetStyles; ++i) {
    int column = i % num_in_row;
    int x = style_filter_x + (style_filter_width * column) / num_in_row;
    int next_x = style_filter_x + (style_filter_width * (column + 1)) / num_in_row;
    int width = next_x - x - widget_margin;
    int y = style_filter_y + (i / num_in_row) * (style_button_height + widget_margin);
    style_buttons_[i]->setBounds(x, y, width, style_button_height);
  }

  int folder_y = style_filter_y + 3 * style_button_height + 2 * widget_margin + top_padding + 1;
  folder_list_->setBounds(style_filter_x, folder_y, text_width, search_rect.getBottom() - top_padding - folder_y - 1);

  setCommentsBounds();
}

void PresetBrowser::setCommentsBounds() {
  Rectangle<int> info_rect = getInfoRect();
  int left_padding = kLeftPadding * size_ratio_;
  int top_padding = kTopPadding * size_ratio_;
  int top_info_height = (kNameFontHeight + kAuthorFontHeight + kMiddlePadding * 4) * size_ratio_;
  int width = info_rect.getWidth() - 2 * left_padding;

  int comments_x = info_rect.getX() + left_padding;
  int comments_y = info_rect.getY() + top_info_height + top_padding;
  int comments_height = info_rect.getBottom() - comments_y - top_padding;
  if (store_button_->isVisible()) {
    int store_height = kStoreHeight * size_ratio_;
    int store_y = info_rect.getBottom() - store_height - top_padding;
    store_button_->setBounds(comments_x, store_y, width, store_height);
    comments_height -= store_height + top_padding / 2;
  }
  if (comments_)
    comments_->setBounds(comments_x, comments_y, width, comments_height);
}

void PresetBrowser::renderOpenGlComponents(OpenGlWrapper& open_gl, bool animate) {
  int sub_index = 0;
  for (auto& sub_section : sub_sections_) {
    if (sub_section->isVisible() && !sub_section->isAlwaysOnTop()) {
      sub_section->renderOpenGlComponents(open_gl, animate);
    }
    sub_index++;
  }

  int component_index = 0;
  for (auto& open_gl_component : open_gl_components_) {
    if (open_gl_component->isVisible() && !open_gl_component->isAlwaysOnTop()) {
      open_gl_component->render(open_gl, animate);
    }
    component_index++;
  }

  for (auto& sub_section : sub_sections_) {
    if (sub_section->isVisible() && sub_section->isAlwaysOnTop()) {
      sub_section->renderOpenGlComponents(open_gl, animate);
    }
  }

  component_index = 0;
  for (auto& open_gl_component : open_gl_components_) {
    if (open_gl_component->isVisible() && open_gl_component->isAlwaysOnTop()) {
      open_gl_component->render(open_gl, animate);
    }
    component_index++;
  }
}

void PresetBrowser::visibilityChanged() {
  SynthSection::visibilityChanged();
  if (search_box_)
    search_box_->setText("");

  if (isVisible()) {
    if (library_dirty_)
      loadPresets();
    preset_list_->redoCache();
    folder_list_->redoCache();
    more_author_presets_.clear();

    try {
      json available = LoadSave::getAvailablePacks();
      json available_packs = available["packs"];
      for (auto& pack : available_packs) {
        if (pack.count("Presets") == 0)
          continue;

        bool purchased = false;
        if (pack.count("Purchased"))
          purchased = pack["Purchased"];
        if (purchased)
          continue;

        std::string author_data = pack["Author"];
        StringArray authors;
        authors.addTokens(author_data, ",", "");
        for (const String& author : authors)
          more_author_presets_.insert(author.removeCharacters(" ._").toLowerCase().toStdString());
      }
    }
    catch (const json::exception& e) {
    }
  }

  loadPresetInfo();
}

Rectangle<int> PresetBrowser::getSearchRect() {
  Rectangle<int> info_rect = getInfoRect();
  int padding = findValue(Skin::kLargePadding);
  int y = info_rect.getBottom() + padding;
  return Rectangle<int>(0, y, info_rect.getWidth(), getHeight() - y);
}

Rectangle<int> PresetBrowser::getInfoRect() {
  static constexpr float kInfoHeightRatio = 0.43f;
  int width = preset_list_->getX() - findValue(Skin::kLargePadding);
  int height = getHeight() * kInfoHeightRatio;
  return Rectangle<int>(0, 0, width, height);
}

void PresetBrowser::loadPresets() {
  library_dirty_ = false;
  if (search_box_)
    search_box_->setText("");
  preset_list_->reloadPresets();
  preset_list_->filter("", std::set<std::string>());

  std::vector<File> directories = legacy_ ? LoadSave::getLegacyPresetDirectories()
                                          : LoadSave::getPresetDirectories();
  Array<File> selections;
  for (const File& directory : directories)
    selections.add(directory);
  folder_list_->setSelections(selections);
}

void PresetBrowser::invalidateLibrary() {
  library_dirty_ = true;
  if (isShowing())
    loadPresets();
}

void PresetBrowser::filterPresets() {
  std::set<std::string> styles;
  for (int i = 0; i < LoadSave::kNumPresetStyles; ++i) {
    if (style_buttons_[i]->getToggleState()) {
      String name = strings::kPresetStyleNames[i];
      styles.insert(name.toLowerCase().toStdString());
    }
  }

  preset_list_->filter(search_box_->getText(), styles);
  preset_list_->redoCache();
}

void PresetBrowser::textEditorTextChanged(TextEditor& editor) {
  filterPresets();
}

void PresetBrowser::textEditorEscapeKeyPressed(TextEditor& editor) {
  editor.setText("");
}

void PresetBrowser::save(File preset) {
  invalidateLibrary();
}

void PresetBrowser::fileDeleted(File saved_file) {
  invalidateLibrary();
}

void PresetBrowser::buttonClicked(Button* clicked_button) {
  if (clicked_button == random_button_.get())
    preset_list_->selectRandomPreset();
  else if (clicked_button == store_button_.get()) {
    String encoded_author = URL::addEscapeChars(author_text_->getText().toStdString(), true);
    encoded_author = encoded_author.replace("+", "%2B");

    URL url(String(kPresetStoreUrl) + encoded_author);
    url.launchInDefaultBrowser();
  }
  else
    filterPresets();
}

bool PresetBrowser::keyPressed(const KeyPress &key, Component *origin) {
  if (!isVisible())
    return search_box_->hasKeyboardFocus(true);

  if (key.getKeyCode() == KeyPress::escapeKey) {
    for (Listener* listener : listeners_)
      listener->hidePresetBrowser();
    return true;
  }
  if (key.getKeyCode() == KeyPress::upKey || key.getKeyCode() == KeyPress::leftKey) {
    loadPrevPreset();
    return true;
  }
  if (key.getKeyCode() == KeyPress::downKey || key.getKeyCode() == KeyPress::rightKey) {
    loadNextPreset();
    return true;
  }
  return search_box_->hasKeyboardFocus(true);
}

bool PresetBrowser::keyStateChanged(bool is_key_down, Component *origin) {
  if (is_key_down)
    return search_box_->hasKeyboardFocus(true);
  return false;
}

void PresetBrowser::jumpToPreset(int indices) {
  static const LoadSave::FileSorterAscending kFileSorter;

  File parent = external_preset_.getParentDirectory();
  if (parent.exists()) {
    Array<File> presets;
    parent.findChildFiles(presets, File::findFiles, false,
                          String("*.") + vital::kPresetExtension + ";*." + vital::kLegacyPresetExtension);
    if (presets.isEmpty())
      return;
    presets.sort(kFileSorter);
    int index = presets.indexOf(external_preset_);
    index = (index + indices + presets.size()) % presets.size();

    File new_preset = presets[index];
    loadFromFile(new_preset);
    externalPresetLoaded(new_preset);
  }
  else {
    if (library_dirty_)
      loadPresets();
    preset_list_->shiftSelectedPreset(indices);
  }
}

void PresetBrowser::loadPrevPreset() {
  jumpToPreset(-1);
}

void PresetBrowser::loadNextPreset() {
  jumpToPreset(1);
}

void PresetBrowser::externalPresetLoaded(File file) {
  external_preset_ = file;
  setPresetInfo(file);
}

bool PresetBrowser::loadFromFile(File& preset) {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return false;

  SynthBase* synth = parent->getSynth();
  std::string error;
  if (synth->loadFromFile(preset, error)) {
    setPresetInfo(preset);
    synth->setPresetName(preset.getFileNameWithoutExtension());
    synth->setAuthor(author_);

    String comments = parent->getSynth()->getComments();
    int comments_font_size = kCommentsFontHeight * size_ratio_;
    if (comments_) {
      comments_->setText(comments);
      comments_->setFont(Fonts::instance()->proportional_light().withPointHeight(comments_font_size));
      comments_->redoImage();
    }
    return true;
  }
  return false;
}

void PresetBrowser::loadPresetInfo() {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return;

  Colour background = findColour(Skin::kBody, true);
  Colour lighten = findColour(Skin::kLightenScreen, true);
  lighten = background.overlaidWith(lighten);
  Colour regular_text = findColour(Skin::kBodyText, true);

  String preset = parent->getSynth()->getPresetName();
  if (preset.isEmpty()) {
    preset_text_->setText("Preset name");
    preset_text_->setColor(lighten);
  }
  else {
    preset_text_->setText(preset);
    preset_text_->setColor(regular_text);
  }

  String author = parent->getSynth()->getAuthor();
  if (author.isEmpty()) {
    author_text_->setText("Author");
    author_text_->setColor(lighten);
  }
  else {
    author_text_->setText(author);
    author_text_->setColor(regular_text);
  }

  String comments = parent->getSynth()->getComments();
  int comments_font_size = kCommentsFontHeight * size_ratio_;
  if (comments_) {
    comments_->setText(comments);
    comments_->setFont(Fonts::instance()->proportional_light().withPointHeight(comments_font_size));
    comments_->redoImage();
  }
}

void PresetBrowser::setPresetInfo(File& preset) {
  if (preset.exists()) {
    try {
      json parsed_json_state = json::parse(preset.loadFileAsString().toStdString(), nullptr, false);
      author_ = LoadSave::getAuthorFromFile(preset);
      license_ = LoadSave::getLicense(parsed_json_state);
    }
    catch (const json::exception& e) {
    }
  }
}

void PresetBrowser::addListener(Listener* listener) {
  listeners_.push_back(listener);
}

void PresetBrowser::setSaveSection(SaveSection* save_section) {
  save_section_ = save_section;
  save_section_->addSaveListener(this);
}

void PresetBrowser::setDeleteSection(DeleteSection* delete_section) {
  delete_section_ = delete_section;
  delete_section_->addDeleteListener(this);
}

void PresetBrowser::newSelection(File selection) {
  if (selection.exists() && selection.isDirectory())
    preset_list_->setCurrentFolder(selection);
}

void PresetBrowser::allSelected() {
  Array<File> presets;
  if (legacy_)
    LoadSave::getAllLegacyPresets(presets);
  else
    LoadSave::getAllPresets(presets);
  preset_list_->setPresets(presets);
}

void PresetBrowser::favoritesSelected() {
  Array<File> presets;
  if (legacy_)
    LoadSave::getAllLegacyPresets(presets);
  else
    LoadSave::getAllPresets(presets);

  Array<File> favorites;
  std::set<std::string> favorite_lookup = LoadSave::getFavorites();

  for (const File& file : presets) {
    if (favorite_lookup.count(file.getFullPathName().toStdString()))
      favorites.add(file);
  }
  preset_list_->setPresets(favorites);
}

PresetMenu::PresetMenu() : SynthSection("preset_menu"),
                           generation_(0), legacy_(false) {
  addKeyListener(this);
  // Everything outside the panel belongs to a closing area so a click there
  // dismisses the menu; everything inside must not reach the synth behind it.
  setInterceptsMouseClicks(true, true);

  folder_list_ = std::make_unique<SelectionList>();
  folder_list_->setPassthroughFolderName(LoadSave::kPresetFolderName);
  folder_list_->setHoverOnly();
  folder_list_->setHoverCallback([this](const File& file) { hoveredFolder(file); });
  addSubSection(folder_list_.get());
  folder_list_->setAlwaysOnTop(true);

  preset_list_ = std::make_unique<SelectionList>();
  preset_list_->setPresetRows();
  preset_list_->addListener(this);
  addSubSection(preset_list_.get());
  preset_list_->setAlwaysOnTop(true);

  // Registered after both lists are sections: the panel is a plain OpenGL child,
  // so it renders in the first GL pass and the always-on-top lists land over it.
  addOpenGlComponent(&menu_panel_);

  for (int i = 0; i < 4; ++i) {
    addAndMakeVisible(closing_areas_[i]);
    closing_areas_[i].addListener(this);
  }

  setWantsKeyboardFocus(true);
  setMouseClickGrabsKeyboardFocus(true);
  setSkinOverride(Skin::kPopupBrowser);
}

PresetMenu::~PresetMenu() {
  if (scan_pool_)
    scan_pool_->removeAllJobs(true, -1);
  cancelPendingUpdate();
}

void PresetMenu::setPosition(Point<int> position, Rectangle<int> bounds) {
  float ratio = std::max(0.5f, getSizeRatio());
  int margin = static_cast<int>(std::round(14.0f * ratio));
  int width = std::min<int>(static_cast<int>(std::round(kMenuWidth * ratio)),
                            bounds.getWidth() - 2 * margin);
  int height = std::min<int>(static_cast<int>(std::round(kMenuHeight * ratio)),
                             bounds.getHeight() - 2 * margin);

  int x = position.x;
  int y = position.y;
  if (x + width > bounds.getRight() - margin)
    x = bounds.getRight() - margin - width;
  if (y + height > bounds.getBottom() - margin)
    y = bounds.getBottom() - margin - height;

  x = std::max(bounds.getX() + margin, x);
  y = std::max(bounds.getY() + margin, y);

  Rectangle<int> panel(x, y, std::max(0, width), std::max(0, height));
  bool panel_changed = menu_bounds_ != panel;
  bool size_changed = getWidth() != bounds.getWidth() || getHeight() != bounds.getHeight();
  menu_bounds_ = panel;
  setBounds(bounds);
  if (panel_changed && !size_changed)
    resized();
  else if (!size_changed)
    redoPanel();
}

void PresetMenu::redoPanel() {
  if (menu_bounds_.isEmpty())
    return;

  menu_panel_.setBounds(menu_bounds_);
  int divider_x = -1;
  if (!divider_bounds_.isEmpty())
    divider_x = divider_bounds_.getX() - menu_bounds_.getX();

  menu_panel_.setPanel(findColour(Skin::kBody, true), findColour(Skin::kBorder, true),
                       findColour(Skin::kLightenScreen, true), findColour(Skin::kWidgetBackground, true),
                       findValue(Skin::kBodyRounding), findValue(Skin::kWidgetRoundedCorner),
                       divider_x);
}

void PresetMenu::resized() {
  SynthSection::resized();

  Rectangle<int> bounds = menu_bounds_.getIntersection(getLocalBounds());
  if (bounds.isEmpty())
    return;

  closing_areas_[0].setBounds(0, 0, bounds.getX(), getHeight());
  closing_areas_[1].setBounds(bounds.getRight(), 0, getWidth() - bounds.getRight(), getHeight());
  closing_areas_[2].setBounds(0, 0, getWidth(), bounds.getY());
  closing_areas_[3].setBounds(0, bounds.getBottom(), getWidth(), getHeight() - bounds.getBottom());

  int folder_width = static_cast<int>(std::round(bounds.getWidth() * kFolderWidthRatio));
  int list_top = bounds.getY() + static_cast<int>(std::round(10.0f * size_ratio_));
  int list_height = bounds.getBottom() - list_top - 1;

  folder_list_->setBounds(bounds.getX() + 1, list_top, folder_width - 1, list_height);
  preset_list_->setBounds(bounds.getX() + folder_width + 1, list_top,
                          bounds.getWidth() - folder_width - 2, list_height);
  divider_bounds_ = Rectangle<int>(bounds.getX() + folder_width, list_top, 1, list_height);
  redoPanel();
}

void PresetMenu::showMenu(bool legacy) {
  stopTimer();
  ++generation_;
  pending_folder_ = File();
  shown_folder_ = File();
  legacy_ = legacy;

  showListings();
  refreshLibrary(legacy);
}

void PresetMenu::refreshLibrary(bool legacy) {
  int index = static_cast<int>(legacy);
  if (scan_pending_[index])
    return;
  scan_pending_[index] = true;
  if (!scan_pool_)
    scan_pool_ = std::make_unique<ThreadPool>(1);

  scan_pool_->addJob([this, legacy, index] {
    auto contents = std::make_unique<Contents>();
    auto folders = legacy ? LoadSave::getLegacyPresetDirectories() : LoadSave::getPresetDirectories();
    for (const File& folder : folders) {
      if (auto* job = ThreadPoolJob::getCurrentThreadPoolJob()) {
        if (job->shouldExit())
          return;
      }
      Array<File> files;
      folder.findChildFiles(files, File::findFiles, true, vital::kPresetExtensionsList);
      contents->folders.add(folder);
      if (legacy || folder.getParentDirectory() != LoadSave::getDataDirectory().getChildFile("Factory/Presets") ||
          !folder.getParentDirectory().getNumberOfChildFiles(File::findFiles, vital::kPresetExtensionsList))
        contents->all.addArray(files);
      contents->by_folder.emplace(folder.getFullPathName(), std::move(files));
    }
    {
      ScopedLock lock(scan_result_lock_);
      scan_results_[index] = std::move(contents);
    }
    triggerAsyncUpdate();
  });
}

void PresetMenu::handleAsyncUpdate() {
  std::unique_ptr<Contents> results[2];
  {
    ScopedLock lock(scan_result_lock_);
    for (int i = 0; i < 2; ++i)
      results[i] = std::move(scan_results_[i]);
  }
  for (int i = 0; i < 2; ++i) {
    auto& updated = results[i];
    if (!updated)
      continue;
    scan_pending_[i] = false;
    auto& current = libraries_[i];
    if (current && current->folders == updated->folders && current->all == updated->all)
      continue;

    bool folders_changed = !current || current->folders != updated->folders;
    current = std::move(updated);
    if (i != static_cast<int>(legacy_) || !isVisible())
      continue;
    if (folders_changed) {
      stopTimer();
      pending_folder_ = File();
      showListings();
    }
    else {
      File folder = shown_folder_;
      shown_folder_ = File();
      if (folder == File()) {
        ScopedLock lock(listing_lock_);
        preset_list_->setSelections(current->all, true);
      }
      else
        setFolder(folder);
    }
  }
}

void PresetMenu::showListings() {
  ScopedLock lock(listing_lock_);
  const auto& library = libraries_[static_cast<int>(legacy_)];
  folder_list_->setSelections(library ? library->folders : Array<File>(), true);
  preset_list_->setSelections(library ? library->all : Array<File>(), true);
  shown_folder_ = File();
}

void PresetMenu::hoveredFolder(const File& folder) {
  if (folder == pending_folder_)
    return;

  pending_folder_ = folder;
  stopTimer();

  if (folder != File() && folder != shown_folder_)
    startTimer(kHoverDelayMs);
}

void PresetMenu::timerCallback() {
  stopTimer();
  if (pending_folder_ == File() || !isVisible())
    return;

  setFolder(pending_folder_);
}

void PresetMenu::setFolder(const File& folder) {
  if (folder == shown_folder_)
    return;

  const auto& library = libraries_[static_cast<int>(legacy_)];
  if (!library)
    return;
  auto presets = library->by_folder.find(folder.getFullPathName());
  if (presets == library->by_folder.end())
    return;
  shown_folder_ = folder;
  ScopedLock lock(listing_lock_);
  preset_list_->setSelections(presets->second, true);
}

void PresetMenu::newSelection(File selection) {
  if (selection == File())
    return;

  File preset = selection;
  if (preset_callback_)
    preset_callback_(preset);

  // SelectionList reports the press, not the release. Hiding here would drop the
  // release onto whatever sits under the cursor, so the panel stays up long
  // enough to swallow it; a second open in the meantime bumps the generation and
  // cancels this hide.
  int generation = generation_;
  Component::SafePointer<PresetMenu> safe_this(this);
  Timer::callAfterDelay(140, [safe_this, generation]() mutable {
    if (safe_this != nullptr && safe_this->generation_ == generation)
      safe_this->dismiss();
  });
}

void PresetMenu::dismiss() {
  if (close_callback_) {
    close_callback_();
    return;
  }
  setVisible(false);
}

void PresetMenu::closingAreaClicked(PopupClosingArea* closing_area, const MouseEvent& e) {
  dismiss();
}

void PresetMenu::visibilityChanged() {
  if (isVisible() && isShowing()) {
    grabKeyboardFocus();
  }
  else {
    stopTimer();
    pending_folder_ = File();
  }

  SynthSection::visibilityChanged();
}

void PresetMenu::focusLost(FocusChangeType cause) {
  // Clicking a row can hand keyboard focus to the list itself; that is still the
  // menu working, not the menu being dismissed.
  Component* focused = Component::getCurrentlyFocusedComponent();
  if (focused != nullptr && isParentOf(focused))
    return;

  // A press inside the panel can also drop focus to nothing for the duration of
  // the click. The pointer determines whether the interaction left the menu:
  // decides: only leave when it is outside the panel.
  Point<int> mouse = getLocalPoint(nullptr, Desktop::getInstance().getMainMouseSource()
                                              .getScreenPosition().roundToInt());
  if (menu_bounds_.contains(mouse))
    return;

  dismiss();
}

bool PresetMenu::keyPressed(const KeyPress& key, Component* origin) {
  if (key == KeyPress::escapeKey) {
    dismiss();
    return true;
  }
  return false;
}
