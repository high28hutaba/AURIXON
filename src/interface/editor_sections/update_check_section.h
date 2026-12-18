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
#include "overlay.h"
#include <atomic>

class UpdateCheckSection : public Overlay, private Thread, private AsyncUpdater {
  public:
    explicit UpdateCheckSection(String name);
    ~UpdateCheckSection() override;

    void startCheck(bool manual);
    void resized() override;
    void buttonClicked(Button* button) override;

  private:
    enum class State { idle, checking, available, current, downloading, ready, error };

    void run() override;
    void handleAsyncUpdate() override;
    void findRelease();
    void downloadRelease();
    void report(State state, String detail = {});

    std::atomic<State> state_ { State::idle };
    std::atomic<int> progress_ { 0 };
    std::atomic<bool> repairing_factory_ { false };
    std::atomic<bool> manual_ { false };
    bool launched_ = false;
    String detail_;
    String version_;
    String download_url_;
    String expected_hash_;
    int64 expected_size_ = 0;
    File installer_;
    Rectangle<int> panel_;
    OpenGlQuad body_;
    OpenGlQuad track_;
    OpenGlQuad progress_bar_;
    std::unique_ptr<PlainTextComponent> title_;
    std::unique_ptr<PlainTextComponent> detail_text_;
    std::unique_ptr<OpenGlToggleButton> action_;
    std::unique_ptr<OpenGlToggleButton> close_;
};
