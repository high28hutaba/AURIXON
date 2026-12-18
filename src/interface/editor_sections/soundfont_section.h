#pragma once

#include "synth_button.h"
#include "synth_section.h"
#include "synth_slider.h"

class SoundFontWaveform;
namespace vital { struct SoundFontBank; }

class SoundFontSection : public SynthSection, private AsyncUpdater {
  public:
    SoundFontSection();
    ~SoundFontSection() override;
    void resized() override;
    void paintBackground(Graphics& g) override;
    void buttonClicked(Button* button) override;
    void setAllValues(vital::control_map& controls) override;
    void setFilterAvailability(int mask) { filter_mask_ = mask; }
    void toggleFilterInput(int index, bool enabled);
    std::function<void(int)> onDestinationChanged;

  private:
    void browse();
    void refresh();
    void setDestination(int destination);
    void handleAsyncUpdate() override;

    struct LoadResult {
      std::shared_ptr<const vital::SoundFontBank> bank;
      String error;
      unsigned request = 0;
    };

    SynthButton on_ { "soundfont_on" };
    OpenGlToggleButton file_ { "Choose SoundFont" };
    OpenGlToggleButton program_ { "No program" };
    OpenGlToggleButton route_ { "EFFECTS" };
    OpenGlToggleButton auto_level_ { "soundfont_auto_level" };
    SynthSlider transpose_ { "soundfont_transpose" };
    SynthSlider tune_ { "soundfont_tune" };
    SynthSlider level_ { "soundfont_level" };
    SynthSlider pan_ { "soundfont_pan" };
    SynthSlider trim_ { "soundfont_trim" };
    std::unique_ptr<SoundFontWaveform> waveform_;
    int selected_program_ = 0;
    int destination_ = 3;
    int filter_mask_ = 0;
    unsigned load_request_ = 0;
    CriticalSection result_lock_;
    LoadResult result_;
    std::unique_ptr<ThreadPool> loader_;
};
