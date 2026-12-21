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
#include <future>
#include <cstdio>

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
#elif AURIXON_PORTABLE_FACTORY && JUCE_MAC
#include <CommonCrypto/CommonDigest.h>
#include <curl/curl.h>
#elif AURIXON_PORTABLE_FACTORY && JUCE_LINUX
#include <openssl/evp.h>
#endif

namespace {
  constexpr const char* kAurixonReleaseApi =
      "https://api.github.com/repos/high28hutaba/AURIXON/releases/latest";
  constexpr const char* kAurixonReleasePath =
      "https://github.com/high28hutaba/AURIXON/releases/download/";
  constexpr const char* kFactoryApi = "https://api.github.com/repos/high28hutaba/AURIXON/";
  constexpr const char* kFactoryRaw = "https://raw.githubusercontent.com/high28hutaba/AURIXON/";
  constexpr const char* kFactoryArchive = "https://codeload.github.com/high28hutaba/AURIXON/zip/refs/heads/main";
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
      explicit AurixonInstallerHash(bool git_blob = false) : size_(git_blob ? 20 : 32) {
        if (BCryptOpenAlgorithmProvider(&algorithm_, git_blob ? BCRYPT_SHA1_ALGORITHM : BCRYPT_SHA256_ALGORITHM,
                                        nullptr, 0) >= 0)
          BCryptCreateHash(algorithm_, &hash_, nullptr, 0, nullptr, 0, 0);
      }
      ~AurixonInstallerHash() {
        if (hash_)
          BCryptDestroyHash(hash_);
        if (algorithm_)
          BCryptCloseAlgorithmProvider(algorithm_, 0);
      }
      bool add(const unsigned char* data, int bytes) {
        return hash_ && BCryptHashData(hash_, const_cast<unsigned char*>(data), static_cast<ULONG>(bytes), 0) >= 0;
      }
      String hex() {
        unsigned char digest[32];
        if (!hash_ || BCryptFinishHash(hash_, digest, size_, 0) < 0)
          return {};
        return String::toHexString(digest, size_, 0);
      }
    private:
      ULONG size_;
      BCRYPT_ALG_HANDLE algorithm_ = nullptr;
      BCRYPT_HASH_HANDLE hash_ = nullptr;
  };

  using FactoryBlobHash = AurixonInstallerHash;
#elif AURIXON_PORTABLE_FACTORY
  class FactoryBlobHash {
    public:
#if JUCE_MAC
      FactoryBlobHash() { CC_SHA1_Init(&state_); }
      bool add(const unsigned char* data, int bytes) { return CC_SHA1_Update(&state_, data, bytes) == 1; }
      String hex() {
        unsigned char digest[CC_SHA1_DIGEST_LENGTH];
        return CC_SHA1_Final(digest, &state_) == 1 ? String::toHexString(digest, sizeof(digest), 0) : String();
      }
    private:
      CC_SHA1_CTX state_ {};
#else
      FactoryBlobHash() : ctx_(EVP_MD_CTX_new(), &EVP_MD_CTX_free) {
        initialised_ = ctx_ && EVP_DigestInit_ex(ctx_.get(), EVP_sha1(), nullptr) == 1;
      }
      bool add(const unsigned char* data, int bytes) {
        return initialised_ && EVP_DigestUpdate(ctx_.get(), data, bytes) == 1;
      }
      String hex() {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int size = 0;
        if (!initialised_ || EVP_DigestFinal_ex(ctx_.get(), digest, &size) != 1)
          return {};
        return String::toHexString(digest, int(size), 0);
      }
    private:
      std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx_;
      bool initialised_ = false;
#endif
  };
#endif

#if JUCE_WINDOWS || AURIXON_PORTABLE_FACTORY
#if AURIXON_PORTABLE_FACTORY && JUCE_MAC
  bool fetchMacUpdate(const String& address, const char* accept, long timeout_ms, OutputStream& output,
                      int64 bytes, const std::function<bool()>& stop, long transfer_timeout_ms = 0) {
    // Use the system HTTPS client synchronously on the update worker. Its callbacks
    // finish before the staging stream or the updater can be destroyed.
    static const bool initialised = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    if (!initialised || stop())
      return false;
    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), &curl_easy_cleanup);
    if (!curl)
      return false;
    const std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(
        accept ? curl_slist_append(nullptr, accept) : nullptr, &curl_slist_free_all);
    if (accept && !headers)
      return false;

    struct Transfer {
      OutputStream& output;
      const std::function<bool()>& stop;
      size_t remaining;
    } transfer { output, stop, static_cast<size_t>(bytes) };
    const auto write = +[](char* data, size_t size, size_t count, void* context) -> size_t {
      auto& transfer = *static_cast<Transfer*>(context);
      if (size == 0 || count > transfer.remaining / size || transfer.stop())
        return 0;
      const size_t length = size * count;
      try {
        if (!transfer.output.write(data, length))
          return 0;
      }
      catch (...) {
        return 0;
      }
      transfer.remaining -= length;
      return length;
    };
    const auto progress = +[](void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
      return static_cast<Transfer*>(context)->stop() ? 1 : 0;
    };

    if (curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS, long(CURLPROTO_HTTPS)) != CURLE_OK ||
        curl_easy_setopt(curl.get(), CURLOPT_REDIR_PROTOCOLS, long(CURLPROTO_HTTPS)) != CURLE_OK)
      return false;
    curl_easy_setopt(curl.get(), CURLOPT_URL, address.toRawUTF8());
    curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(curl.get(), CURLOPT_USERAGENT, "AURIXON/3");
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_MAXREDIRS, 4L);
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT_MS, timeout_ms);
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT_MS,
                     transfer_timeout_ms > 0 ? transfer_timeout_ms : timeout_ms + 30000L);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, write);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, progress);
    curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, &transfer);
    long status = 0;
    return curl_easy_perform(curl.get()) == CURLE_OK &&
           curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status) == CURLE_OK && status == 200;
  }
#endif

  struct FactoryFile {
    String path;
    String hash;
    int64 bytes;
    int archive_entry = -1;
  };

  struct FactoryInventory {
    String commit;
    std::vector<FactoryFile> files;
  };

  bool isGitObjectId(const String& value) {
    return value.length() == 40 && value.containsOnly("0123456789abcdef");
  }

  var factoryGitHubJson(const String& endpoint) {
#if AURIXON_PORTABLE_FACTORY && JUCE_MAC
    MemoryOutputStream payload;
    if (!fetchMacUpdate(String(kFactoryApi) + endpoint, "Accept: application/vnd.github+json", 6000,
                        payload, 4 * 1024 * 1024, [] { return false; }))
      return {};
#else
    WebInputStream response(URL(String(kFactoryApi) + endpoint), false);
    response.withConnectionTimeout(6000).withExtraHeaders(
        "Accept: application/vnd.github+json\r\nUser-Agent: AURIXON/3\r\n");
    if (response.getStatusCode() != 200)
      return {};
    MemoryBlock payload;
    response.readIntoMemoryBlock(payload, 4 * 1024 * 1024);
#endif
    return JSON::parse(payload.toString());
  }

  bool isSafeFactoryPath(const String& path) {
    if (path.isEmpty() || path.startsWithChar('/') || path.endsWithChar('/') ||
        path.contains("//") || path.containsAnyOf("\\:*?\"<>|"))
      return false;
    StringArray parts;
    parts.addTokens(path, "/", "");
    for (const auto& part : parts) {
      if (part.isEmpty() || part.startsWithChar('.') || part.endsWithChar('.') ||
          part.endsWithChar(' ') || part.length() > 255)
        return false;
      for (auto chars = part.getCharPointer(); !chars.isEmpty();)
        if (chars.getAndAdvance() < 32)
          return false;
      auto stem = part.upToFirstOccurrenceOf(".", false, false).trimEnd().toUpperCase();
      if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
          stem == "CONIN$" || stem == "CONOUT$")
        return false;
      if (stem.length() == 4 && (stem.startsWith("COM") || stem.startsWith("LPT"))) {
        const auto digit = stem[3];
        if ((digit >= '1' && digit <= '9') || digit == 0xb9 || digit == 0xb2 || digit == 0xb3)
          return false;
      }
    }
    return true;
  }

  FactoryInventory readFactoryInventory() {
    FactoryInventory inventory;
    const auto head = factoryGitHubJson("commits/main");
    inventory.commit = head.getProperty("sha", {}).toString();
    const String root = head.getProperty("commit", {}).getProperty("tree", {}).getProperty("sha", {}).toString();
    if (!isGitObjectId(inventory.commit) || !isGitObjectId(root))
      return {};
    const auto root_tree = factoryGitHubJson("git/trees/" + root);
    const auto root_entries = root_tree.getProperty("tree", {});
    const auto* entries = root_entries.getArray();
    if (!entries || bool(root_tree.getProperty("truncated", true)))
      return {};
    String factory;
    for (const auto& entry : *entries)
      if (entry.getProperty("path", {}).toString() == "factory" &&
          entry.getProperty("type", {}).toString() == "tree")
        factory = entry.getProperty("sha", {}).toString();
    if (!isGitObjectId(factory))
      return {};
    const auto factory_tree = factoryGitHubJson("git/trees/" + factory + "?recursive=1");
    const auto factory_entries = factory_tree.getProperty("tree", {});
    entries = factory_entries.getArray();
    if (!entries || bool(factory_tree.getProperty("truncated", true)))
      return {};
    int64 total = 0;
    std::set<String> paths;
    for (const auto& item : *entries) {
      const auto path = item.getProperty("path", {}).toString();
      if (item.getProperty("type", {}).toString() == "tree" || path == "manifest.json")
        continue;
      if (path.equalsIgnoreCase("Presets/default.aurixon"))
        continue;
      const auto mode = item.getProperty("mode", {}).toString();
      const auto hash = item.getProperty("sha", {}).toString();
      const int64 bytes = item.getProperty("size", -1);
      if ((mode != "100644" && mode != "100755") || !isGitObjectId(hash) || !isSafeFactoryPath(path) ||
          bytes < 0 || bytes > kAurixonMaxInstallerBytes || !paths.insert(path.toLowerCase()).second)
        return {};
      total += bytes;
      if (total > 1024ll * 1024 * 1024)
        return {};
      inventory.files.push_back({ path, hash, bytes });
    }
    return inventory;
  }

  FactoryInventory checkFactoryInventory(bool force) {
    static CriticalSection cache_lock;
    static FactoryInventory cached;
    static double cached_at = 0.0;
    const ScopedLock lock(cache_lock);
    const double now = Time::getMillisecondCounterHiRes();
    if (force || cached.files.empty() || now - cached_at >= 300000.0) {
      cached = readFactoryInventory();
      cached_at = now;
    }
    return cached;
  }

  bool factoryBlobMatches(InputStream& source, const FactoryFile& file, const std::function<bool()>& stop,
                          FileOutputStream* destination = nullptr) {
#if JUCE_WINDOWS
    FactoryBlobHash hash(true);
#else
    FactoryBlobHash hash;
#endif
    const auto header = ("blob " + String(file.bytes)).toStdString();
    if (!hash.add(reinterpret_cast<const unsigned char*>(header.c_str()), int(header.size()) + 1))
      return false;
    unsigned char block[64 * 1024];
    int64 total = 0;
    while (!stop()) {
      const int count = source.read(block, sizeof(block));
      if (count <= 0)
        break;
      total += count;
      if (total > file.bytes || !hash.add(block, count) || (destination && !destination->write(block, count)))
        return false;
    }
    return !stop() && total == file.bytes && hash.hex().equalsIgnoreCase(file.hash);
  }

  bool isFactoryLink(const File& file) {
#if JUCE_WINDOWS
    const auto& full_path = file.getFullPathName();
    const auto path = full_path.toWideCharPointer();
    const DWORD attributes = GetFileAttributesW(path);
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
      return false;

    WIN32_FIND_DATAW entry {};
    const auto handle = FindFirstFileW(path, &entry);
    if (handle == INVALID_HANDLE_VALUE)
      return true;
    FindClose(handle);
    // Cloud storage placeholders can be reparse points without redirecting the path.
    return IsReparseTagNameSurrogate(entry.dwReserved0);
#else
    return file.isSymbolicLink();
#endif
  }

  bool installedFactoryFileMatches(const File& root, const FactoryFile& file, const std::function<bool()>& stop) {
    const auto location = root.getChildFile(file.path);
    if (!location.existsAsFile() || location.getSize() != file.bytes || isFactoryLink(location))
      return false;
    if (file.archive_entry >= 0)
      return !stop();
    FileInputStream stream(location);
    return stream.openedOk() && factoryBlobMatches(stream, file, stop);
  }

  bool factoryMatches(const File& root, const FactoryInventory& inventory, const std::function<bool()>& stop) {
    if (isFactoryLink(root))
      return false;
    std::set<String> paths;
    for (const auto& item : inventory.files) {
      if (!installedFactoryFileMatches(root, item, stop))
        return false;
      paths.insert(item.path.toLowerCase());
    }
    for (const auto& file : root.findChildFiles(File::findFiles, true)) {
#if JUCE_MAC
      if (file.getFileName() == ".DS_Store")
        continue;
#endif
      if (stop() || paths.count(file.getRelativePathFrom(root).replaceCharacter('\\', '/').toLowerCase()) == 0)
        return false;
    }
    return true;
  }

  bool fetchFactoryFile(const FactoryInventory& inventory, const FactoryFile& item, const File& installed,
                        const File& staging, const std::function<bool()>& stop) {
    const auto target = staging.getChildFile(item.path);
    if (installedFactoryFileMatches(installed, item, stop))
      return installed.getChildFile(item.path).copyFileTo(target);

    StringArray url_parts;
    url_parts.addTokens(item.path, "/", "");
    for (auto& part : url_parts)
      part = URL::addEscapeChars(part, false);
    const auto address = String(kFactoryRaw) + inventory.commit + "/factory/" + url_parts.joinIntoString("/");
    for (int attempt = 0; attempt < 2 && !stop(); ++attempt) {
      bool valid = false;
      {
#if AURIXON_PORTABLE_FACTORY && JUCE_MAC
        FileOutputStream output(target);
        valid = output.openedOk() && fetchMacUpdate(address, nullptr, 9000, output, item.bytes, stop);
        output.flush();
        valid = valid && output.getStatus().wasOk();
#else
        WebInputStream response(URL(address), false);
        response.withConnectionTimeout(9000).withExtraHeaders("User-Agent: AURIXON/3\r\n");
        if (response.getStatusCode() == 200) {
          FileOutputStream output(target);
          valid = output.openedOk() && factoryBlobMatches(response, item, stop, &output);
          output.flush();
          valid = valid && output.getStatus().wasOk();
        }
#endif
      }
#if AURIXON_PORTABLE_FACTORY && JUCE_MAC
      valid = valid && installedFactoryFileMatches(staging, item, stop);
#endif
      if (valid)
        return true;
      target.deleteFile();
    }
    return false;
  }

  Result fetchFactoryArchive(const File& path, const std::function<bool()>& stop,
                             const std::function<void(int)>& progress) {
    constexpr int64 kMaxArchiveSize = 256ll * 1024 * 1024;
    FileOutputStream output(path);
    if (!output.openedOk())
      return Result::fail("Could not open a temporary file for Factory. Check available space.");
#if AURIXON_PORTABLE_FACTORY && JUCE_MAC
    if (!fetchMacUpdate(kFactoryArchive, nullptr, 12000, output, kMaxArchiveSize, stop, 240000))
      return Result::fail("Could not download the Factory archive from GitHub.");
#else
    WebInputStream response(URL(kFactoryArchive), false);
    response.withConnectionTimeout(15000).withExtraHeaders("User-Agent: AURIXON/3\r\n");
    if (response.getStatusCode() != 200)
      return Result::fail("Could not download the Factory archive from GitHub.");
    const auto expected = response.getTotalLength();
    if (expected > kMaxArchiveSize)
      return Result::fail("The Factory archive exceeds its size limit.");
    char buffer[64 * 1024];
    int64 total = 0;
    int count;
    while (!stop() && (count = response.read(buffer, sizeof(buffer))) > 0) {
      total += count;
      if (total > kMaxArchiveSize || !output.write(buffer, size_t(count)))
        return Result::fail("Could not save the Factory archive. Check available space.");
      if (expected > 0)
        progress(int(total * 45 / expected));
    }
    if (stop() || total <= 0 || (expected > 0 && total != expected))
      return Result::fail("The Factory archive download was incomplete.");
#endif
    output.flush();
    return output.getStatus();
  }

  FactoryInventory readFactoryArchive(const ZipFile& archive) {
    FactoryInventory inventory;
    const String prefix = "AURIXON-main/factory/";
    int64 total = 0;
    std::set<String> paths;
    bool presets = false, wavetables = false;
    for (int i = 0; i < archive.getNumEntries(); ++i) {
      const auto* entry = archive.getEntry(i);
      if (!entry->filename.startsWith(prefix) || entry->filename.endsWithChar('/'))
        continue;
      const auto path = entry->filename.substring(prefix.length());
      if (path == "manifest.json" || path.equalsIgnoreCase("Presets/default.aurixon"))
        continue;
      if (entry->isSymbolicLink || !isSafeFactoryPath(path) || entry->uncompressedSize < 0 ||
          entry->uncompressedSize > kAurixonMaxInstallerBytes || !paths.insert(path.toLowerCase()).second)
        return {};
      total += entry->uncompressedSize;
      if (total > 1024ll * 1024 * 1024)
        return {};
      inventory.files.push_back({ path, {}, entry->uncompressedSize, i });
      presets |= path.startsWith("Presets/") && path.endsWithIgnoreCase(".aurixon");
      wavetables |= path.startsWith("Wavetables/") && path.endsWithIgnoreCase(".aurixontable");
    }
    return presets && wavetables ? std::move(inventory) : FactoryInventory {};
  }

  Result stageFactoryArchive(ZipFile& archive, const FactoryInventory& inventory, const File& staging,
                             const std::function<bool()>& stop, const std::function<void(int)>& progress) {
    char buffer[64 * 1024];
    size_t done = 0;
    for (const auto& item : inventory.files) {
      std::unique_ptr<InputStream> input(archive.createStreamForEntry(item.archive_entry));
      FileOutputStream output(staging.getChildFile(item.path));
      if (!input || !output.openedOk())
        return Result::fail("Could not open a Factory file in the archive.");
      int64 size = 0;
      int count;
      while (!stop() && (count = input->read(buffer, sizeof(buffer))) > 0) {
        size += count;
        if (size > item.bytes || !output.write(buffer, size_t(count)))
          return Result::fail("Could not unpack Factory. Check available space.");
      }
      output.flush();
      if (stop() || size != item.bytes || output.getStatus().failed())
        return Result::fail("A file in the Factory archive could not be fully unpacked.");
      progress(45 + int(++done * 50 / inventory.files.size()));
    }
    return Result::ok();
  }

  Result stageFactoryFiles(const FactoryInventory& inventory, const File& installed, const File& staging,
                           const std::function<bool()>& stop, const std::function<void(int)>& progress) {
    std::atomic<size_t> next { 0 }, done { 0 }, failed_file { inventory.files.size() };
    std::atomic<bool> failed { false };
    const auto cancelled = [&] { return failed.load() || stop(); };
    std::array<std::future<void>, 5> workers;
    try {
      for (auto& worker : workers) {
        worker = std::async(std::launch::async, [&] {
          while (!cancelled()) {
            const size_t index = next.fetch_add(1);
            if (index >= inventory.files.size())
              return;
            if (!fetchFactoryFile(inventory, inventory.files[index], installed, staging, cancelled)) {
              size_t no_failure = inventory.files.size();
              if (!cancelled())
                failed_file.compare_exchange_strong(no_failure, index);
              failed.store(true);
              return;
            }
            ++done;
          }
        });
      }
    }
    catch (...) { failed.store(true); }
    for (auto& worker : workers) {
      if (!worker.valid())
        continue;
      while (worker.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready)
        progress(int(done.load() * 95 / inventory.files.size()));
      try { worker.get(); }
      catch (...) { failed.store(true); }
    }
    if (!cancelled())
      return Result::ok();
    if (stop())
      return Result::fail("Factory installation was cancelled.");
    const auto index = failed_file.load();
    if (index < inventory.files.size())
      return Result::fail("Could not transfer or verify " +
                          inventory.files[index].path.fromLastOccurrenceOf("/", false, false) + ".");
    return Result::fail("Could not complete the Factory downloads. Try again.");
  }

  Result installFactoryInventory(const File& root, const FactoryInventory& inventory,
                                 const std::function<bool()>& stop,
                                 const std::function<void(int)>& progress, ZipFile* archive = nullptr) {
    if (inventory.files.empty())
      return Result::fail("Could not read the Factory file list from GitHub. Try again.");
    if (root.createDirectory().failed())
      return Result::fail("Could not create the AURIXON data folder. Check write access.");
    const auto installed = root.getChildFile("Factory");
    if (isFactoryLink(installed))
      return Result::fail("Factory points to another folder. Choose a local Factory folder.");
    const auto staging = root.getChildFile(".factory-staging-" + Uuid().toString());
    if (staging.createDirectory().failed())
      return Result::fail("Could not prepare the Factory folder. Check write access and free space.");
    for (const auto& file : inventory.files) {
      if (staging.getChildFile(file.path).getParentDirectory().createDirectory().failed()) {
        staging.deleteRecursively();
        return Result::fail("Could not prepare the Factory folder. Check write access and free space.");
      }
    }
    const auto staged = archive ? stageFactoryArchive(*archive, inventory, staging, stop, progress) :
                                  stageFactoryFiles(inventory, installed, staging, stop, progress);
    if (staged.failed() || !factoryMatches(staging, inventory, stop)) {
      staging.deleteRecursively();
      return staged.failed() ? staged : Result::fail("Could not verify the downloaded Factory library. Try again.");
    }

    InterProcessLock factory_lock("AURIXON Factory Installation");
    if (!factory_lock.enter(10000)) {
      staging.deleteRecursively();
      return Result::fail("AURIXON is already installing Factory content. Try again shortly.");
    }
    if (stop() || isFactoryLink(installed)) {
      factory_lock.exit();
      staging.deleteRecursively();
      return Result::fail("The Factory folder changed during installation. Try again.");
    }
    const auto previous = root.getNonexistentChildFile(".factory-previous", "", true);
    const bool had_previous = installed.exists();
    auto move = [](const File& from, const File& to) {
#if JUCE_WINDOWS
      return MoveFileW(from.getFullPathName().toWideCharPointer(), to.getFullPathName().toWideCharPointer()) != FALSE;
#else
      return std::rename(from.getFullPathName().toRawUTF8(), to.getFullPathName().toRawUTF8()) == 0;
#endif
    };
    bool installed_ok = false;
    bool restored = true;
    if (!had_previous || move(installed, previous)) {
      installed_ok = move(staging, installed);
      if (!installed_ok && had_previous)
        restored = move(previous, installed);
    }
    if (installed_ok) {
      // Directory moves are atomic on the same drive. A different TEMP drive is
      // handled by deleting the now-redundant rollback copy after the swap.
      if (had_previous) {
        const auto temp = File::getSpecialLocation(File::tempDirectory).getNonexistentChildFile(
            "AURIXON Factory Previous", "", true);
        if (!move(previous, temp))
          previous.deleteRecursively();
      }
      progress(100);
    }
    else
      staging.deleteRecursively();
    factory_lock.exit();
    if (installed_ok)
      return Result::ok();
    if (!restored)
      return Result::fail("Could not restore Factory. The previous library is in " + previous.getFileName() + ".");
    return Result::fail("Could not replace Factory. Check that the folder is writable and try again.");
  }

  Result restoreFactory(const File& root, const std::function<bool()>& stop,
                        const std::function<void(int)>& progress, bool archive_only = false) {
    if (!archive_only) {
      const auto inventory = readFactoryInventory();
      if (!inventory.files.empty()) {
        if (factoryMatches(root.getChildFile("Factory"), inventory, stop))
          return Result::ok();
        return installFactoryInventory(root, inventory, stop, progress);
      }
    }

    TemporaryFile temporary(".zip");
    const auto download = fetchFactoryArchive(temporary.getFile(), stop, progress);
    if (download.failed())
      return download;
    ZipFile archive(temporary.getFile());
    return installFactoryInventory(root, readFactoryArchive(archive), stop, progress, &archive);
  }

#endif

#if JUCE_WINDOWS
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
  download_url_.clear();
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

#if JUCE_WINDOWS || AURIXON_PORTABLE_FACTORY
bool aurixonInstallFactoryContent(const juce::File& root, bool archive_only) {
  const auto result = restoreFactory(root, [] { return false; }, [](int) {}, archive_only);
  if (result.failed()) {
    std::fprintf(stderr, "%s\n", result.getErrorMessage().toRawUTF8());
    std::fflush(stderr);
  }
  return result.wasOk();
}
#endif

void UpdateCheckSection::findRelease() {
  repairing_factory_.store(false);
  const auto report_unavailable = [this](const String& message) {
#if JUCE_WINDOWS || AURIXON_PORTABLE_FACTORY
    if (!threadShouldExit() && (manual_.load() ||
        !LoadSave::getDataDirectory().getChildFile("Factory/Presets").isDirectory())) {
      repairing_factory_.store(true);
      report(State::available, "Could not check for changes. Restore Factory from GitHub?");
      return;
    }
#endif
    report(State::error, message);
  };
#if AURIXON_PORTABLE_FACTORY && JUCE_MAC
  const auto release = factoryGitHubJson("releases/latest");
  if (release.isVoid()) {
    report_unavailable("Could not check GitHub Releases.");
    return;
  }
#else
  WebInputStream response(URL(kAurixonReleaseApi), false);
  response.withConnectionTimeout(6000).withExtraHeaders(
      "Accept: application/vnd.github+json\r\nUser-Agent: AURIXON/2\r\n");
  if (response.getStatusCode() != 200) {
    report_unavailable("Could not check GitHub Releases.");
    return;
  }
  MemoryBlock payload;
  response.readIntoMemoryBlock(payload, 1024 * 1024);
  const auto release = JSON::parse(payload.toString());
#endif
  const auto tag = release.getProperty("tag_name", "").toString();
  auto version = tag.startsWithChar('v') ? tag.substring(1) : tag;
  if (!isAurixonReleaseVersion(version)) {
    report_unavailable("The release version could not be read.");
    return;
  }
  const int installed_comparison = LoadSave::compareVersionStrings(aurixonReleaseVersion(), version);
#if JUCE_WINDOWS || AURIXON_PORTABLE_FACTORY
  if (installed_comparison >= 0 && !threadShouldExit()) {
    const auto inventory = checkFactoryInventory(manual_.load());
    if (inventory.files.empty()) {
      report_unavailable("Could not check Factory content on GitHub.");
      return;
    }
    const auto installed = LoadSave::getDataDirectory().getChildFile("Factory");
    if (!factoryMatches(installed, inventory, [this] { return threadShouldExit(); })) {
      if (threadShouldExit())
        return;
      repairing_factory_.store(true);
      report(State::available, "Factory content differs from GitHub. Replace the local Factory library?");
      return;
    }
  }
#endif
  if (installed_comparison >= 0) {
    report(State::current, "AURIXON and the Factory library are up to date.");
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
        report(State::available, "Version " + version + " is available.");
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
#if JUCE_WINDOWS || AURIXON_PORTABLE_FACTORY
  if (repairing_factory_.load()) {
    const auto installed = restoreFactory(LoadSave::getDataDirectory(),
        [this] { return threadShouldExit(); }, [this](int percent) {
          if (progress_.exchange(percent) != percent)
            triggerAsyncUpdate();
        });
    report(installed.wasOk() ? State::current : State::error,
           installed.wasOk() ? "Factory library updated." : installed.getErrorMessage());
    return;
  }
#endif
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
    caption = repairing_factory_.load() ? "Updating Factory library" : "Downloading update";
  else if (state == State::ready)
    caption = launched_ ? "Installer opened" : "Ready to install";

  title_->setText(caption);
  if (state == State::checking)
    detail_text_->setText("Checking for app and Factory updates…");
  else if (downloading)
    detail_text_->setText(String(progress_.load()) + "%");
  else
    detail_text_->setText(detail_);

  if (actionable)
    action_->setText(repairing_factory_.load() ? "Replace Factory" : state == State::ready ? "Open installer"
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
    if (!repairing_factory_.load() && download_url_.isEmpty()) {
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
