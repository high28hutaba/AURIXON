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

#include "skin.h"
#include "default_look_and_feel.h"
#include "full_interface.h"
#include "synth_constants.h"
#include "synth_section.h"
#include "wavetable_3d.h"

namespace {
  const std::string kOverrideNames[Skin::kNumSectionOverrides] = {
    "All",
    "Logo",
    "Header",
    "Overlays",
    "Oscillator",
    "Sample",
    "Sub",
    "Filter",
    "Envelope",
    "Lfo",
    "RandomLfo",
    "Voice",
    "Macro",
    "Keyboard",
    "All Effects",
    "Chorus",
    "Compressor",
    "Delay",
    "Distortion",
    "Equalizer",
    "Effects Filter",
    "Flanger",
    "Phaser",
    "Reverb",
    "Modulation Drag Drop",
    "Modulation Matrix",
    "Preset Browser",
    "Popup Browser",
    "Advanced",
    "Wavetable Editor",
  };

  const std::string kValueNames[Skin::kNumSkinValueIds] = {
    "Body Rounding",
    "Label Height",
    "Label Background Height",
    "Label Rounding",
    "Label Offset",
    "Text Component Label Offset",
    "Rotary Option X Offset",
    "Rotary Option Y Offset",
    "Rotary Option Width",
    "Title Width",
    "Padding",
    "Large Padding",
    "Slider Width",
    "Text Component Height",
    "Text Component Offset",
    "Text Component Font Size",
    "Text Button Height",
    "Button Font Size",
    "Knob Arc Size",
    "Knob Arc Thickness",
    "Knob Body Size",
    "Knob Handle Length",
    "Knob Mod Amount Arc Size",
    "Knob Mod Amount Arc Thickness",
    "Knob Mod Meter Arc Size",
    "Knob Mod Meter Arc Thickness",
    "Knob Offset",
    "Knob Section Height",
    "Knob Shadow Width",
    "Knob Shadow Offset",
    "Modulation Button Width",
    "Modulation Font Size",
    "Widget Margin",
    "Widget Rounded Corner",
    "Widget Line Width",
    "Widget Line Boost",
    "Widget Fill Center",
    "Widget Fill Fade",
    "Widget Fill Fade Edge",
    "Widget Fill Boost",
    "Header Font Size",
    "Wavetable Horizontal Angle",
    "Wavetable Vertical Angle",
    "Wavetable Draw Width",
    "Wavetable Draw Height",
    "Wavetable Y Offset",
    "Theme Bloom Size",
  };

  const std::string kColorNames[Skin::kNumColors] = {
    "Background",
    "Body",
    "Body Heading Background",
    "Heading Text",
    "Preset Text",
    "Body Text",
    "Border",
    "Label Background",
    "Label Connection",
    "Power Button On",
    "Power Button Off",

    "Overlay Screen",
    "Lighten Screen",
    "Shadow",
    "Popup Selector Background",
    "Popup Background",
    "Popup Border",

    "Text Component Background",
    "Text Component Text",

    "Rotary Arc",
    "Rotary Arc Disabled",
    "Rotary Arc Unselected",
    "Rotary Arc Unselected Disabled",
    "Rotary Hand",
    "Rotary Body",
    "Rotary Body Border",

    "Linear Slider",
    "Linear Slider Disabled",
    "Linear Slider Unselected",
    "Linear Slider Thumb",
    "Linear Slider Thumb Disabled",

    "Widget Center Line",
    "Widget Primary 1",
    "Widget Primary 2",
    "Widget Primary Disabled",
    "Widget Secondary 1",
    "Widget Secondary 2",
    "Widget Secondary Disabled",
    "Widget Accent 1",
    "Widget Accent 2",
    "Widget Background",

    "Modulation Meter",
    "Modulation Meter Left",
    "Modulation Meter Right",
    "Modulation Meter Control",
    "Modulation Button Selected",
    "Modulation Button Dragging",
    "Modulation Button Unselected",

    "Icon Selector Icon",

    "Icon Button Off",
    "Icon Button Off Hover",
    "Icon Button Off Pressed",
    "Icon Button On",
    "Icon Button On Hover",
    "Icon Button On Pressed",

    "UI Button",
    "UI Button Text",
    "UI Button Hover",
    "UI Button Press",
    "UI Action Button",
    "UI Action Button Hover",
    "UI Action Button Press",

    "Text Editor Background",
    "Text Editor Border",
    "Text Editor Caret",
    "Text Editor Selection",

    "Tab Selector Primary",
    "Tab Selector Secondary",
    "Tab Selector Unselected",
    "Header Preset Background",
    "Volume Thumb",
    "Logo Color 1",
    "Logo Color 2",
    "Bar Color",
    "Curve Fill Top Left",
    "Curve Fill Top Right",
    "Curve Fill Bottom Left",
    "Curve Fill Bottom Right",
    "Curve Stroke Top Left",
    "Curve Stroke Top Right",
    "Curve Stroke Bottom Left",
    "Curve Stroke Bottom Right",
    "Curve Glow Top Left",
    "Curve Glow Top Right",
    "Curve Glow Bottom Left",
    "Curve Glow Bottom Right",
    "Theme Lighting",
    "Power Glow",
    "Rotary Glow",
    "Tab Glow"
  };

  // ---------------------------------------------------------------------------
  // .vitaltheme folding
  //
  // A .vitaltheme is the palette-indirection form: palette.colors holds the
  // actual RGBA slots and palette.color_map[Section][Name] points at a slot
  // index (-1 meaning "unset"). The 1.0.6 Skin wants literal colour strings, so
  // the tables below resolve every palette index down to a Colour and rewrite
  // the result into the flat JSON jsonToState already understands. Sections the
  // old skin has no slot for are dropped; sections the theme has no entry for
  // fall through to the Global map, which is what the theme itself does.
  // ---------------------------------------------------------------------------
  struct ThemeColorAlias {
    const char* vital_name;
    const char* theme_key;
  };

  const ThemeColorAlias kThemeColorAliases[] = {
    { "Background", "Background" },
    { "Body", "PanelBody" },
    { "Body Heading Background", "PanelHeading" },
    { "Heading Text", "HeadingTextColor" },
    { "Preset Text", "PresetSelectorText" },
    { "Body Text", "TextColor" },
    { "Border", "PanelBorder" },
    { "Label Background", "LabelBackground" },
    // Label Connection is deliberately not mapped: see the transparent override
    // in vitalThemeToSkinJson.
    { "Power Button On", "PowerButtonOn" },
    { "Power Button Off", "PowerButtonOff" },
    { "Overlay Screen", "OverlayBody" },
    // 1.0.6 draws every graph grid with Lighten Screen, and 1.5 has a dedicated
    // GridColor slot for exactly that. Mapping it to OverlayBody painted the
    // grids in the panel's own colour, which is why they vanished.
    { "Lighten Screen", "GridColor" },
    { "Shadow", "ShadowColor" },
    { "Popup Selector Background", "PresetSelectorBackground" },
    { "Popup Background", "PopupMenuBackground" },
    { "Popup Border", "PopupMenuBorder" },
    { "Text Component Background", "TextComponentBackground" },
    { "Text Component Text", "TextSliderColor" },
    { "Rotary Arc", "RotaryColor" },
    { "Rotary Arc Disabled", "RotaryColorDisabled" },
    { "Rotary Arc Unselected", "RotaryDefaultColor" },
    { "Rotary Arc Unselected Disabled", "RotaryColorDisabled" },
    { "Rotary Hand", "RotaryThumbColor" },
    { "Rotary Body", "RotaryBodyColor" },
    { "Rotary Body Border", "RotaryEdgeColor" },
    { "Linear Slider", "LinearSliderFillColor" },
    { "Linear Slider Disabled", "LinearSliderBackgroundColor" },
    { "Linear Slider Unselected", "LinearSliderBackgroundColor" },
    { "Linear Slider Thumb", "LinearSliderThumbColor" },
    { "Linear Slider Thumb Disabled", "LinearSliderThumbColor" },
    // The 1.0.6 widget colours are positional, not semantic: Primary 1/2 are the
    // left/right line of a graph and Secondary 1/2 are the fills underneath them
    // (see EnvelopeEditor::setSkinValues). 1.5 names the same pair LineColor and
    // LineFillColor, so the earlier mapping onto the toggle/tab slots painted
    // every fill with the tab text colour.
    { "Widget Center Line", "LineColor" },
    { "Widget Primary 1", "LineColor" },
    { "Widget Primary 2", "LineColor" },
    { "Widget Primary Disabled", "LineDisabledColor" },
    { "Widget Secondary 1", "LineFillColor" },
    { "Widget Secondary 2", "LineFillColor2" },
    { "Widget Secondary Disabled", "LineDisabledFillColor" },
    { "Widget Accent 1", "HoverColor" },
    { "Widget Accent 2", "DragColor" },
    { "Widget Background", "WidgetBackgroundColor" },
    { "Modulation Meter", "ModulationMeter" },
    { "Modulation Meter Left", "ModulationMeterLeft" },
    { "Modulation Meter Right", "ModulationMeterRight" },
    { "Modulation Meter Control", "ModulationMeterControl" },
    { "Modulation Button Selected", "ModulationTabSelected" },
    { "Modulation Button Dragging", "ModulationPopoutBackground" },
    { "Modulation Button Unselected", "ModulationButtonColor" },
    { "Icon Selector Icon", "IconSelectorIcon" },
    // 1.6.4 retired IconUnselected for icons and paints the whole header and
    // every untoggled caption from Text Button Text Off (#3E4A59). Pointing
    // these at IconUnselected (the theme's #FFFFFF) is what turned the save,
    // menu and chevron glyphs pure white against the dark header.
    { "Icon Button Off", "TextButtonTextOff" },
    { "Icon Button Off Hover", "TextButtonTextOffHover" },
    { "Icon Button Off Pressed", "TextButtonTextOffHover" },
    { "Icon Button On", "IconSelected" },
    { "Icon Button On Hover", "IconSelected" },
    { "Icon Button On Pressed", "IconSelected" },
    { "UI Button", "UiButtonBackground" },
    { "UI Button Text", "UiButtonText" },
    { "UI Button Hover", "UiButtonBackgroundHover" },
    { "UI Button Press", "UiButtonBackgroundHover" },
    { "UI Action Button", "UiActionButtonBackground" },
    { "UI Action Button Hover", "UiActionButtonBackgroundHover" },
    { "UI Action Button Press", "UiActionButtonBackgroundHover" },
    { "Text Editor Background", "TextEditorBackground" },
    { "Text Editor Border", "TextEditorBorder" },
    { "Text Editor Caret", "TextEditorCaret" },
    { "Text Editor Selection", "TextEditorSelection" },
    { "Tab Selector Primary", "TabSelectorPrimary" },
    { "Tab Selector Secondary", "TabSelectorSecondary" },
    { "Tab Selector Unselected", "TabSelectorUnselected" },
    { "Header Preset Background", "HeaderPresetBackground" },
    { "Volume Thumb", "VolumeThumbColor" },
    { "Logo Color 1", "LogoColor1" },
    { "Logo Color 2", "LogoColor2" },
    { "Bar Color", "BarColor" },
  };

  struct ThemeValueAlias {
    const char* vital_name;
    const char* theme_key;
  };

  const ThemeValueAlias kThemeValueAliases[] = {
    { "Body Rounding", "BodyRounding" },
    { "Label Height", "LabelHeight" },
    { "Label Background Height", "LabelBackgroundHeight" },
    { "Label Rounding", "LabelRounding" },
    { "Rotary Option X Offset", "RotaryOptionXOffset" },
    { "Rotary Option Y Offset", "RotaryOptionYOffset" },
    { "Rotary Option Width", "RotaryOptionWidth" },
    { "Title Width", "TitleWidth" },
    { "Padding", "Padding" },
    { "Large Padding", "LargePadding" },
    { "Slider Width", "SliderWidth" },
    { "Text Component Height", "TextComponentHeight" },
    { "Text Component Offset", "TextComponentOffset" },
    { "Text Component Font Size", "TextComponentFontSize" },
    { "Text Button Height", "TextButtonHeight" },
    { "Button Font Size", "ButtonTextHeight" },
    { "Knob Arc Size", "RotarySize" },
    { "Knob Arc Thickness", "RotaryThickness" },
    { "Knob Body Size", "RotaryBodySize" },
    { "Knob Handle Length", "RotaryThumbAmount" },
    { "Knob Mod Amount Arc Size", "RotaryMeterSize" },
    { "Knob Mod Amount Arc Thickness", "RotaryMeterThickness" },
    { "Knob Mod Meter Arc Size", "RotaryMeterSize" },
    { "Knob Mod Meter Arc Thickness", "RotaryMeterThickness" },
    { "Knob Offset", "RotaryOffset" },
    { "Knob Section Height", "KnobSectionHeight" },
    { "Knob Shadow Width", "RotaryShadowSize" },
    { "Knob Shadow Offset", "RotaryShadowOffset" },
    { "Modulation Button Width", "ModulationButtonWidth" },
    { "Modulation Font Size", "ModulationFontSize" },
    { "Widget Margin", "WidgetMargin" },
    { "Widget Rounded Corner", "WidgetRoundedCorner" },
    { "Widget Line Width", "LineWidth" },
    { "Widget Line Boost", "LineSizeBoost" },
    { "Widget Fill Boost", "LineFillBoost" },
    { "Wavetable Horizontal Angle", "WavetableHorizontalAngle" },
    { "Wavetable Vertical Angle", "WavetableVerticalAngle" },
    { "Wavetable Draw Width", "WavetableDrawWidth" },
    { "Wavetable Draw Height", "WavetableWaveHeight" },
    { "Wavetable Y Offset", "WavetableYOffset" },
    { "Header Font Size", "HeaderFontSize" },
  };

  // The value map is mostly measured against 1.5's own grid -- section heights,
  // text offsets, font sizes -- and importing those collapses the 1.0.6 layout.
  // These are absolute pixel metrics, identical in both versions, and they carry
  // the look: Neo Minimal rounds every widget by 2 where 1.0.6's own default
  // asks for 9, which is the difference between 1.6.4's crisp panels and the
  // soft blobs an imported theme used to produce.
  const char* kThemeMetricNames[] = {
    "Body Rounding",
    "Knob Arc Size",
    "Knob Arc Thickness",
    "Knob Body Size",
    "Knob Handle Length",
    "Knob Offset",
    "Label Height",
    "Label Rounding",
    "Slider Width",
    "Widget Rounded Corner",
  };

  bool isThemeMetric(const char* vital_name) {
    for (const char* name : kThemeMetricNames)
      if (std::string(name) == vital_name)
        return true;
    return false;
  }

  struct ThemeSectionAlias {
    const char* theme_section;
    const char* vital_section;
  };

  const ThemeSectionAlias kThemeSectionAliases[] = {
    { "Advanced", "Advanced" },
    { "AllEffects", "All Effects" },
    { "Chorus", "Chorus" },
    { "Compressor", "Compressor" },
    { "Delay", "Delay" },
    { "Distortion", "Distortion" },
    { "EffectsFilter", "Effects Filter" },
    { "Envelope", "Envelope" },
    { "Equalizer", "Equalizer" },
    { "Filter", "Filter" },
    { "Flanger", "Flanger" },
    { "Header", "Header" },
    { "Keyboard", "Keyboard" },
    { "Lfo", "Lfo" },
    { "Macro", "Macro" },
    { "ModulationMatrix", "Modulation Matrix" },
    { "Oscillator", "Oscillator" },
    { "Overlays", "Overlays" },
    { "Phaser", "Phaser" },
    { "PopupBrowser", "Popup Browser" },
    { "PresetBrowser", "Preset Browser" },
    { "RandomLfo", "RandomLfo" },
    { "Reverb", "Reverb" },
    { "Sample", "Sample" },
    { "WavetableEditor", "Wavetable Editor" },
  };

  // The theme marks every entry it does not care about with this sentinel.
  constexpr float kThemeUnsetValue = -99998.0f;

  bool resolveThemeColor(const json& colors, const json& section_map, const char* theme_key,
                         Colour& out) {
    if (!section_map.is_object() || !section_map.count(theme_key))
      return false;

    const json& index_entry = section_map.at(theme_key);
    if (!index_entry.is_number())
      return false;

    int index = index_entry.get<int>();
    if (index < 0 || index >= static_cast<int>(colors.size()))
      return false;

    const json& slots = colors.at(index);
    if (!slots.is_object() || !slots.count("0"))
      return false;

    const json& slot = slots.at("0");
    if (!slot.is_object())
      return false;

    float red = slot.value("r", 0.0f);
    float green = slot.value("g", 0.0f);
    float blue = slot.value("b", 0.0f);
    float alpha = slot.value("a", 1.0f);
    // Every slot carries its own draw-time brightness in `h`, and it is not a
    // fixed factor: Acidic stores the envelope LineColor as (29,35,2) with h=20
    // and 1.6.4 paints (255,255,40); the oscillator's (202,239,60) has h=2 and
    // paints (255,255,120); the rotary arc's (208,223,69) has h=1.75. Every fill
    // slot in the same file has h=1, so folding `h` in here is the same multiply
    // 1.6.4 does, without a per-slot guess.
    float lift = jmax(0.0f, slot.value("h", 1.0f));
    red = jmin(1.0f, red * lift);
    green = jmin(1.0f, green * lift);
    blue = jmin(1.0f, blue * lift);
    out = Colour::fromFloatRGBA(red, green, blue, alpha);
    return true;
  }

  // A fill slot with a style is not one colour: it is four stops sampled down
  // the graph, bright at the curve and thinning to nothing at the baseline.
  // Acidic's envelope fill runs (95,128,63) -> (0,0,0,0) that way, which is the
  // green-to-black wash the 1.6.4 editor shows and the flat slab 1.0.6 paints
  // from stop 0 alone. The graph fill interpolates exactly two colours, so the
  // far stop travels as an alpha ratio on the second one.
  bool resolveThemeFillFade(const json& colors, const json& section_map, const char* theme_key,
                            float& out) {
    if (!section_map.is_object() || !section_map.count(theme_key))
      return false;

    const json& index_entry = section_map.at(theme_key);
    if (!index_entry.is_number())
      return false;

    int index = index_entry.get<int>();
    if (index < 0 || index >= static_cast<int>(colors.size()))
      return false;

    const json& slots = colors.at(index);
    if (!slots.is_object() || !slots.count("style"))
      return false;
    const json& style_entry = slots.at("style");
    if (!style_entry.is_number())
      return false;
    if (static_cast<int>(style_entry.get<double>()) == 0)
      return false;

    static const json kNoStop = json::object();
    const json& near_stop = slots.count("0") ? slots.at("0") : kNoStop;
    const json& far_stop = slots.count("2") ? slots.at("2") : kNoStop;
    if (!near_stop.is_object() || !far_stop.is_object())
      return false;

    float near_alpha = near_stop.value("a", 1.0f);
    float far_alpha = far_stop.value("a", 1.0f);
    if (near_alpha <= 0.001f || far_alpha >= near_alpha)
      return false;

    // The editors add kFillCurveLift back before use, so this value is the fade
    // that lands the baseline on far_alpha / near_alpha.
    out = Skin::kFillCurveLift + 1.0f - far_alpha / near_alpha;
    return true;
  }

  // Vital 1.5 reads HoverColor and DragColor as hover tints that are meant to be
  // switched off with alpha 0, which Neo Minimal does. 1.0.6 paints the pitch
  // and mod wheels, the oscillator wave in 3D and the envelope hover ring with
  // the same two slots, so a zero alpha leaves the wheels as bare background and
  // erases the rings. Vital has a dedicated Wavetable3dColor at alpha 0.21 for
  // exactly that job; take its hue and lift the alpha until it reads, which puts
  // the wheels back at a dim slate instead of the bright cyan the line colour
  // would make them.
  void fillTransparentAccent(json& target, const char* accent, const json& colors,
                             const json& global_colors) {
    if (!target.count(accent) || !target.at(accent).is_string())
      return;
    Colour current = Colour::fromString(String(target.at(accent).get<std::string>()));
    if (current.getAlpha() > 4)
      return;

    Colour base;
    if (!resolveThemeColor(colors, global_colors, "Wavetable3dColor", base))
      return;
    target[accent] = base.withAlpha(0.75f).toString().toStdString();
  }

  std::string themeColorString(Colour colour, const char* vital_name) {
    // 1.5 paints every graph grid at half strength: Neo Minimal names #3E4A59
    // and 1.6.4 renders #323550 over the LFO fill, where 1.0.6 draws the slot at
    // full alpha and gets #404361 -- a grid that competes with the curve.
    if (std::string(vital_name) == "Lighten Screen")
      colour = colour.withMultipliedAlpha(0.5f);
    return colour.toString().toStdString();
  }

  bool resolveThemeValue(const json& section_map, const char* theme_key, float& out) {
    if (!section_map.is_object() || !section_map.count(theme_key))
      return false;

    const json& entry = section_map.at(theme_key);
    if (!entry.is_number())
      return false;

    float value = entry.get<float>();
    if (value <= kThemeUnsetValue)
      return false;

    out = value;
    return true;
  }

  const json* findThemeStops(const json& colors, const json& local, const json& global, const char* name) {
    const auto find = [&](const json& map) -> const json* {
      if (!map.is_object() || !map.count(name) || !map.at(name).is_number())
        return nullptr;
      const int index = map.at(name).get<int>();
      if (index < 0 || static_cast<size_t>(index) >= colors.size())
        return nullptr;
      const auto& slot = colors.at(index);
      if (!slot.is_object() || !slot.count("0") || !slot.at("0").is_object())
        return nullptr;
      return &slot;
    };
    const auto* slot = find(local);
    return slot == nullptr ? find(global) : slot;
  }

  const json& themeCorner(const json& slot, int corner) {
    static constexpr int kCornerStops[4][4] = { {0, 0, 0, 0}, {0, 1, 0, 1}, {0, 0, 1, 1}, {0, 1, 2, 3} };
    static constexpr const char* kStopNames[] = { "0", "1", "2", "3" };
    const int style = slot.count("style") && slot.at("style").is_number() ? slot.at("style").get<int>() : 0;
    const char* stop = kStopNames[kCornerStops[jlimit(0, 3, style)][corner]];
    return slot.count(stop) && slot.at(stop).is_object() ? slot.at(stop) : slot.at("0");
  }

  Colour themeStopColour(const json& stop, bool glow) {
    const float lift = jmax(0.0f, stop.value("h", 1.0f));
    const float red = jlimit(0.0f, 1.0f, stop.value("r", 0.0f)) * lift;
    const float green = jlimit(0.0f, 1.0f, stop.value("g", 0.0f)) * lift;
    const float blue = jlimit(0.0f, 1.0f, stop.value("b", 0.0f)) * lift;
    const float alpha = jlimit(0.0f, 1.0f, stop.value("a", 1.0f));
    if (!glow)
      return Colour::fromFloatRGBA(jmin(1.0f, red), jmin(1.0f, green), jmin(1.0f, blue), alpha);

    // Bloom uses the energy above the display range, before the colour is clipped.
    const float peak = std::max({ red, green, blue });
    const float excess = jmax(peak - 1.0f, 0.0f);
    if (excess == 0.0f)
      return Colours::transparentBlack;
    const float gain = jmin(1.0f, 0.86f * excess * excess) * alpha;
    return Colour::fromFloatRGBA(red / peak, green / peak, blue / peak, gain);
  }

  float themeBloomValue(const json& values, const char* key, float fallback) {
    auto bloom = values.find(key);
    if (bloom == values.end() || !bloom->is_number())
      return fallback;
    const float value = bloom->get<float>();
    return value >= 0.0f && std::isfinite(value) ? value : fallback;
  }

  void addThemeLighting(json& target, const json& colors, const json& local, const json& global,
                        float bloom_scale, bool radiant_fill = false) {
    constexpr const char* kFill[] = { "Curve Fill Top Left", "Curve Fill Top Right",
                                     "Curve Fill Bottom Left", "Curve Fill Bottom Right" };
    constexpr const char* kStroke[] = { "Curve Stroke Top Left", "Curve Stroke Top Right",
                                       "Curve Stroke Bottom Left", "Curve Stroke Bottom Right" };
    constexpr const char* kGlow[] = { "Curve Glow Top Left", "Curve Glow Top Right",
                                     "Curve Glow Bottom Left", "Curve Glow Bottom Right" };
    const auto* stroke = findThemeStops(colors, local, global, "LineColor");
    const auto* fill = findThemeStops(colors, local, global, "LineFillColor");
    for (int corner = 0; corner < 4; ++corner) {
      if (stroke != nullptr) {
        const auto& stop = themeCorner(*stroke, corner);
        target[kStroke[corner]] = themeStopColour(stop, false).toString().toStdString();
        target[kGlow[corner]] = themeStopColour(stop, true).withMultipliedAlpha(bloom_scale).toString().toStdString();
      }
      if (fill != nullptr) {
        const auto& stop = themeCorner(*fill, corner);
        Colour color = themeStopColour(stop, false);
        if (radiant_fill) {
          const float radiance = jlimit(0.0f, 1.0f, 0.75f * bloom_scale * themeStopColour(stop, true).getFloatAlpha());
          color = color.withAlpha(color.getFloatAlpha() + (1.0f - color.getFloatAlpha()) * radiance);
        }
        target[kFill[corner]] = color.toString().toStdString();
      }
    }

    constexpr ThemeColorAlias light_sources[] = {
      { "Power Glow", "PowerButtonOn" }, { "Rotary Glow", "RotaryColor" },
      { "Tab Glow", "TabSelectorPrimary" }
    };
    for (const auto& source : light_sources) {
      if (auto* slot = findThemeStops(colors, local, global, source.theme_key))
        target[source.vital_name] = themeStopColour(themeCorner(*slot, 0), true)
                                        .withMultipliedAlpha(bloom_scale).toString().toStdString();
    }
  }

  bool isVitalTheme(const json& data) {
    return data.is_object() && data.count("palette") && data.at("palette").is_object();
  }

  json vitalThemeToSkinJson(const json& theme) {
    static const json kEmptySection = json::object();

    json result = json::object();
    // Claim a version past the legacy fixup branch so updateJson does not try to
    // read the pre-1.0.8 key names this theme never had.
    result["synth_version"] = 0x609;
    const json& palette = theme.at("palette");
    const json& colors = palette.count("colors") ? palette.at("colors") : kEmptySection;
    const json& color_map = palette.count("color_map") ? palette.at("color_map") : kEmptySection;

    const json& global_colors = color_map.count("Global") ? color_map.at("Global") : kEmptySection;

    for (const ThemeColorAlias& alias : kThemeColorAliases) {
      Colour colour;
      if (resolveThemeColor(colors, global_colors, alias.theme_key, colour))
        result[alias.vital_name] = themeColorString(colour, alias.vital_name);
    }

    result["Theme Lighting"] = "ff000000";
    const json& bloom_values = palette.count("value_map") ? palette.at("value_map") : kEmptySection;
    const json& global_bloom = bloom_values.count("Global") ? bloom_values.at("Global") : kEmptySection;
    const float bloom_scale = themeBloomValue(global_bloom, "BloomScale", 1.0f);
    result["Theme Bloom Size"] = themeBloomValue(global_bloom, "BloomSize", 30.0f);
    addThemeLighting(result, colors, global_colors, global_colors, bloom_scale);

    fillTransparentAccent(result, "Widget Accent 1", colors, global_colors);
    fillTransparentAccent(result, "Widget Accent 2", colors, global_colors);

    // Vital 1.5 keeps a fill at the alpha the palette names, flat, unless the
    // slot carries a gradient style. 1.0.6 lifts the near end by kFillCurveLift
    // unconditionally, so a bare 0.0 here overshoots every fill by that factor
    // (Neo Minimal's 0.30 envelope fill landed at 0.435, #272641 instead of
    // #24253D). Subtracting the lift back off restores the flat alpha; a slot
    // with a style adds its own falloff on top, which is what turns Acidic's
    // fill from an opaque green slab into the green-to-black wash 1.6.4 draws.
    //
    // Only the envelope and LFO graphs read this one. Every other component
    // that also consumes "Widget Fill Fade" multiplies without the curve lift,
    // so feeding them a 0.45 stripped 45% off their fills for no reason.
    result["Widget Fill Fade"] = 0.0f;
    {
      float edge_fade = Skin::kFillCurveLift;
      float section_fade = 0.0f;
      const json& envelope_section = color_map.count("Envelope") ?
                                     color_map.at("Envelope") : kEmptySection;
      const json& lfo_section = color_map.count("Lfo") ? color_map.at("Lfo") : kEmptySection;
      if (resolveThemeFillFade(colors, envelope_section, "LineFillColor", section_fade))
        edge_fade = section_fade;
      else if (resolveThemeFillFade(colors, lfo_section, "LineFillColor", section_fade))
        edge_fade = section_fade;
      else if (resolveThemeFillFade(colors, global_colors, "LineFillColor", section_fade))
        edge_fade = section_fade;
      result["Widget Fill Fade Edge"] = jmax(0.0f, edge_fade);
    }

    // The oscillator fill is the one place 1.5 scales alpha: it multiplies by
    // LineFillBoost + 1 while the envelope and LFO fills stay at the palette
    // alpha. Neo Minimal carries 1.0, which is exactly the step from the bare
    // #1F333D to the #284B5A the wavetable shows in 1.6.4. Values are ignored
    // elsewhere because their geometry does not translate, but this one is an
    // alpha multiplier and travels unchanged.
    if (theme.count("palette") && theme.at("palette").count("value_map")) {
      const json& value_map = theme.at("palette").at("value_map");
      const json& global_values = value_map.count("Global") ? value_map.at("Global") : kEmptySection;
      float fill_boost = 0.0f;
      if (resolveThemeValue(global_values, "LineFillBoost", fill_boost))
        result["Widget Fill Boost"] = fill_boost;
    }

    // The fill baseline sits at the bottom of the graph in every Vital section,
    // which 1.0.6 spells as -1.0. Its own default is 0.0 (fill from the middle),
    // and the per-section overrides that carried the -1.0 are dropped above, so
    // an imported theme was painting only the lower half of the LFO fill.
    result["Widget Fill Center"] = -1.0f;

    // Absolute pixel metrics travel with the palette; see kThemeMetricNames.
    {
      const json& value_map = palette.count("value_map") ? palette.at("value_map") : kEmptySection;
      const json& global_values = value_map.count("Global") ? value_map.at("Global") : kEmptySection;
      for (const ThemeValueAlias& alias : kThemeValueAliases) {
        if (!isThemeMetric(alias.vital_name))
          continue;
        float value = 0.0f;
        if (resolveThemeValue(global_values, alias.theme_key, value))
          result[alias.vital_name] = value;
      }
    }

    // Values are deliberately not copied beyond the metrics above. Vital 1.5
    // expresses layout on a different scale than 1.0.6 (margins, section
    // heights, knob offsets), so importing those collapses the older layout.

    // 1.5 has no connector between paired knob labels: the gap between LEVEL and
    // PAN shows the section body. 1.0.6 fills that gap with Label Connection, and
    // a theme's LineColor turns it into a bright bar between the two pills, so
    // the strip is switched off and the body shows through instead.
    result["Label Connection"] = "00000000";

    json overrides = json::object();
    for (const ThemeSectionAlias& section : kThemeSectionAliases) {
      if (!color_map.count(section.theme_section))
        continue;

      const json& section_colors = color_map.count(section.theme_section) ?
                                   color_map.at(section.theme_section) : kEmptySection;

      json override_section = json::object();
      for (const ThemeColorAlias& alias : kThemeColorAliases) {
        Colour colour;
        if (resolveThemeColor(colors, section_colors, alias.theme_key, colour))
          override_section[alias.vital_name] = themeColorString(colour, alias.vital_name);
      }

      // Every section draws its own fill, and a theme usually fades them
      // differently: the oscillator's LineFillColor can run bright-to-black
      // while the envelope's stays flat. Resolving one fade for the whole skin
      // painted the oscillator flat when the envelope wanted a ramp, so the
      // ratio travels with the section that owns the slot.
      float section_fade = 0.0f;
      if (resolveThemeFillFade(colors, section_colors, "LineFillColor", section_fade))
        override_section["Widget Fill Fade Edge"] = jmax(0.0f, section_fade);
      else if (resolveThemeFillFade(colors, global_colors, "LineFillColor", section_fade))
        override_section["Widget Fill Fade Edge"] = jmax(0.0f, section_fade);

      const std::string section_name(section.theme_section);
      const bool radiant_fill = section_name == "Oscillator" || section_name == "Sample";
      const json& local_bloom = bloom_values.count(section.theme_section) ?
                               bloom_values.at(section.theme_section) : kEmptySection;
      override_section["Theme Bloom Size"] =
          themeBloomValue(local_bloom, "BloomSize", themeBloomValue(global_bloom, "BloomSize", 30.0f));
      addThemeLighting(override_section, colors, section_colors, global_colors,
                       themeBloomValue(local_bloom, "BloomScale", bloom_scale), radiant_fill);
      if (!override_section.empty())
        overrides[section.vital_section] = override_section;
    }

    // The pitch and mod wheels and the keys share slots in the Keyboard section,
    // and Vital 1.5 gives each of them its own: WheelFill / WheelLine /
    // WheelMarker for the wheels, WhiteKeyColor / BlackKeyColor for the keys.
    // Without the split a theme that colours its keys also paints the wheels
    // (Ash made the white keys dark blue out of LineFillColor) and one that
    // switches the wheel off (Neo Minimal: WheelLine at alpha 0) takes the keys
    // with it. The body takes Linear Slider, which the Keyboard section has no
    // widget for; Secondary 1 is spoken for by the white keys. The marker is
    // written raw because Primary 1 is a lifted stroke slot and 1.5 does not
    // brighten the marker.
    {
      const json& keyboard_colors = color_map.count("Keyboard") ?
                                    color_map.at("Keyboard") : kEmptySection;
      json keyboard = overrides.count("Keyboard") ? json(overrides.at("Keyboard")) : json::object();
      // A section entry of -1 means "inherit", and the keys usually do: the
      // palettes carry WhiteKeyColor and BlackKeyColor only in Global.
      auto resolve_slot = [&](const char* key, Colour& out) {
        return resolveThemeColor(colors, keyboard_colors, key, out) ||
               resolveThemeColor(colors, global_colors, key, out);
      };
      Colour slot;
      if (resolve_slot("WheelFill", slot))
        keyboard["Linear Slider"] = slot.toString().toStdString();
      if (resolve_slot("WheelLine", slot))
        keyboard["Widget Accent 1"] = themeColorString(slot, "Widget Accent 1");
      if (resolve_slot("WheelMarker", slot)) {
        // 1.5 dims the wheel marker to the global WheelMarker alpha even when
        // the Keyboard section names an opaque one. Neo Minimal's 0.67 is what
        // keeps the bar a dark green instead of the bright stripe an opaque
        // Keyboard value would draw.
        Colour global_marker;
        if (resolveThemeColor(colors, global_colors, "WheelMarker", global_marker))
          slot = slot.withMultipliedAlpha(global_marker.getAlpha());
        keyboard["Widget Primary 1"] = slot.toString().toStdString();
      }
      if (resolve_slot("WhiteKeyColor", slot))
        keyboard["Widget Secondary 1"] = themeColorString(slot, "Widget Secondary 1");
      if (resolve_slot("BlackKeyColor", slot))
        keyboard["Widget Secondary 2"] = themeColorString(slot, "Widget Secondary 2");
      if (!keyboard.empty())
        overrides["Keyboard"] = keyboard;
    }

    // Wavetable3dColor is the oscillator's FILL, not its stroke. The palettes
    // park it at a 0.2-0.4 alpha over a plain hue -- Acidic a0.40 olive, Neo
    // Minimal a0.21 slate, Kawaii a1.0 white -- and 1.6.4 draws the wave line
    // from the section's LineColor (Acidic's 202,239,59 yellow-green) with this
    // colour washed underneath it. Forcing the slot to alpha 1.0 and feeding it
    // to the stroke painted every theme's curve white at triple brightness and
    // flooded the panel with an opaque slab of the same colour, which is exactly
    // what the oscillator row looked like.
    {
      const json& oscillator_colors = color_map.count("Oscillator") ?
                                      color_map.at("Oscillator") : kEmptySection;
      Colour wave;
      bool has_wave = resolveThemeColor(colors, oscillator_colors, "Wavetable3dColor", wave) ||
                      resolveThemeColor(colors, global_colors, "Wavetable3dColor", wave);
      if (has_wave) {
        json oscillator = overrides.count("Oscillator") ? json(overrides.at("Oscillator")) : json::object();
        oscillator["Widget Secondary 1"] = wave.toString().toStdString();
        oscillator["Widget Secondary 2"] = wave.toString().toStdString();
        overrides["Oscillator"] = oscillator;
      }
    }

    if (!overrides.empty())
      result["overrides"] = overrides;

    return result;
  }
} // namespace

bool Skin::shouldScaleValue(ValueId value_id) {
  return value_id != kWidgetFillFade && value_id != kWidgetFillFadeEdge && value_id != kThemeBloomSize &&
         value_id != kWidgetFillBoost &&
         value_id != kWidgetLineBoost && value_id != kKnobHandleLength &&
         value_id != kWidgetFillCenter && value_id != kFrequencyDisplay &&
         value_id != kWavetableHorizontalAngle && value_id != kWavetableVerticalAngle;
}

Skin::Skin() {
  File default_skin = LoadSave::getDefaultSkin();
  if (default_skin.exists()) {
    if (!loadFromFile(default_skin))
      loadDefaultSkin();
  }
  else
    loadDefaultSkin();

  // 1.6.4 gives the header its own colour slots and 1.0.6 has no names for them,
  // so the bundled default skin leaves them transparent and the tab text, the tab
  // bar, the preset button and the volume thumb draw as nothing. Borrow the slot
  // 1.0.6 used for the same job; an imported theme overwrites every one of them.
  auto borrow = [this](ColorId target, ColorId source) {
    if (getColor(target).isTransparent())
      setColor(target, getColor(source));
  };
  borrow(kTabSelectorPrimary, kWidgetPrimary1);
  borrow(kTabSelectorSecondary, kTextComponentText);
  borrow(kTabSelectorUnselected, kLightenScreen);
  borrow(kHeaderPresetBackground, kPopupSelectorBackground);
  borrow(kVolumeThumb, kLinearSliderThumb);
  borrow(kLogoColor1, kWidgetPrimary1);
  borrow(kLogoColor2, kWidgetSecondary1);
  // 1.6.4's tab row carries a 12 px cap in a 48 px header. This build's font at
  // 15 renders a 9.5 px cap, so the default sits at 19 -- measured side by side
  // on Acidic, where "VOICE" is 67 px wide in the reference and 51 px here.
  if (values_[kHeaderFontSize] <= 0.0f)
    values_[kHeaderFontSize] = 19.0f;

  applyEffectPalette();
  copyValuesToLookAndFeel(DefaultLookAndFeel::instance());
}

// Vital ships one accent colour per effect and the rack keeps them. A chorus is
// violet, a distortion red, a delay pink; the rack row dot, the selection frame
// and the knobs inside the panel all pull from this table, so an effect reads the
// same in the list as it does on the panel. The values match the section
// overrides in default.vitalskin -- Chorus has no override there and falls back
// to the base skin's rotary arc, which is the violet listed here.
Colour Skin::effectAccentColor(int effect_type) {
  switch (effect_type) {
    case vital::constants::kChorus: return Colour(0xffaa88ff);
    case vital::constants::kCompressor: return Colour(0xff1de9b6);
    case vital::constants::kDelay: return Colour(0xffff99e9);
    case vital::constants::kDistortion: return Colour(0xffff5252);
    case vital::constants::kEq: return Colour(0xfffff6e1);
    case vital::constants::kFilterFx: return Colour(0xffffb74d);
    case vital::constants::kFlanger: return Colour(0xffffd740);
    case vital::constants::kPhaser: return Colour(0xff40cfff);
    case vital::constants::kReverb: return Colour(0xff8fa0ff);
    case vital::constants::kGranular: return Colour(0xffff99e9);
    case vital::constants::kReverseReverb: return Colour(0xff8fa0ff);
    case vital::constants::kAllpassPhase: return Colour(0xff40cfff);
    default: return Colour(0xff42dcc6);
  }
}

// The effects rack runs on one neutral chrome so a chain of six different effects
// reads as one instrument instead of six plugins. The greys and the text are
// shared; the accent colours are not. Each effect section carries its own
// accent for the parts that mean something -- power dot, knob arc, slider thumb,
// graph fill, modulation meter -- so a chorus still reads as a chorus and a
// distortion as a distortion. Section overrides keep it local; the rest of the
// synth keeps whatever skin was loaded.
void Skin::applyEffectPalette() {
  // getColor(section, id) answers black for a slot the section does not name, so
  // every section below has to be filled edge to edge or its text and its graph
  // plot vanish. A loaded Vital theme already names some of those slots and must
  // keep them -- that is the whole point of the theme -- so a put() that finds the
  // slot already taken leaves it alone.
  auto put = [this](int section, ColorId color_id, Colour color) {
    if (vital_theme_ && color_overrides_[section].count(color_id))
      return;
    addOverrideColor(section, color_id, color);
  };

  // Base chrome follows the skin that is loaded. The stock rack palette is a
  // fixed near-black; a theme's own background, body, border and text colours
  // take over so the rack sits in the same instrument as the rest of the synth.
  const Colour background = vital_theme_ ? getColor(kBackground) : Colour(0xff17191d);
  const Colour panel = vital_theme_ ? getColor(kBody) : Colour(0xff22252b);
  const Colour secondary = vital_theme_ ? getColor(kBodyHeading) : Colour(0xff2a2e35);
  const Colour accent = vital_theme_ ? getColor(kRotaryArc) : Colour(0xff42dcc6);
  const Colour text = vital_theme_ ? getColor(kBodyText) : Colour(0xfff0f2f5);
  const Colour text_dim = vital_theme_ ? text.interpolatedWith(background, 0.35f) : Colour(0xff9299a5);
  const Colour border = vital_theme_ ? getColor(kBorder) : Colour(0xff383e47);

  const int chrome_sections[] = {
    kAllEffects, kChorus, kCompressor, kDelay, kDistortion, kEqualizer, kFxFilter,
    kFlanger, kPhaser, kReverb
  };

  for (int section : chrome_sections) {
    put(section, kBackground, background);
    put(section, kBody, panel);
    put(section, kBodyHeading, secondary);
    put(section, kHeadingText, text);
    put(section, kPresetText, text);
    put(section, kBodyText, text);
    put(section, kBorder, border);
    put(section, kLabelBackground, secondary);
    put(section, kLabelConnection, text_dim);

    put(section, kPowerButtonOff, border);

    put(section, kOverlayScreen, background.withAlpha(0.85f));
    put(section, kLightenScreen, text.withAlpha(0.06f));
    put(section, kShadow, Colours::black.withAlpha(0.55f));
    put(section, kPopupSelectorBackground, secondary);
    put(section, kPopupBackground, panel);
    put(section, kPopupBorder, border);

    put(section, kTextComponentBackground, secondary);
    put(section, kTextComponentText, text);

    put(section, kRotaryArcDisabled, border);
    put(section, kRotaryArcUnselected, border);
    put(section, kRotaryArcUnselectedDisabled, border);
    put(section, kRotaryBody, secondary);
    put(section, kRotaryBodyBorder, border);

    put(section, kLinearSlider, secondary);
    put(section, kLinearSliderDisabled, panel);
    put(section, kLinearSliderUnselected, border);
    put(section, kLinearSliderThumbDisabled, border);

    put(section, kWidgetCenterLine, text_dim);
    // The graph curves carry the effect accent, so the shared greys only cover
    // the disabled state. The plot sits darker than the panel body, which is
    // what gives every graph a visible edge without a heavy border.
    put(section, kWidgetPrimaryDisabled, border);
    put(section, kWidgetSecondaryDisabled, border.withAlpha(0.35f));
    put(section, kWidgetBackground, background);

    put(section, kModulationMeterControl, text_dim);
    put(section, kModulationButtonUnselected, border);

    put(section, kIconSelectorIcon, text);
    put(section, kIconButtonOff, text_dim);
    put(section, kIconButtonOffHover, text);
    put(section, kIconButtonOffPressed, text);
  }

  // The rack, the add menu and the empty state are chrome rather than an effect,
  // so they carry the single accent.
  const int section = kAllEffects;
  put(section, kPowerButtonOn, accent);
  put(section, kRotaryArc, accent);
  put(section, kRotaryHand, text);
  put(section, kLinearSliderThumb, accent);
  put(section, kWidgetAccent1, accent.withAlpha(0.10f));
  put(section, kWidgetAccent2, accent.withAlpha(0.10f));
  put(section, kModulationMeter, accent);
  put(section, kModulationMeterLeft, accent);
  put(section, kModulationMeterRight, accent);
  put(section, kModulationButtonSelected, accent);
  put(section, kModulationButtonDragging, accent);
  put(section, kIconButtonOn, accent);
  put(section, kIconButtonOnHover, accent);
  put(section, kIconButtonOnPressed, accent);

  // Per effect accent. The greys above are shared; everything here is not.
  struct EffectSection {
    int section;
    int type;
  };
  const EffectSection effect_sections[] = {
    { kChorus, vital::constants::kChorus },
    { kCompressor, vital::constants::kCompressor },
    { kDelay, vital::constants::kDelay },
    { kDistortion, vital::constants::kDistortion },
    { kEqualizer, vital::constants::kEq },
    { kFxFilter, vital::constants::kFilterFx },
    { kFlanger, vital::constants::kFlanger },
    { kPhaser, vital::constants::kPhaser },
    { kReverb, vital::constants::kReverb },
  };

  for (const EffectSection& effect : effect_sections) {
    // The rack row dot and the panel both read the effect's own accent, so this
    // table has to win even when a theme names the same slots. A theme that took
    // them over painted every panel the same colour while the list kept the real
    // accent, and the chain stopped being readable at a glance.
    Colour effect_accent = effectAccentColor(effect.type);

    // Two curve colours per effect so stereo and per-band graphs stay readable
    // without leaving the effect's own palette.
    Colour effect_secondary = effect_accent.interpolatedWith(Colours::white, 0.42f);
    Colour effect_fill = effect_accent.withAlpha(0.42f);

    // Overwrite whatever the theme set on these slots instead of leaving it.
    auto force = [this](int section, ColorId color_id, Colour color) {
      addOverrideColor(section, color_id, color);
    };

    force(effect.section, kWidgetPrimary1, effect_accent);
    force(effect.section, kWidgetPrimary2, effect_secondary);
    // The fills sit under a curve drawn on a near-black plot, so they need a bit
    // more body than the skin default or a saturated accent reads as grey.
    force(effect.section, kWidgetSecondary1, effect_fill);
    force(effect.section, kWidgetSecondary2, effect_secondary.withAlpha(0.26f));
    force(effect.section, kPowerButtonOn, effect_accent);
    force(effect.section, kRotaryArc, effect_accent);
    force(effect.section, kLinearSliderThumb, effect_accent);
    force(effect.section, kWidgetAccent1, effect_accent.withAlpha(0.10f));
    force(effect.section, kWidgetAccent2, effect_accent.withAlpha(0.10f));
    force(effect.section, kModulationMeter, effect_accent);
    force(effect.section, kModulationMeterLeft, effect_accent);
    force(effect.section, kModulationMeterRight, effect_accent);
    force(effect.section, kModulationButtonSelected, effect_accent);
    force(effect.section, kModulationButtonDragging, effect_accent);
    force(effect.section, kIconButtonOn, effect_accent);
    force(effect.section, kIconButtonOnHover, effect_accent);
    force(effect.section, kIconButtonOnPressed, effect_accent);
  }
}

void Skin::clearSkin() {
  for (int i = 0; i < kNumSectionOverrides; ++i)
    color_overrides_[i].clear();
  for (int i = 0; i < kNumSectionOverrides; ++i)
    value_overrides_[i].clear();
}

void Skin::loadDefaultSkin() {
  vital_theme_ = false;
  MemoryInputStream skin((const void*)BinaryData::default_vitalskin, BinaryData::default_vitalskinSize, false);
  std::string skin_string = skin.readEntireStreamAsString().toStdString();

  try {
    json data = json::parse(skin_string, nullptr, false);
    jsonToState(data);
  }
  catch (const json::exception& e) {
  }
}

void Skin::setComponentColors(Component* component) const {
  for (int i = 0; i < Skin::kNumColors; ++i) {
    int color_id = i + Skin::kInitialColor;
    Colour color = getColor(static_cast<Skin::ColorId>(color_id));
    component->setColour(color_id, color);
  }
}

void Skin::setComponentColors(Component* component, SectionOverride section_override, bool top_level) const {
  if (top_level) {
    setComponentColors(component);
    return;
  }

  for (int i = kInitialColor; i < kFinalColor; ++i)
    component->removeColour(i);

  for (const auto& color : color_overrides_[section_override])
    component->setColour(color.first, color.second);
}

void Skin::setComponentValues(SynthSection* component) const {
  std::map<ValueId, float> values;
  for (int i = 0; i < kNumSkinValueIds; ++i)
    values[(ValueId)i] = values_[i];

  component->setSkinValues(values);
}

void Skin::setComponentValues(SynthSection* component, SectionOverride section_override, bool top_level) const {
  if (top_level) {
    setComponentValues(component);
    return;
  }
  component->setSkinValues(value_overrides_[section_override]);
}

bool Skin::overridesColor(int section, ColorId color_id) const {
  if (section == kNone)
    return true;

  return color_overrides_[section].count(color_id) > 0;
}

bool Skin::overridesValue(int section, ValueId value_id) const {
  if (section == kNone)
    return true;

  return value_overrides_[section].count(value_id) > 0;
}

void Skin::copyValuesToLookAndFeel(LookAndFeel* look_and_feel) const {
  look_and_feel->setColour(PopupMenu::backgroundColourId, getColor(Skin::kPopupBackground));
  look_and_feel->setColour(PopupMenu::textColourId, getColor(Skin::kBodyText));
  look_and_feel->setColour(TooltipWindow::textColourId, getColor(Skin::kBodyText));

  look_and_feel->setColour(BubbleComponent::backgroundColourId, getColor(Skin::kPopupBackground));
  look_and_feel->setColour(BubbleComponent::outlineColourId, getColor(Skin::kPopupBorder));

  for (int i = kInitialColor; i < kFinalColor; ++i)
    look_and_feel->setColour(i, getColor(static_cast<Skin::ColorId>(i)));
}

Colour Skin::getColor(int section, ColorId color_id) const {
  if (section == kNone)
    return getColor(color_id);

  if (color_overrides_[section].count(color_id))
    return color_overrides_[section].at(color_id);

  return Colours::black;
}

float Skin::getValue(int section, ValueId value_id) const {
  if (value_overrides_[section].count(value_id))
    return value_overrides_[section].at(value_id);

  return getValue(value_id);
}

void Skin::addOverrideColor(int section, ColorId color_id, Colour color) {
  if (section == kNone)
    setColor(color_id, color);
  else
    color_overrides_[section][color_id] = color;
}

void Skin::removeOverrideColor(int section, ColorId color_id) {
  if (section != kNone)
    color_overrides_[section].erase(color_id);
}

void Skin::addOverrideValue(int section, ValueId value_id, float value) {
  if (section == kNone)
    setValue(value_id, value);
  else
    value_overrides_[section][value_id] = value;
}

void Skin::removeOverrideValue(int section, ValueId color_id) {
  if (section != kNone)
    value_overrides_[section].erase(color_id);
}

json Skin::stateToJson() {
  json data;
  for (int i = 0; i < kNumColors; ++i)
    data[kColorNames[i]] = colors_[i].toString().toStdString();

  for (int i = 0; i < kNumSkinValueIds; ++i)
    data[kValueNames[i]] = values_[i];

  json overrides;
  for (int override_index = 0; override_index < kNumSectionOverrides; ++override_index) {
    json override_section;
    for (const auto& color : color_overrides_[override_index]) {
      int index = color.first - Skin::kInitialColor;
      override_section[kColorNames[index]] = color.second.toString().toStdString();
    }

    for (const auto& value : value_overrides_[override_index]) {
      int index = value.first;
      override_section[kValueNames[index]] = value.second;
    }

    overrides[kOverrideNames[override_index]] = override_section;
  }

  data["overrides"] = overrides;
  data["synth_version"] = ProjectInfo::versionNumber;

  return data;
}

String Skin::stateToString() {
  return stateToJson().dump();
}

void Skin::saveToFile(File destination) {
  destination.replaceWithText(stateToString());
}

json Skin::updateJson(json data) {
  int version = 0;
  if (data.count("synth_version"))
    version = data["synth_version"];

  if (version < 0x608) {
    data["Knob Arc Size"] = data["Knob Size"];
    data["Knob Arc Thickness"] = data["Knob Thickness"];
    data["Knob Handle Length"] = data["Knob Handle Radial Amount"];
    data["Knob Mod Amount Arc Size"] = data["Knob Mod Amount Size"];
    data["Knob Mod Amount Arc Thickness"] = data["Knob Mod Amount Thickness"];
    data["Knob Mod Meter Arc Size"] = data["Knob Mod Meter Size"];
    data["Knob Mod Meter Arc Thickness"] = data["Knob Mod Meter Thickness"];
  }

  if (data.count("Widget Fill Boost") == 0)
    data["Widget Fill Boost"] = 1.6f;
  if (data.count("Widget Line Boost") == 0)
    data["Widget Line Boost"] = 1.0f;

  if (version < 0x609)
    data["Modulation Meter"] = Colours::white.toString().toStdString();

  return data;
}

void Skin::jsonToState(json data) {
  clearSkin();
  data = updateJson(data);

  if (data.count("overrides")) {
    json overrides = data["overrides"];
    for (int override_index = 0; override_index < kNumSectionOverrides; ++override_index) {
      std::string name = kOverrideNames[override_index];
      color_overrides_[override_index].clear();
      value_overrides_[override_index].clear();

      if (overrides.count(name) == 0)
        continue;

      json override_section = overrides[name];
      for (int i = 0; i < kNumColors; ++i) {
        if (override_section.count(kColorNames[i])) {
          ColorId color_id = static_cast<Skin::ColorId>(i + Skin::kInitialColor);

          std::string color_string = override_section[kColorNames[i]];
          color_overrides_[override_index][color_id] = Colour::fromString(color_string);
        }
      }

      for (int i = 0; i < kNumSkinValueIds; ++i) {
        if (override_section.count(kValueNames[i])) {
          Skin::ValueId value_id = static_cast<Skin::ValueId>(i);
          float value = override_section[kValueNames[i]];
          value_overrides_[override_index][value_id] = value;
        }
      }
    }
  }

  for (int i = 0; i < kNumColors; ++i) {
    if (data.count(kColorNames[i])) {
      std::string color_string = data[kColorNames[i]];
      colors_[i] = Colour::fromString(color_string);
    }
    else if (i + kInitialColor >= kCurveFillTopLeft)
      colors_[i] = Colours::transparentBlack;
  }

  for (int i = 0; i < kNumSkinValueIds; ++i) {
    if (data.count(kValueNames[i]))
      values_[i] = data[kValueNames[i]];
    else
      values_[i] = 0.0f;
  }

  // A loaded theme usually says nothing about the effect sections, and
  // clearSkin() wiped the rack palette before this ran. Re-apply it so an
  // effect keeps its own colour whichever skin the user picked.
  applyEffectPalette();
}

bool Skin::stringToState(String skin_string) {
  try {
    json data = json::parse(skin_string.toStdString(), nullptr, false);
    vital_theme_ = isVitalTheme(data);
    if (vital_theme_) {
      // A .vitaltheme names far fewer slots than the 1.0.6 skin expects, and
      // jsonToState zeroes every value it cannot find. Layer the converted
      // theme on top of the bundled default skin so untouched slots keep the
      // geometry they were designed around instead of collapsing to zero.
      json theme_data = vitalThemeToSkinJson(data);
      MemoryInputStream default_stream((const void*)BinaryData::default_vitalskin,
                                       BinaryData::default_vitalskinSize, false);
      json defaults = json::parse(default_stream.readEntireStreamAsString().toStdString(),
                                  nullptr, false);
      if (defaults.is_object()) {
        // Keep the default geometry and global colours, but drop the default
        // per-section overrides. A theme that leaves a section out means "use
        // the global colour", not "use whatever the stock skin painted there".
        defaults.erase("overrides");
        defaults.update(theme_data);
        data = defaults;
      }
      else
        data = theme_data;
    }
    jsonToState(data);
  }
  catch (const json::exception& e) {
    return false;
  }
  catch (const std::exception& e) {
    return false;
  }
  return true;
}

bool Skin::loadFromFile(File source) {
  return stringToState(source.loadFileAsString());
}

class SkinColorPicker : public Component, public Button::Listener, public Slider::Listener, public ChangeListener {
  public:
    static constexpr int kLoadSaveHeight = 20;
    static constexpr int kButtonHeight = 30;

    SkinColorPicker(String name, Skin* skin, FullInterface* full_interface) :
        Component(name), load_button_("Load"), save_button_("Save"),
        override_index_(0), editing_index_(0), skin_(skin), full_interface_(full_interface) {
      addAndMakeVisible(&load_button_);
      load_button_.addListener(this);
      addAndMakeVisible(&save_button_);
      save_button_.addListener(this);

      for (int i = 0; i < Skin::kNumSectionOverrides; ++i)
        addOverrideSection(i);

      addAndMakeVisible(viewport_);
      container_ = new Component("Container");
      viewport_.setViewedComponent(container_);

      for (int i = 0; i < Skin::kNumColors; ++i)
        addColor(i);

      for (int i = 0; i < Skin::kNumSkinValueIds; ++i)
        addValueSlider(i);

      setSliderValues();
      setOverride(override_index_);
    }

    void setSliderValues() {
      for (int i = 0; i < Skin::kNumSkinValueIds; ++i) {
        float value = skin_->getValue(static_cast<Skin::ValueId>(i));
        value_sliders_[i]->setValue(value, NotificationType::dontSendNotification);
      }
    }

    void addOverrideSection(int override_index) {
      override_buttons_.push_back(std::make_unique<TextButton>(kOverrideNames[override_index]));
      size_t index = override_buttons_.size() - 1;
      addAndMakeVisible(override_buttons_[index].get());
      override_buttons_[index]->addListener(this);
    }

    void addColor(int color_index) {
      color_buttons_.push_back(std::make_unique<TextButton>(kColorNames[color_index]));
      size_t index = color_buttons_.size() - 1;
      container_->addAndMakeVisible(color_buttons_[index].get());
      color_buttons_[index]->addListener(this);

      override_toggle_buttons_.push_back(std::make_unique<ToggleButton>(kColorNames[color_index] + " Override"));
      container_->addAndMakeVisible(override_toggle_buttons_[index].get());
      override_toggle_buttons_[index]->addListener(this);
      override_toggle_buttons_[index]->setColour(ToggleButton::tickColourId, Colours::black);
      override_toggle_buttons_[index]->setColour(ToggleButton::tickDisabledColourId, Colours::black);
    }

    void addValueSlider(int value_index) {
      value_sliders_.push_back(std::make_unique<Slider>(kValueNames[value_index]));
      size_t index = value_sliders_.size() - 1;
      container_->addAndMakeVisible(value_sliders_[index].get());
      value_sliders_[index]->setRange(-10000.0f, 10000.0f);
      value_sliders_[index]->setValue(0.0f);
      value_sliders_[index]->setScrollWheelEnabled(false);
      value_sliders_[index]->setSliderStyle(Slider::IncDecButtons);
      value_sliders_[index]->addListener(this);

      value_override_toggle_buttons_.push_back(std::make_unique<ToggleButton>(kValueNames[value_index] + " Override"));
      container_->addAndMakeVisible(value_override_toggle_buttons_[index].get());
      value_override_toggle_buttons_[index]->addListener(this);
      value_override_toggle_buttons_[index]->setColour(ToggleButton::tickColourId, Colours::black);
      value_override_toggle_buttons_[index]->setColour(ToggleButton::tickDisabledColourId, Colours::black);
    }

    void paint(Graphics& g) override {
      g.fillCheckerBoard(getLocalBounds().toFloat(), 20.0f, 20.0f, Colours::grey, Colours::white);

      g.setColour(Colour(0xff444444));
      int x = getWidth() / 3 + kButtonHeight;
      int text_x = 2 * getWidth() / 3;
      int y = -viewport_.getViewPositionY();
      g.fillRect(x, y, 2 * getWidth() / 3, Skin::kNumSkinValueIds * kButtonHeight);

      g.setColour(Colours::white);
      int width = getWidth() / 2;
      for (int i = 0; i < Skin::kNumSkinValueIds; ++i) {
        g.drawText(kValueNames[i], text_x, y, width, kButtonHeight, Justification::centredLeft);
        y += kButtonHeight;
      }
    }

    void resized() override {
      load_button_.setBounds(0, 0, getWidth() / 6, kLoadSaveHeight);
      save_button_.setBounds(getWidth() / 6, 0, getWidth() / 6, kLoadSaveHeight);

      float overrides_y = kLoadSaveHeight * 2;
      float overrides_height = getHeight() - overrides_y;
      float overrides_width = getWidth() / 3;
      for (int i = 0; i < Skin::kNumSectionOverrides; ++i) {
        int override_y = i * overrides_height / Skin::kNumSectionOverrides;
        int override_height = (i + 1) * overrides_height / Skin::kNumSectionOverrides - override_y;
        override_buttons_[i]->setBounds(0, override_y + overrides_y, overrides_width, override_height);
      }

      int y = 0;
      int width = 2 * getWidth() / 3 - 2 * kButtonHeight;
      int slider_height = kButtonHeight * 0.7f;
      int slider_pad = 0.5f * (kButtonHeight - slider_height);

      for (int i = 0; i < Skin::kNumSkinValueIds; ++i) {
        value_sliders_[i]->setBounds(kButtonHeight, y + slider_pad, width / 2, slider_height);
        value_sliders_[i]->setTextBoxStyle(Slider::TextBoxLeft, false, width / 2, slider_height);
        value_override_toggle_buttons_[i]->setBounds(0, y, kButtonHeight, kButtonHeight);
        y += kButtonHeight;
      }

      for (int i = 0; i < color_buttons_.size(); ++i) {
        color_buttons_[i]->setBounds(kButtonHeight, y, width, kButtonHeight);
        override_toggle_buttons_[i]->setBounds(0, y, kButtonHeight, kButtonHeight);
        y += kButtonHeight;
      }

      container_->setBounds(getWidth() / 3, 0, 2 * getWidth() / 3 - 10, y);
      viewport_.setBounds(getWidth() / 3, 0, 2 * getWidth() / 3, getHeight());
    }

    void setOverride(int override_index) {
      override_index_ = override_index;
      for (auto& override_button : override_buttons_)
        override_button->setButtonText(override_button->getName());

      bool show_override = override_index != Skin::kNone;
      for (int i = 0; i < value_override_toggle_buttons_.size(); ++i) {
        value_override_toggle_buttons_[i]->setVisible(show_override);
        Skin::ValueId value_id = static_cast<Skin::ValueId>(i);
        bool overrides = skin_->overridesValue(override_index_, value_id);
        value_override_toggle_buttons_[i]->setToggleState(overrides, dontSendNotification);
      }

      for (int i = 0; i < value_sliders_.size(); ++i) {
        Skin::ValueId value_id = static_cast<Skin::ValueId>(i);
        value_sliders_[i]->setValue(skin_->getValue(override_index_, value_id), dontSendNotification);
      }

      for (int i = 0; i < override_toggle_buttons_.size(); ++i) {
        override_toggle_buttons_[i]->setVisible(show_override);
        Skin::ColorId color_id = static_cast<Skin::ColorId>(Skin::kInitialColor + i);
        bool overrides = skin_->overridesColor(override_index_, color_id);
        override_toggle_buttons_[i]->setToggleState(overrides, dontSendNotification);
      }

      for (int i = 0; i < color_buttons_.size(); ++i) {
        Skin::ColorId color_id = static_cast<Skin::ColorId>(Skin::kInitialColor + i);
        setButtonColor(i, skin_->getColor(override_index_, color_id));
      }

      String new_text = "------ " + override_buttons_[override_index_]->getName() + " ------";
      override_buttons_[override_index_]->setButtonText(new_text);
    }

    void toggleOverride(int color_index) {
      bool visible = override_toggle_buttons_[color_index]->isVisible();
      bool on = override_toggle_buttons_[color_index]->getToggleState();
      Skin::ColorId color_id = static_cast<Skin::ColorId>(Skin::kInitialColor + color_index);
      Colour color = color_buttons_[color_index]->findColour(TextButton::buttonColourId);
      if (on || !visible)
        skin_->addOverrideColor(override_index_, color_id, color);
      else
        skin_->removeOverrideColor(override_index_, color_id);

      repaintWithSettings();
    }

    void toggleValueOverride(int value_index) {
      bool visible = value_override_toggle_buttons_[value_index]->isVisible();
      bool on = value_override_toggle_buttons_[value_index]->getToggleState();
      Skin::ValueId value_id = static_cast<Skin::ValueId>(value_index);
      float value = value_sliders_[value_index]->getValue();
      if (on || !visible)
        skin_->addOverrideValue(override_index_, value_id, value);
      else
        skin_->removeOverrideValue(override_index_, value_id);

      repaintWithSettings();
    }

    void buttonClicked(Button* clicked_button) override {
      if (clicked_button == &load_button_) {
        FileChooser open_box("Open Skin", File(), vital::kSkinExtensionsList);
        if (open_box.browseForFileToOpen()) {
          if (!skin_->loadFromFile(open_box.getResult())) {
            AlertWindow::showNativeDialogBox("Error opening skin", "Skin file is corrupted and won't load.", false);
            return;
          }
          setSliderValues();
          repaintWithSettings();
        }
        return;
      }
      if (clicked_button == &save_button_) {
        FileChooser save_box("Save Skin", File(), String("*.") + vital::kSkinExtension);
        if (save_box.browseForFileToSave(true))
          skin_->saveToFile(save_box.getResult().withFileExtension(vital::kSkinExtension));

        return;
      }

      for (int i = 0; i < override_buttons_.size(); ++i) {
        if (clicked_button == override_buttons_[i].get()) {
          setOverride(i);
          return;
        }
      }

      for (int i = 0; i < value_override_toggle_buttons_.size(); ++i) {
        if (clicked_button == value_override_toggle_buttons_[i].get()) {
          toggleValueOverride(i);
          return;
        }
      }

      for (int i = 0; i < color_buttons_.size(); ++i) {
        if (clicked_button == override_toggle_buttons_[i].get()) {
          toggleOverride(i);
          return;
        }

        if (clicked_button == color_buttons_[i].get())
          editing_index_ = i;
      }

      ColourSelector* color_selector = new ColourSelector();
      color_selector->setCurrentColour(clicked_button->findColour(TextButton::buttonColourId));
      color_selector->addChangeListener(this);
      color_selector->setColour(ColourSelector::backgroundColourId, Colours::transparentBlack);
      color_selector->setSize(300, 400);

      CallOutBox::launchAsynchronously(std::unique_ptr<Component>(color_selector), clicked_button->getScreenBounds(), nullptr);
    }

    void sliderValueChanged(Slider* changed_slider) override {
      for (int i = 0; i < Skin::kNumSkinValueIds; ++i) {
        if (value_sliders_[i].get() == changed_slider) {
          if (value_override_toggle_buttons_[i]->isVisible())
            value_override_toggle_buttons_[i]->setToggleState(true, dontSendNotification);
          toggleValueOverride(i);
        }
      }
    }

    void repaintWithSettings() {
      full_interface_->reloadSkin(*skin_);
    }

    void setButtonColor(int index, Colour color) {
      Colour text_color = color.contrasting(0.9f);
      TextButton* button = color_buttons_[index].get();
      button->setColour(TextButton::buttonColourId, color);
      button->setColour(TextButton::textColourOnId, text_color);
      button->setColour(TextButton::textColourOffId, text_color);
    }

    void changeListenerCallback(ChangeBroadcaster* source) override {
      ColourSelector* selector = dynamic_cast<ColourSelector*>(source);
      if (selector == nullptr)
        return;

      Colour color = selector->getCurrentColour();
      setButtonColor(editing_index_, color);

      if (override_toggle_buttons_[editing_index_]->isVisible())
        override_toggle_buttons_[editing_index_]->setToggleState(true, dontSendNotification);
      toggleOverride(editing_index_);
    }

  protected:
    TextButton load_button_;
    TextButton save_button_;
    std::vector<std::unique_ptr<TextButton>> override_buttons_;
    std::vector<std::unique_ptr<ToggleButton>> override_toggle_buttons_;
    std::vector<std::unique_ptr<ToggleButton>> value_override_toggle_buttons_;
    std::vector<std::unique_ptr<TextButton>> color_buttons_;
    std::vector<std::unique_ptr<Slider>> value_sliders_;
    std::vector<std::unique_ptr<Label>> value_labels_;
    int override_index_;
    int editing_index_;

    Skin* skin_;
    FullInterface* full_interface_;
    Component* container_;
    Viewport viewport_;
};

SkinDesigner::SkinDesigner(Skin* skin, FullInterface* full_interface) :
    DocumentWindow("Skin Designer", Colours::grey, DocumentWindow::closeButton){
  container_ = std::make_unique<SkinColorPicker>("Container", skin, full_interface);
  setContentNonOwned(container_.get(), false);
}

SkinDesigner::~SkinDesigner() = default;
