/*************************************************************************************
 * Original code copyright (C) 2012 Steve Folta
 * Converted to Juce module (C) 2016 Leo Olivers
 * Forked from https://github.com/stevefolta/SFZero
 * For license info please see the LICENSE file distributed with this source code
 *************************************************************************************/
#include "SFZReader.h"
#include "SFZRegion.h"
#include "SFZSound.h"
#include <algorithm>
#include <cstring>
#include <string>

sfzero::Reader::Reader(sfzero::Sound *soundIn) : sound_(soundIn), line_(1) {}

sfzero::Reader::~Reader() {}

namespace
{
bool isHorizontalSpace(char c) { return c == ' ' || c == '\t'; }
bool isLineEnd(char c) { return c == '\r' || c == '\n'; }

bool startsComment(const char *p, const char *end, char second)
{
  return end - p >= 2 && *p == '/' && p[1] == second;
}

const char *readValueEnd(const char *p, const char *end)
{
  while (p < end && !isHorizontalSpace(*p) && !isLineEnd(*p) && *p != '<' &&
         !startsComment(p, end, '/') && !startsComment(p, end, '*'))
    ++p;
  return p;
}

juce::String readText(const char *begin, const char *end)
{
  return juce::String(juce::CharPointer_UTF8(begin), juce::CharPointer_UTF8(end));
}
// Included fragments share the main mapping's parser state and sample path.
bool expandIncludes(const juce::File& file, const juce::File& root, juce::Array<juce::File>& stack,
                    std::string& output, juce::String& failure)
{
  constexpr size_t maxText = 32 * 1024 * 1024;
  if (stack.size() >= 32 || stack.contains(file))
  {
    failure = "Recursive or too deeply nested SFZ include: " + file.getFileName();
    return false;
  }
  juce::MemoryBlock contents;
  if (!file.existsAsFile() || file.getSize() > (juce::int64) maxText || !file.loadFileAsData(contents))
  {
    failure = "Couldn't read SFZ file: " + file.getFileName();
    return false;
  }
  stack.add(file);

  if (contents.getSize() != 0)
  {
    const auto* current = static_cast<const char*>(contents.getData());
    const auto* end = current + contents.getSize();
    if (end - current >= 3 && (unsigned char) current[0] == 0xef &&
        (unsigned char) current[1] == 0xbb && (unsigned char) current[2] == 0xbf)
      current += 3;

    bool blockComment = false;
    for (int line = 1; current < end; ++line)
    {
      const char* lineStart = current;
      while (current < end && !isLineEnd(*current))
        ++current;
      const char* lineEnd = current;
      if (current < end && *current++ == '\r' && current < end && *current == '\n')
        ++current;

      const char* first = lineStart;
      while (first < lineEnd && isHorizontalSpace(*first))
        ++first;
      constexpr char include[] = "#include";
      constexpr auto includeLength = sizeof(include) - 1;
      if (!blockComment && lineEnd - first > includeLength &&
          std::memcmp(first, include, includeLength) == 0 && isHorizontalSpace(first[includeLength]))
      {
        first += includeLength;
        while (first < lineEnd && isHorizontalSpace(*first))
          ++first;
        const char* close = first < lineEnd && *first == '"' ? std::find(first + 1, lineEnd, '"') : lineEnd;
        if (close == lineEnd || close == first + 1)
        {
          failure = "Invalid SFZ #include in " + file.getFileName() + " (line " + juce::String(line) + ").";
          return false;
        }
        const auto name = readText(first + 1, close).replaceCharacter('\\', '/');
        auto included = root.getChildFile(name);
        if (!included.existsAsFile() && file.getParentDirectory() != root)
          included = file.getSiblingFile(name);
        if (!expandIncludes(included, root, stack, output, failure))
          return false;
      }
      else
      {
        if (size_t(lineEnd - lineStart) + 1 > maxText - output.size())
        {
          failure = "Expanded SFZ mapping exceeds the supported text size.";
          return false;
        }
        output.append(lineStart, lineEnd);
        output += '\n';
        bool quoted = false;
        for (auto* p = lineStart; p + 1 < lineEnd; ++p)
        {
          if (blockComment)
          {
            if (*p == '*' && p[1] == '/')
            {
              blockComment = false;
              ++p;
            }
          }
          else if (*p == '"')
            quoted = !quoted;
          else if (!quoted && startsComment(p, lineEnd, '/'))
            break;
          else if (!quoted && startsComment(p, lineEnd, '*'))
          {
            blockComment = true;
            ++p;
          }
        }
      }
    }
  }
  stack.remove(stack.size() - 1);
  return true;
}
} // namespace

void sfzero::Reader::read(const juce::File &file)
{
  juce::Array<juce::File> stack;
  juce::String failure;
  std::string expanded;
  if (!expandIncludes(file, file.getParentDirectory(), stack, expanded, failure))
  {
    sound_->addError(failure);
    return;
  }
  read(expanded.data(), static_cast<unsigned int>(expanded.size()));
}

void sfzero::Reader::read(const char *text, unsigned int length)
{
  if (length == 0)
    return;

  const char *p = text;
  const char *end = text + length;
  if (length >= 3 && static_cast<unsigned char>(p[0]) == 0xef &&
      static_cast<unsigned char>(p[1]) == 0xbb && static_cast<unsigned char>(p[2]) == 0xbf)
    p += 3;

  enum class Section { mapping, control, unsupported };
  Section section = Section::mapping;
  Region curGlobal, curMaster, curGroup, curRegion;
  const Region *masterDefaults = &curGlobal;
  const Region *regionDefaults = &curGlobal;
  Region *buildingRegion = nullptr;
  juce::String defaultPath;
  line_ = 1;

  while (p < end)
  {
    if (isHorizontalSpace(*p))
    {
      ++p;
      continue;
    }
    if (isLineEnd(*p))
    {
      p = handleLineEnd(p, end);
      continue;
    }
    if (startsComment(p, end, '*'))
    {
      p += 2;
      while (p < end && !(end - p >= 2 && *p == '*' && p[1] == '/'))
        p = isLineEnd(*p) ? handleLineEnd(p, end) : p + 1;
      if (p == end)
      {
        error("Unterminated block comment");
        break;
      }
      p += 2;
      continue;
    }
    if (*p == '/')
    {
      while (p < end && !isLineEnd(*p))
        ++p;
      continue;
    }

    if (*p == '<')
    {
      const char *tagStart = ++p;
      while (p < end && *p != '>' && !isLineEnd(*p))
        ++p;
      if (p == end || *p != '>')
      {
        error("Unterminated tag");
        break;
      }
      const StringSlice tag(tagStart, p++);
      if (buildingRegion == &curRegion)
        finishRegion(&curRegion);
      buildingRegion = nullptr;
      section = Section::mapping;

      if (tag == "region")
      {
        curRegion = *regionDefaults;
        buildingRegion = &curRegion;
      }
      else if (tag == "group")
      {
        curGroup = *masterDefaults;
        regionDefaults = buildingRegion = &curGroup;
      }
      else if (tag == "master")
      {
        curMaster = curGlobal;
        masterDefaults = regionDefaults = buildingRegion = &curMaster;
      }
      else if (tag == "global")
      {
        curGlobal.clear();
        masterDefaults = regionDefaults = buildingRegion = &curGlobal;
      }
      else if (tag == "control")
      {
        section = Section::control;
      }
      else
      {
        section = Section::unsupported;
        sound_->addUnsupportedOpcode("<" + readText(tag.getStart(), tag.getEnd()) + ">");
      }
      continue;
    }

    if (section == Section::unsupported)
    {
      ++p;
      continue;
    }
    const char *parameterStart = p;
    while (p < end && *p != '=' && *p != '<' && !isHorizontalSpace(*p) && !isLineEnd(*p))
      ++p;
    const char *parameterEnd = p;
    while (p < end && isHorizontalSpace(*p))
      ++p;
    if (p == end || *p != '=')
    {
      error("Malformed parameter");
      continue;
    }
    ++p;
    while (p < end && isHorizontalSpace(*p))
      ++p;
    if (parameterStart == parameterEnd || p == end || isLineEnd(*p) || *p == '<')
    {
      error("Malformed parameter");
      continue;
    }

    const StringSlice opcode(parameterStart, parameterEnd);
    if (section == Section::control)
    {
      if (opcode == "default_path")
      {
        p = readPathInto(&defaultPath, p, end);
      }
      else
      {
        p = readValueEnd(p, end);
        juce::String fauxOpcode = juce::String(opcode.getStart(), opcode.length()) + " (in <control>)";
        sound_->addUnsupportedOpcode(fauxOpcode);
      }
    }
    else if (opcode == "sample")
    {
      juce::String path;
      p = readPathInto(&path, p, end);
      if (!path.isEmpty())
      {
        if (buildingRegion)
        {
          buildingRegion->sample = sound_->addSample(path, defaultPath);
        }
        else
        {
          error("Adding sample outside a group or region");
        }
      }
      else
      {
        error("Empty sample path");
      }
    }
    else
    {
      const char *valueStart = p;
      p = readValueEnd(p, end);
      if (p == valueStart)
      {
        error("Empty parameter value");
        continue;
      }
      juce::String value(valueStart, p - valueStart);
      if (buildingRegion == nullptr)
      {
        error("Setting a parameter outside a region or group");
      }
      else if (opcode == "lokey")
      {
        buildingRegion->lokey = keyValue(value);
      }
      else if (opcode == "hikey")
      {
        buildingRegion->hikey = keyValue(value);
      }
      else if (opcode == "key")
      {
        buildingRegion->hikey = buildingRegion->lokey = buildingRegion->pitch_keycenter = keyValue(value);
      }
      else if (opcode == "lovel")
      {
        buildingRegion->lovel = value.getIntValue();
      }
      else if (opcode == "hivel")
      {
        buildingRegion->hivel = value.getIntValue();
      }
      else if (opcode == "trigger")
      {
        buildingRegion->trigger = static_cast<sfzero::Region::Trigger>(triggerValue(value));
      }
      else if (opcode == "group")
      {
        buildingRegion->group = static_cast<int>(value.getLargeIntValue());
      }
      else if (opcode == "off_by")
      {
        buildingRegion->off_by = value.getLargeIntValue();
      }
      else if (opcode == "offset")
      {
        buildingRegion->offset = value.getLargeIntValue();
      }
      else if (opcode == "end")
      {
        juce::int64 end2 = value.getLargeIntValue();
        if (end2 < 0)
        {
          buildingRegion->negative_end = true;
        }
        else
        {
          buildingRegion->end = end2;
        }
      }
      else if (opcode == "loop_mode")
      {
        bool modeIsSupported = value == "no_loop" || value == "one_shot" || value == "loop_continuous";
        if (modeIsSupported)
        {
          buildingRegion->loop_mode = static_cast<sfzero::Region::LoopMode>(loopModeValue(value));
        }
        else
        {
          juce::String fauxOpcode = juce::String(opcode.getStart(), opcode.length()) + "=" + value;
          sound_->addUnsupportedOpcode(fauxOpcode);
        }
      }
      else if (opcode == "loop_start")
      {
        buildingRegion->loop_start = value.getLargeIntValue();
      }
      else if (opcode == "loop_end")
      {
        buildingRegion->loop_end = value.getLargeIntValue();
      }
      else if (opcode == "transpose")
      {
        buildingRegion->transpose = value.getIntValue();
      }
      else if (opcode == "tune")
      {
        buildingRegion->tune = value.getIntValue();
      }
      else if (opcode == "pitch_keycenter")
      {
        buildingRegion->pitch_keycenter = keyValue(value);
      }
      else if (opcode == "pitch_keytrack")
      {
        buildingRegion->pitch_keytrack = value.getIntValue();
      }
      else if (opcode == "bend_up")
      {
        buildingRegion->bend_up = value.getIntValue();
      }
      else if (opcode == "bend_down")
      {
        buildingRegion->bend_down = value.getIntValue();
      }
      else if (opcode == "volume")
      {
        buildingRegion->volume = value.getFloatValue();
      }
      else if (opcode == "pan")
      {
        buildingRegion->pan = value.getFloatValue();
      }
      else if (opcode == "amp_veltrack")
      {
        buildingRegion->amp_veltrack = value.getFloatValue();
      }
      else if (opcode == "ampeg_delay")
      {
        buildingRegion->ampeg.delay = value.getFloatValue();
      }
      else if (opcode == "ampeg_start")
      {
        buildingRegion->ampeg.start = value.getFloatValue();
      }
      else if (opcode == "ampeg_attack")
      {
        buildingRegion->ampeg.attack = value.getFloatValue();
      }
      else if (opcode == "ampeg_hold")
      {
        buildingRegion->ampeg.hold = value.getFloatValue();
      }
      else if (opcode == "ampeg_decay")
      {
        buildingRegion->ampeg.decay = value.getFloatValue();
      }
      else if (opcode == "ampeg_sustain")
      {
        buildingRegion->ampeg.sustain = value.getFloatValue();
      }
      else if (opcode == "ampeg_release")
      {
        buildingRegion->ampeg.release = value.getFloatValue();
      }
      else if (opcode == "ampeg_vel2delay")
      {
        buildingRegion->ampeg_veltrack.delay = value.getFloatValue();
      }
      else if (opcode == "ampeg_vel2attack")
      {
        buildingRegion->ampeg_veltrack.attack = value.getFloatValue();
      }
      else if (opcode == "ampeg_vel2hold")
      {
        buildingRegion->ampeg_veltrack.hold = value.getFloatValue();
      }
      else if (opcode == "ampeg_vel2decay")
      {
        buildingRegion->ampeg_veltrack.decay = value.getFloatValue();
      }
      else if (opcode == "ampeg_vel2sustain")
      {
        buildingRegion->ampeg_veltrack.sustain = value.getFloatValue();
      }
      else if (opcode == "ampeg_vel2release")
      {
        buildingRegion->ampeg_veltrack.release = value.getFloatValue();
      }
      else if (opcode == "default_path")
      {
        error("\"default_path\" outside of <control> tag");
      }
      else
      {
        sound_->addUnsupportedOpcode(juce::String(opcode.getStart(), opcode.length()));
      }
    }
  }

  if (buildingRegion == &curRegion)
    finishRegion(&curRegion);
}

const char *sfzero::Reader::handleLineEnd(const char *p, const char *end)
{
  const char lineEndChar = *p++;
  if (lineEndChar == '\r' && p < end && *p == '\n')
    ++p;
  ++line_;
  return p;
}

const char *sfzero::Reader::readPathInto(juce::String *pathOut, const char *p, const char *end)
{
  if (p < end && *p == '"')
  {
    const char *start = ++p;
    while (p < end && *p != '"' && !isLineEnd(*p))
      ++p;
    if (p == end || *p != '"')
    {
      error("Unterminated sample path");
      return p;
    }
    *pathOut = readText(start, p);
    return p + 1;
  }

  // A space can belong to a path or introduce the next opcode.
  const char *start = p;
  while (p < end && !isLineEnd(*p) && *p != '<')
  {
    if (p != start && (startsComment(p, end, '/') || startsComment(p, end, '*')))
      break;
    if (isHorizontalSpace(*p))
    {
      const char *separator = p++;
      while (p < end && isHorizontalSpace(*p))
        ++p;
      const char *opcodeEnd = p;
      while (opcodeEnd < end && ((*opcodeEnd >= 'a' && *opcodeEnd <= 'z') ||
                                  (*opcodeEnd >= 'A' && *opcodeEnd <= 'Z') ||
                                  (*opcodeEnd >= '0' && *opcodeEnd <= '9') || *opcodeEnd == '_'))
        ++opcodeEnd;
      const char *equals = opcodeEnd;
      while (equals < end && isHorizontalSpace(*equals))
        ++equals;
      if (opcodeEnd > p && equals < end && *equals == '=')
      {
        p = separator;
        break;
      }
      continue;
    }
    ++p;
  }
  *pathOut = readText(start, p).trimEnd();
  return p;
}

int sfzero::Reader::keyValue(const juce::String &str)
{
  auto chars = str.toRawUTF8();

  char c = chars[0];

  if ((c >= '0') && (c <= '9'))
  {
    return str.getIntValue();
  }

  int note = 0;
  static const int notes[] = {
      12 + 0, 12 + 2, 3, 5, 7, 8, 10,
  };
  if ((c >= 'A') && (c <= 'G'))
  {
    note = notes[c - 'A'];
  }
  else if ((c >= 'a') && (c <= 'g'))
  {
    note = notes[c - 'a'];
  }
  int octaveStart = 1;

  c = chars[1];
  if ((c == 'b') || (c == '#'))
  {
    octaveStart += 1;
    if (c == 'b')
    {
      note -= 1;
    }
    else
    {
      note += 1;
    }
  }

  int octave = str.substring(octaveStart).getIntValue();
  // A3 == 57.
  int result = octave * 12 + note + (57 - 4 * 12);
  return result;
}

int sfzero::Reader::triggerValue(const juce::String &str)
{
  if (str == "release")
  {
    return sfzero::Region::release;
  }
  if (str == "first")
  {
    return sfzero::Region::first;
  }
  if (str == "legato")
  {
    return sfzero::Region::legato;
  }
  return sfzero::Region::attack;
}

int sfzero::Reader::loopModeValue(const juce::String &str)
{
  if (str == "no_loop")
  {
    return sfzero::Region::no_loop;
  }
  if (str == "one_shot")
  {
    return sfzero::Region::one_shot;
  }
  if (str == "loop_continuous")
  {
    return sfzero::Region::loop_continuous;
  }
  if (str == "loop_sustain")
  {
    return sfzero::Region::loop_sustain;
  }
  return sfzero::Region::sample_loop;
}

void sfzero::Reader::finishRegion(sfzero::Region *region)
{
  sfzero::Region *newRegion = new sfzero::Region();

  *newRegion = *region;
  sound_->addRegion(newRegion);
}

void sfzero::Reader::error(const juce::String &message)
{
  juce::String fullMessage = message;

  fullMessage += " (line " + juce::String(line_) + ").";
  sound_->addError(fullMessage);
}
