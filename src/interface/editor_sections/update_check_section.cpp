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

#include "update_check_section.h"
#include "aurixon_release_version.h"
#include "load_save.h"

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define Rectangle AurixonWin32Rectangle
#include <windows.h>
#undef Rectangle
#include <bcrypt.h>
#include <softpub.h>
#include <wintrust.h>
#include <shellapi.h>
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")
#endif

namespace {
  constexpr const char* kAurixonReleaseApi =
      "https://api.github.com/repos/high28hutaba/AURIXON/releases/latest";
  constexpr const char* kAurixonReleasePath =
      "https://github.com/high28hutaba/AURIXON/releases/download/";
  constexpr const char* kFactoryInventoryUrl =
      "https://raw.githubusercontent.com/high28hutaba/AURIXON/main/factory/manifest.json";
  constexpr int64 kAurixonMaxInstallerBytes = 128 * 1024 * 1024;

  bool isAurixonReleaseVersion(const String& version) {
    StringArray parts;
    parts.addTokens(version, ".", "");
    return parts.size() == 3 && version == parts.joinIntoString(".") &&
           !parts[0].isEmpty() && !parts[1].isEmpty() && !parts[2].isEmpty() &&
           version.retainCharacters("0123456789.").length() == version.length();
  }

#if JUCE_WINDOWS
  class AurixonInstallerHash {
    public:
      AurixonInstallerHash() {
        if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0)
          BCryptCreateHash(algorithm_, &hash_, nullptr, 0, nullptr, 0, 0);
      }
      ~AurixonInstallerHash() {
        if (hash_)
          BCryptDestroyHash(hash_);
        if (algorithm_)
          BCryptCloseAlgorithmProvider(algorithm_, 0);
      }
      bool add(unsigned char* data, int bytes) {
        return hash_ && BCryptHashData(hash_, data, static_cast<ULONG>(bytes), 0) >= 0;
      }
      String hex() {
        unsigned char digest[32];
        if (!hash_ || BCryptFinishHash(hash_, digest, sizeof(digest), 0) < 0)
          return {};
        return String::toHexString(digest, sizeof(digest), 0);
      }
    private:
      BCRYPT_ALG_HANDLE algorithm_ = nullptr;
      BCRYPT_HASH_HANDLE hash_ = nullptr;
  };

  bool factoryNeedsReplacement(Thread& worker) {
    static CriticalSection check_lock;
    static double last_check = -60000.0;
    static bool replacement = false;
    const ScopedLock lock(check_lock);
    const double now = Time::getMillisecondCounterHiRes();
    if (now - last_check < 60000.0)
      return replacement;

    WebInputStream response(URL(kFactoryInventoryUrl), false);
    response.withConnectionTimeout(5500).withExtraHeaders("User-Agent: AURIXON/2\r\n");
    if (response.getStatusCode() != 200 || worker.threadShouldExit())
      return false;
    MemoryBlock payload;
    response.readIntoMemoryBlock(payload, 512 * 1024);
    const auto inventory = JSON::parse(payload.toString());
    const auto files_property = inventory.getProperty("files", {});
    const auto* files = files_property.getArray();
    if (!files || files->isEmpty())
      return false;

    const auto installed = File::getSpecialLocation(File::userDocumentsDirectory)
                               .getChildFile("AURIXON/Factory");
    std::set<String> expected_paths;
    bool same = true;
    for (const auto& item : *files) {
      const auto relative = item.getProperty("path", "").toString();
      const auto digest = item.getProperty("sha256", "").toString();
      const auto bytes = static_cast<int64>(item.getProperty("bytes", -1));
      if (relative.isEmpty() || relative.startsWithChar('/') || relative.contains("..") ||
          relative.containsAnyOf("\\:") || digest.length() != 64 || bytes < 0)
        return false;
      expected_paths.insert(relative);
      const auto file = installed.getChildFile(relative);
      if (!file.existsAsFile() || file.getSize() != bytes) {
        same = false;
        break;
      }

      FileInputStream stream(file);
      AurixonInstallerHash hash;
      unsigned char buffer[64 * 1024];
      int64 read_bytes = 0;
      while (!worker.threadShouldExit()) {
        const int length = stream.read(buffer, sizeof(buffer));
        if (length <= 0 || !hash.add(buffer, length))
          break;
        read_bytes += length;
      }
      if (worker.threadShouldExit())
        return false;
      if (!stream.getStatus().wasOk() || read_bytes != bytes || !hash.hex().equalsIgnoreCase(digest)) {
        same = false;
        break;
      }
    }

    if (same) {
      for (const auto& file : installed.findChildFiles(File::findFiles | File::ignoreHiddenFiles, true)) {
        if (expected_paths.count(file.getRelativePathFrom(installed).replaceCharacter('\\', '/')) == 0) {
          same = false;
          break;
        }
      }
    }
    last_check = now;
    replacement = !same;
    return replacement;
  }

  bool isTrustedAurixonInstaller(const File& file) {
    WINTRUST_FILE_INFO file_info = {};
    file_info.cbStruct = sizeof(file_info);
    const auto path = file.getFullPathName();
    file_info.pcwszFilePath = path.toWideCharPointer();
    WINTRUST_DATA data = {};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &file_info;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG result = WinVerifyTrust(nullptr, &action, &data);
    bool expected_publisher = false;
    if (result == ERROR_SUCCESS) {
      auto* provider = WTHelperProvDataFromStateData(data.hWVTStateData);
      auto* signer = provider ? WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) : nullptr;
      auto* certificate = signer ? WTHelperGetProvCertFromChain(signer, 0) : nullptr;
      BYTE fingerprint[20] = {};
      DWORD length = sizeof(fingerprint);
      if (certificate && CertGetCertificateContextProperty(certificate->pCert, CERT_HASH_PROP_ID, fingerprint, &length))
        expected_publisher = String::toHexString(fingerprint, length, 0)
                                 .equalsIgnoreCase("17FEE742AE144E700E25E166C5A09E024164E05D");
    }
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &action, &data);
    return expected_publisher;
  }
#endif
}

UpdateCheckSection::UpdateCheckSection(String name) : Overlay(name), Thread("AURIXON Updates"),
    body_(Shaders::kRoundedRectangleFragment), track_(Shaders::kRoundedRectangleFragment),
    progress_bar_(Shaders::kRoundedRectangleFragment) {
  enableBackgroundBlur();
  addOpenGlComponent(&body_);
  addOpenGlComponent(&track_);
  addOpenGlComponent(&progress_bar_);
  title_ = std::make_unique<PlainTextComponent>("Update", "AURIXON Updates");
  detail_text_ = std::make_unique<PlainTextComponent>("Status", "");
  addOpenGlComponent(title_.get());
  addOpenGlComponent(detail_text_.get());
  action_ = std::make_unique<OpenGlToggleButton>("Download");
  action_->setUiButton(true);
  addButton(action_.get());
  close_ = std::make_unique<OpenGlToggleButton>("Later");
  close_->setUiButton(true);
  addButton(close_.get());
  setVisible(false);
}

UpdateCheckSection::~UpdateCheckSection() {
  signalThreadShouldExit();
  stopThread(-1);
  cancelPendingUpdate();
}

void UpdateCheckSection::startCheck(bool manual) {
  if (isThreadRunning()) {
    if (manual) {
      manual_ = true;
      setVisible(true);
      toFront(true);
    }
    return;
  }
  manual_ = manual;
  launched_ = false;
  detail_.clear();
  state_.store(State::checking);
  if (manual)
    handleAsyncUpdate();
  startThread();
}

void UpdateCheckSection::run() {
  if (state_.load() == State::downloading)
    downloadRelease();
  else
    findRelease();
}

void UpdateCheckSection::report(State state, String detail) {
  detail_ = std::move(detail);
  state_.store(state);
  triggerAsyncUpdate();
}

void UpdateCheckSection::findRelease() {
  repairing_factory_.store(false);
  WebInputStream response(URL(kAurixonReleaseApi), false);
  response.withConnectionTimeout(6000).withExtraHeaders(
      "Accept: application/vnd.github+json\r\nUser-Agent: AURIXON/2\r\n");
  if (response.getStatusCode() != 200) {
    report(State::error, "Could not check GitHub Releases.");
    return;
  }
  MemoryBlock payload;
  response.readIntoMemoryBlock(payload, 1024 * 1024);
  const auto release = JSON::parse(payload.toString());
  const auto tag = release.getProperty("tag_name", "").toString();
  auto version = tag.startsWithChar('v') ? tag.substring(1) : tag;
  if (!isAurixonReleaseVersion(version)) {
    report(State::error, "The release version could not be read.");
    return;
  }
  const int installed_comparison = LoadSave::compareVersionStrings(aurixonReleaseVersion(), version);
#if JUCE_WINDOWS
  if (installed_comparison == 0 && !threadShouldExit())
    repairing_factory_.store(factoryNeedsReplacement(*this));
#endif
  if (installed_comparison >= 0 && !repairing_factory_.load()) {
    report(State::current, "You are running the latest version.");
    return;
  }
#if JUCE_WINDOWS
  const auto assets = release.getProperty("assets", {});
  if (const auto* items = assets.getArray()) {
    const String expected_name = "AURIXON-Setup-" + version + ".exe";
    const String expected_url = String(kAurixonReleasePath) + tag + "/" + expected_name;
    for (const auto& asset : *items) {
      const auto url = asset.getProperty("browser_download_url", "").toString();
      const auto hash = asset.getProperty("digest", "").toString();
      const auto bytes = static_cast<int64>(asset.getProperty("size", 0));
      if (url == expected_url && hash.startsWith("sha256:") && hash.length() == 71 &&
          hash.substring(7).containsOnly("0123456789abcdefABCDEF") &&
          bytes > 0 && bytes <= kAurixonMaxInstallerBytes) {
        version_ = version;
        download_url_ = url;
        expected_size_ = bytes;
        expected_hash_ = hash.substring(7);
        report(State::available, repairing_factory_.load()
            ? "Factory content is missing or differs from GitHub. Reinstall it with Setup."
            : "Version " + version + " is available.");
        return;
      }
    }
  }
  report(State::error, "This release has no verified Windows installer.");
#else
  version_ = version;
  download_url_.clear();
  report(State::available, "Version " + version + " is available.");
#endif
}

void UpdateCheckSection::downloadRelease() {
#if JUCE_WINDOWS
  WebInputStream response(URL(download_url_), false);
  response.withConnectionTimeout(6000).withExtraHeaders("User-Agent: AURIXON/2\r\n");
  if (response.getStatusCode() != 200) {
    report(State::error, "The download could not be started.");
    return;
  }
  const auto temp = File::getSpecialLocation(File::tempDirectory)
      .getNonexistentChildFile("AURIXON Update", "", true);
  if (temp.exists() || temp.createDirectory().failed()) {
    report(State::error, "Could not create the download folder.");
    return;
  }
  const auto partial = temp.getChildFile("download.part");
  int64 bytes = 0;
  bool valid = true;
  AurixonInstallerHash hash;
  {
    FileOutputStream output(partial);
    unsigned char buffer[64 * 1024];
    valid = output.openedOk();
    while (valid && !threadShouldExit()) {
      const int received = response.read(buffer, sizeof(buffer));
      if (received <= 0)
        break;
      bytes += received;
      valid = bytes <= expected_size_ && output.write(buffer, received) && hash.add(buffer, received);
      const int percent = static_cast<int>(bytes * 100 / expected_size_);
      if (progress_.exchange(percent) != percent)
        triggerAsyncUpdate();
    }
    output.flush();
    valid = valid && output.getStatus().wasOk();
  }
  if (valid && !threadShouldExit() && bytes == expected_size_ &&
      hash.hex().equalsIgnoreCase(expected_hash_) && isTrustedAurixonInstaller(partial)) {
    installer_ = temp.getChildFile("AURIXON Setup " + version_ + ".exe");
    if (partial.moveFileTo(installer_)) {
      report(State::ready, "Save your work before opening the installer.");
      return;
    }
  }
  partial.deleteFile();
  temp.deleteFile();
  report(State::error, "Download incomplete or installer verification failed.");
#endif
}

void UpdateCheckSection::handleAsyncUpdate() {
  const State state = state_.load();
  if (!manual_ && state != State::available && !isVisible())
    return;
  const bool working = state == State::checking || state == State::downloading;
  const bool actionable = state == State::available || state == State::ready;
  const bool downloading = state == State::downloading;
  String caption = "AURIXON Updates";
  if (state == State::available)
    caption = repairing_factory_.load() ? "Restore Factory content" : "An update is available";
  else if (downloading)
    caption = "Downloading update";
  else if (state == State::ready)
    caption = launched_ ? "Installer opened" : "Ready to install";

  title_->setText(caption);
  if (state == State::checking)
    detail_text_->setText("Checking GitHub Releases...");
  else if (downloading)
    detail_text_->setText(String(progress_.load()) + "%");
  else
    detail_text_->setText(detail_);

  if (actionable)
    action_->setText(state == State::ready ? "Open installer"
                                           : (download_url_.isNotEmpty() ? "Download" : "View release"));
  close_->setText(state == State::available ? "Later" : "Close");
  action_->setVisible(actionable && !launched_);
  action_->getGlComponent()->setVisible(actionable && !launched_);
  close_->setEnabled(!working);
  track_.setVisible(downloading);
  progress_bar_.setVisible(downloading);
  progress_bar_.setQuad(0, -1.0f, -1.0f, 0.02f * progress_.load(), 2.0f);
  if (!isVisible()) {
    setVisible(true);
    toFront(true);
  }
  resized();
}

void UpdateCheckSection::buttonClicked(Button* button) {
  if (button == close_.get()) {
    setVisible(false);
    return;
  }
  if (isThreadRunning())
    return;
  if (state_.load() == State::available) {
    if (download_url_.isEmpty()) {
      URL("https://github.com/high28hutaba/AURIXON/releases/latest").launchInDefaultBrowser();
      setVisible(false);
      return;
    }
    progress_.store(0);
    state_.store(State::downloading);
    handleAsyncUpdate();
    startThread();
  }
#if JUCE_WINDOWS
  else if (state_.load() == State::ready && isTrustedAurixonInstaller(installer_)) {
    const auto path = installer_.getFullPathName();
    const auto result = ShellExecuteW(nullptr, L"open", path.toWideCharPointer(), L"/upgrade", nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) > 32) {
      launched_ = true;
      detail_ = "Close AURIXON or your DAW before clicking Install, then reopen it.";
    }
    else
      detail_ = "The installer could not be opened. You can try again.";
    handleAsyncUpdate();
  }
#endif
}

void UpdateCheckSection::resized() {
  const int width = std::min(550, getWidth() - 20);
  const int height = std::min(190, getHeight() - 20);
  if (width <= 48 || height < 130)
    return;
  panel_ = getLocalBounds().withSizeKeepingCentre(width, height);
  body_.setBounds(panel_);
  body_.setColor(findColour(Skin::kBody, true));
  body_.setRounding(findValue(Skin::kBodyRounding));
  title_->setColor(findColour(Skin::kHeadingText, true));
  title_->setTextSize(21.0f);
  title_->setBounds(panel_.withTrimmedLeft(16).withTrimmedRight(16).withTrimmedTop(12).withHeight(32));
  detail_text_->setColor(findColour(Skin::kBodyText, true));
  detail_text_->setTextSize(width < 470 ? 12.0f : 14.0f);
  detail_text_->setBounds(title_->getBounds().translated(0, 39));
  auto area = panel_.reduced(20, 0).withTop(panel_.getY() + 99).withHeight(5);
  track_.setBounds(area);
  track_.setColor(findColour(Skin::kWidgetBackground, true));
  progress_bar_.setBounds(area);
  progress_bar_.setColor(findColour(Skin::kWidgetPrimary1, true));
  area = panel_.reduced(18, 14).removeFromBottom(32);
  action_->setBounds(area.removeFromLeft((area.getWidth() - 10) / 2));
  close_->setBounds(area.withTrimmedLeft(10));
  Overlay::resized();
}
