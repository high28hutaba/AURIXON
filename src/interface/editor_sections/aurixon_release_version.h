#pragma once

#include "JuceHeader.h"
#include "JucePluginDefines.h"

inline const juce::String& aurixonReleaseVersion() {
  static const juce::String version = []() -> juce::String {
#if JUCE_WINDOWS
    // In a VST3 host JUCE resolves this to the plugin module.
    const auto module = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    const auto file_version = module.getVersion();
    if (file_version.isNotEmpty())
      return file_version.upToLastOccurrenceOf(".", false, false);
#endif
    return JucePlugin_VersionString;
  }();
  return version;
}
