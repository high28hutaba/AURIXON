#pragma once

#include "synth_button.h"
#include "synth_section.h"
#include "synth_slider.h"

#include "transpose_quantize.h"

class SoundFontWaveform;
namespace vital { struct SoundFontBank; }

class SoundFontSection : public SynthSection, public FileDragAndDropTarget,
                        public TransposeQuantizeButton::Listener, private AsyncUpdater, private Timer {
  public:
    explicit SoundFontSection(int index);
    ~SoundFontSection() override;
    void resized() override;
    void paintBackground(Graphics& g) override;
    void buttonClicked(Button* button) override;
    void setAllValues(vital::control_map& controls) override;
    void setFilterAvailability(int mask) { filter_mask_ = mask; }
    void toggleFilterInput(int index, bool enabled);
    void loadFile(const File& file) override;
    File getCurrentFile() override;
    void browseExternalFile();
    void selectBrowserProgram(int program);
    void quantizeUpdated() override;
    bool isInterestedInFileDrag(const StringArray& files) override;
    void filesDropped(const StringArray& files, int x, int y) override;
    std::function<void(int)> onDestinationChanged;

  private:
    void browse();
    void showWaveformMenu(Point<int> position);
    void queueLoad(const File& file, int program, bool commit);
    void selectProgram(int program);
    void applyBank(std::shared_ptr<const vital::SoundFontBank> bank, int program);
    void refresh();
    void setDestination(int destination);
    void setFixedKey(int key);
    void handleAsyncUpdate() override;
    void timerCallback() override;

    struct LoadResult {
      std::shared_ptr<const vital::SoundFontBank> bank;
      File file;
      StringArray programs;
      String error;
      unsigned request = 0;
      int program = 0;
      bool commit = false;
    };

    const int index_;
    const std::string prefix_;
    SynthButton on_;
    OpenGlToggleButton name_ { "SoundFont Program" };
    OpenGlToggleButton route_ { "Output Destination" };
    OpenGlToggleButton auto_level_;
    OpenGlShapeButton previous_ { "Previous Program" }, next_ { "Next Program" };
    OpenGlShapeButton route_previous_ { "Previous Output" }, route_next_ { "Next Output" };
    OpenGlShapeButton keytrack_, random_, loop_, bounce_, formant_;
    OpenGlShapeButton fixed_ { "Fixed Mapping Key" };
    SynthSlider transpose_, tune_, level_, pan_, trim_, position_;
    std::unique_ptr<SoundFontWaveform> waveform_;
    TransposeQuantizeButton transpose_snap_;
    File preview_file_;
    std::unique_ptr<FileChooser> picker_;
    int selected_program_ = 0;
    int fixed_key_ = -1;
    int destination_ = 3;
    int filter_mask_ = 0;
    unsigned load_request_ = 0;
    CriticalSection result_lock_;
    LoadResult result_;
    std::unique_ptr<ThreadPool> loader_;
};
