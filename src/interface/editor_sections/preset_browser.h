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

#pragma once

#include "JuceHeader.h"
#include <atomic>
#include <cstdlib>
#include <memory>
#include <unordered_map>
#include "delete_section.h"
#include "load_save.h"
#include "open_gl_image.h"
#include "open_gl_image_component.h"
#include "open_gl_multi_image.h"
#include "open_gl_multi_quad.h"
#include "overlay.h"
#include "popup_browser.h"
#include "save_section.h"
#include "synth_section.h"

class PresetList;

// Everything the browser sorts or filters on, per preset, resolved once.
//
// Reading a preset's author means opening the file. On this machine 6114 opens
// measured 91.5 s -- the search box froze for over a minute on its first
// keystroke, because filter() asks for the author of every preset. The style
// filter cost another 1.4 s of opens and 5 KB reads.
//
// So the values live in Documents\AURIXON\User\preset_index.tsv and the file
// set is scanned at most once, off the message thread. Subsequent launches read
// one text file. Entries whose modification time no longer matches the disk are
// treated as unscanned and get picked up by the next scan.
struct PresetInfo {
  std::string name_lower;
  std::string author;
  std::string author_lower;
  std::string style;
  std::string style_lower;
  juce::int64 modified_time = 0;
  juce::int64 creation_time = 0;
  bool scanned = false;
};

class PresetInfoCache {
  public:
    using Map = std::unordered_map<std::string, PresetInfo>;

    PresetInfoCache();

    static std::string key(const File& preset);
    static File getIndexFile();
    static PresetInfo scanFile(const File& preset);

    // Replaces the whole view. The message thread only ever reads through
    // snapshot(), so the scan thread can publish without a lock.
    void publish(std::shared_ptr<const Map> map);
    std::shared_ptr<const Map> snapshot() const { return std::atomic_load(&snapshot_); }

    // Copies the entry out. Never hands back a pointer into the map, because
    // the scan thread can publish a fresh snapshot at any moment.
    bool lookup(const std::string& path, PresetInfo& info) const;

    void loadIndex();
    void saveIndex() const;

    // Reads the on-disk index into an existing map without touching the
    // published snapshot. saveIndex() merges through it so the two browser
    // instances (AURIXON and LEGACY) never drop each other's entries.
    static void readIndexFile(const File& file, Map& map);

  private:
    std::shared_ptr<const Map> snapshot_;
};

// Resolves author and style for presets the index does not know yet. Runs off
// the message thread because a cold scan is thousands of file opens; the
// message thread only ever reads the published snapshot.
class PresetIndexScan : public Thread {
  public:
    PresetIndexScan(std::shared_ptr<PresetInfoCache> cache, Component::SafePointer<PresetList> owner) :
        Thread("PresetIndexScan"), cache_(std::move(cache)), owner_(owner) { }

    ~PresetIndexScan() override {
      signalThreadShouldExit();
      stopThread(4000);
    }

    void start(std::vector<File> files, std::shared_ptr<const PresetInfoCache::Map> known) {
      if (files.empty())
        return;
      files_ = std::move(files);
      known_ = std::move(known);
      startThread();
    }

    void run() override;

  private:
    void publish(PresetInfoCache::Map& map);

    std::shared_ptr<PresetInfoCache> cache_;
    Component::SafePointer<PresetList> owner_;
    std::vector<File> files_;
    std::shared_ptr<const PresetInfoCache::Map> known_;
};

class PresetList : public SynthSection, public TextEditor::Listener, ScrollBar::Listener {
  public:
    class Listener {
      public:
        virtual ~Listener() { }

        virtual void newPresetSelected(File preset) = 0;
        virtual void deleteRequested(File preset) = 0;

        // Fired after every filter pass so the browser can show "12 of 6104".
        virtual void presetCountChanged(int /*shown*/, int /*total*/) { }
    };

    enum Column {
      kNone,
      kStar,
      kName,
      kStyle,
      kAuthor,
      kDate,
      kNumColumns
    };

    enum MenuOptions {
      kCancel,
      kOpenFileLocation,
      kRename,
      kDelete,
      kNumMenuOptions
    };

    static constexpr int kNumCachedRows = 50;
    static constexpr float kRowSizeHeightPercent = 0.04f;
    static constexpr float kStarWidthPercent = 0.04f;
    static constexpr float kNameWidthPercent = 0.35f;
    static constexpr float kStyleWidthPercent = 0.18f;
    static constexpr float kAuthorWidthPercent = 0.25f;
    static constexpr float kDateWidthPercent = 0.18f;
    static constexpr float kScrollSensitivity = 200.0f;


    PresetList();

    void paintBackground(Graphics& g) override;
    void paintBackgroundShadow(Graphics& g) override { paintTabShadow(g); }
    void resized() override;

    void setPresets(Array<File> presets);
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel) override;
    int getRowFromPosition(float mouse_position);
    int getRowHeight() { return getHeight() * kRowSizeHeightPercent; }
    void mouseMove(const MouseEvent& e) override;
    void mouseExit(const MouseEvent& e) override;
    void respondToMenuCallback(int result);
    void menuClick(const MouseEvent& e);
    void leftClick(const MouseEvent& e);

    void mouseDown(const MouseEvent& e) override;

    void textEditorReturnKeyPressed(TextEditor& text_editor) override;
    void textEditorFocusLost(TextEditor& text_editor) override;
    void textEditorEscapeKeyPressed(TextEditor& editor) override;

    void scrollBarMoved(ScrollBar* scroll_bar, double range_start) override;
    void setScrollBarRange();

    void finishRename();
    void reloadPresets();
    void shiftSelectedPreset(int indices);
    void selectRandomPreset();

    void redoCache();
    void filter(String filter_string, const std::set<std::string>& styles);
    int getSelectedIndex() { return selected_index_cache_; }
    void updateSelectedIndex();
    int getScrollableRange();

    void initOpenGlComponents(OpenGlWrapper& open_gl) override;
    void renderOpenGlComponents(OpenGlWrapper& open_gl, bool animate) override;
    void destroyOpenGlComponents(OpenGlWrapper& open_gl) override;
    void addListener(Listener* listener) {
      listeners_.push_back(listener);
    }
    void setCurrentFolder(const File& folder) {
      current_folder_ = folder;
      reloadPresets();
    }
    void setLegacy(bool legacy) { legacy_ = legacy; }
    bool isLegacy() const { return legacy_; }

  private:
    // One preset, with every sort and filter key already resolved. filter()
    // walks this with no allocation and no filesystem access at all, which is
    // what makes typing land inside a frame instead of a minute.
    struct Row {
      File file;
      std::string path;
      String name_lower;
      String author;
      String author_lower;
      String style;
      String style_lower;
      String folder_lower;
      juce::int64 created = 0;
      bool favorite = false;
      bool scanned = false;
    };

    void viewPositionChanged();
    int getViewPosition() {
      int view_height = getHeight() - getTitleWidth();
      return std::max(0, std::min<int>(num_view_presets_ * getRowHeight() - view_height, view_position_));
    }
    void loadBrowserCache(int start_index, int end_index);
    void highlightTokens(Graphics& g, const Font& font, const String& text,
                         int x, int width, int height);
    void moveQuadToRow(OpenGlQuad& quad, int row, float y_offset);
    void sort();
    void startIndexScan();

    int numFiltered() const { return static_cast<int>(filtered_indices_.size()); }
    const File& filteredPresetAt(int index) const { return preset_rows_[filtered_indices_[index]].file; }

    std::vector<Listener*> listeners_;
    std::vector<Row> preset_rows_;
    int num_view_presets_;
    std::vector<int> filtered_indices_;
    std::vector<String> filter_tokens_;
    std::set<std::string> favorites_;
    std::unique_ptr<OpenGlTextEditor> rename_editor_;
    std::unique_ptr<OpenGlScrollBar> scroll_bar_;
    String filter_string_;
    std::set<std::string> filter_styles_;
    File selected_preset_;
    int selected_index_cache_;
    File renaming_preset_;
    File current_folder_;
    bool legacy_;
    int hover_preset_;
    int click_preset_;

    std::shared_ptr<PresetInfoCache> preset_info_cache_;
    std::unique_ptr<PresetIndexScan> index_scan_;
    bool index_scan_stale_;

    Component browse_area_;
    int cache_position_;
    OpenGlImage rows_[kNumCachedRows];
    OpenGlQuad highlight_;
    OpenGlQuad hover_;
    float view_position_;
    Column sort_column_;
    bool sort_ascending_;

  public:
    void presetIndexUpdated();
};

class PresetBrowser : public SynthSection,
                      public PresetList::Listener,
                      public TextEditor::Listener,
                      public KeyListener,
                      public SaveSection::Listener,
                      public DeleteSection::Listener,
                      public SelectionList::Listener {
  public:
    static constexpr int kLeftPadding = 24;
    static constexpr int kTopPadding = 24;
    static constexpr int kMiddlePadding = 15;
    static constexpr int kNameFontHeight = 26;
    static constexpr int kAuthorFontHeight = 19;
    static constexpr int kStoreHeight = 33;
    static constexpr int kCommentsFontHeight = 15;

    class Listener {
      public:
        virtual ~Listener() { }

        virtual void newPresetSelected(File preset) = 0;
        virtual void deleteRequested(File preset) = 0;
        virtual void hidePresetBrowser() = 0;
    };

    PresetBrowser(bool legacy = false);
    ~PresetBrowser();

    void paintBackground(Graphics& g) override;
    void paintBackgroundShadow(Graphics& g) override;
    void resized() override;
    void buttonClicked(Button* clicked_button) override;
    bool keyPressed(const KeyPress &key, Component *origin) override;
    bool keyStateChanged(bool is_key_down, Component *origin) override;
    void visibilityChanged() override;
    void renderOpenGlComponents(OpenGlWrapper& open_gl, bool animate) override;

    Rectangle<int> getSearchRect();
    Rectangle<int> getInfoRect();

    void filterPresets();
    void textEditorTextChanged(TextEditor& editor) override;
    void textEditorEscapeKeyPressed(TextEditor& editor) override;

    void newPresetSelected(File preset) override {
      for (Listener* listener : listeners_)
        listener->newPresetSelected(preset);
      loadPresetInfo();

      String author = author_text_->getText();
      store_button_->setText("Get more presets by " + author);
      bool visible = more_author_presets_.count(author.removeCharacters(" _.").toLowerCase().toStdString());
      bool was_visible = store_button_->isVisible();
      store_button_->setVisible(visible);
      if (was_visible != visible)
        setCommentsBounds();
    }

    void deleteRequested(File preset) override {
      for (Listener* listener : listeners_)
        listener->deleteRequested(preset);
    }

    void invalidateLibrary();
    void save(File preset) override;
    void fileDeleted(File deleted_file) override;

    void jumpToPreset(int indices);
    void loadNextPreset();
    void loadPrevPreset();
    void externalPresetLoaded(File file);
    void clearExternalPreset() { external_preset_ = File(); }

    // For a preset loaded from outside this browser (the header's preset menu):
    // re-read the info pane from the synth and repaint. No second load.
    void showLoadedPresetInfo() {
      loadPresetInfo();
      repaintBackground();
    }

    void addListener(Listener* listener);
    void setSaveSection(SaveSection* save_section);
    void setDeleteSection(DeleteSection* delete_section);

    void newSelection(File selection) override;
    void allSelected() override;
    void favoritesSelected() override;
    void doubleClickedSelected(File selection) override { }

    void presetCountChanged(int shown, int total) override {
      if (shown == preset_count_shown_ && total == preset_count_total_)
        return;
      preset_count_shown_ = shown;
      preset_count_total_ = total;
      // Vital paints sections into FullInterface's background image, so a plain
      // repaint() on this component would not reach the screen.
      repaintBackground();
    }

  private:
    void loadPresets();
    bool loadFromFile(File& preset);
    void loadPresetInfo();
    void setCommentsBounds();
    void setPresetInfo(File& preset);

    std::vector<Listener*> listeners_;
    std::unique_ptr<PresetList> preset_list_;
    std::unique_ptr<OpenGlTextEditor> search_box_;
    std::unique_ptr<SelectionList> folder_list_;
    std::unique_ptr<PlainTextComponent> preset_text_;
    std::unique_ptr<PlainTextComponent> author_text_;
    std::unique_ptr<OpenGlToggleButton> style_buttons_[LoadSave::kNumPresetStyles];
    std::unique_ptr<OpenGlToggleButton> store_button_;
    std::unique_ptr<OpenGlShapeButton> random_button_;

    SaveSection* save_section_;
    DeleteSection* delete_section_;

    std::unique_ptr<OpenGlTextEditor> comments_;
    bool legacy_;
    bool library_dirty_ = true;
    int preset_count_shown_ = 0;
    int preset_count_total_ = 0;
    File external_preset_;
    String author_;
    String license_;
    std::set<std::string> more_author_presets_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PresetBrowser)
};

// Preset list as a right-click menu.
//
// Right-clicking the preset name in the header opens this for the AURIXON
// library; right-clicking the LEGACY button opens it for Documents\Vital. The
// left column is the same folder list the browser shows in its lower left. Rest
// the pointer on a folder for kHoverDelayMs and that folder's presets fill the
// right column, so walking the tree reads like a nested menu.
//
// The data comes from preset_index.tsv, not from a fresh directory walk: 6103
// legacy presets enumerate in ~0.3 s and this menu has to open on mouse-up. The
// index is written by the browsers, so a fresh install with no index falls back
// to LoadSave::getAllPresets().
// The panel behind the preset menu lives on the GL layer, not in FullInterface's
// background image: the sections under it draw their own quads above that image,
// so a panel painted into it ends up underneath the knobs it is meant to cover.
class PresetMenuPanel : public OpenGlImageComponent {
  public:
    PresetMenuPanel() : OpenGlImageComponent("preset_menu_body"), body_(), border_(), divider_(),
                        column_(), rounding_(0.0f), column_rounding_(0.0f), divider_x_(-1) {
      // The lists sit above the panel in the GL pass but under it in z-order, so
      // the panel must stay out of the way of every mouse event.
      setInterceptsMouseClicks(false, false);
    }

    void setPanel(Colour body, Colour border, Colour divider, Colour column, float rounding,
                  float column_rounding, int divider_x) {
      if (body_ == body && border_ == border && divider_ == divider && column_ == column &&
          rounding_ == rounding && column_rounding_ == column_rounding && divider_x_ == divider_x &&
          image_size_ == Point<int>(getWidth(), getHeight()))
        return;
      image_size_ = Point<int>(getWidth(), getHeight());
      body_ = body;
      border_ = border;
      divider_ = divider;
      column_ = column;
      rounding_ = rounding;
      column_rounding_ = column_rounding;
      divider_x_ = divider_x;
      redrawImage(true);
    }

    void paintToImage(Graphics& g) override {
      Rectangle<float> area(0.0f, 0.0f, (float)getWidth(), (float)getHeight());
      g.setColour(body_);
      g.fillRoundedRectangle(area, rounding_);

      // Folder column, matching the widget box the browser paints behind its own
      // folder list.
      if (divider_x_ > 4) {
        Rectangle<float> column(2.0f, 2.0f, (float)divider_x_ - 4.0f, (float)getHeight() - 4.0f);
        g.setColour(column_);
        g.fillRoundedRectangle(column, column_rounding_);
      }

      if (divider_x_ >= 0) {
        g.setColour(divider_);
        g.fillRect(divider_x_, 1, 1, getHeight() - 2);
      }

      g.setColour(border_);
      g.drawRoundedRectangle(area.reduced(0.5f), rounding_, 1.0f);
    }

  private:
    Colour body_;
    Colour border_;
    Colour divider_;
    Colour column_;
    float rounding_;
    float column_rounding_;
    int divider_x_;

    Point<int> image_size_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PresetMenuPanel)
};

class PresetMenu : public SynthSection, public SelectionList::Listener,
                   public PopupClosingArea::Listener, public KeyListener, private Timer, private AsyncUpdater {
  public:
    static constexpr int kMenuWidth = 780;
    static constexpr int kMenuHeight = 540;
    static constexpr int kHoverDelayMs = 65;
    static constexpr float kFolderWidthRatio = 0.42f;

    PresetMenu();
    ~PresetMenu() override;

    void paintBackground(Graphics&) override { }
    void renderOpenGlComponents(OpenGlWrapper& open_gl, bool animate) override {
      ScopedLock lock(listing_lock_);
      SynthSection::renderOpenGlComponents(open_gl, animate);
    }
    void paintBackgroundShadow(Graphics& g) override { }
    void resized() override;
    void visibilityChanged() override;
    void focusLost(FocusChangeType cause) override;
    bool keyPressed(const KeyPress& key, Component* origin) override;

    void setPosition(Point<int> position, Rectangle<int> bounds);
    void showMenu(bool legacy);

    void newSelection(File selection) override;
    void allSelected() override { }
    void favoritesSelected() override { }
    void doubleClickedSelected(File selection) override { }
    void closingAreaClicked(PopupClosingArea* closing_area, const MouseEvent& e) override;

    void setPresetCallback(std::function<void(File)> callback) {
      preset_callback_ = std::move(callback);
    }

    void setCloseCallback(std::function<void()> callback) {
      close_callback_ = std::move(callback);
    }

  private:
    void dismiss();
    void timerCallback() override;
    void hoveredFolder(const File& folder);
    void setFolder(const File& folder);
    struct Contents {
      Array<File> folders;
      Array<File> all;
      std::map<String, Array<File>> by_folder;
    };

    void refreshLibrary(bool legacy);
    void handleAsyncUpdate() override;
    void showListings();
    void redoPanel();

    std::unique_ptr<SelectionList> folder_list_;
    std::unique_ptr<SelectionList> preset_list_;
    PresetMenuPanel menu_panel_;
    PopupClosingArea closing_areas_[4];

    Rectangle<int> menu_bounds_;
    Rectangle<int> divider_bounds_;
    std::function<void(File)> preset_callback_;
    std::function<void()> close_callback_;
    std::unique_ptr<ThreadPool> scan_pool_;
    CriticalSection listing_lock_;
    CriticalSection scan_result_lock_;
    std::unique_ptr<Contents> scan_results_[2];
    std::unique_ptr<Contents> libraries_[2];
    bool scan_pending_[2] = {};
    File pending_folder_;
    File shown_folder_;
    int generation_;
    bool legacy_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PresetMenu)
};
