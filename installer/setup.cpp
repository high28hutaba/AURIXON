// setup.cpp -- AURIXON installer and uninstaller.
// Windows 11 x64, C++17, MSVC. Win32 + GDI+, no runtime dependencies.
//
// Built twice: once as the setup (payload appended to the image) and once as
// the uninstaller (-DAURIXON_UNINSTALLER). Both share the wizard. An extra
// -DAURIXON_DEVROOT build redirects every path into %TEMP% for testing.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <objbase.h>
#include <gdiplus.h>
#include <tlhelp32.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <vector>
#include <string>
#include <map>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "version.lib")

#define IDI_APP       101
#define IDB_SPLASH    102
#define IDR_WORDMARK  103
#define IDR_MARK      104
#define IDR_CERT      106
#define IDB_BG        107

// SHA-1 of the HIGH28 code signing certificate. Setup adds it to the local
// machine root and trusted publisher stores so the signed binaries verify;
// uninstall removes the same entry.
static const wchar_t* kCertThumb = L"17FEE742AE144E700E25E166C5A09E024164E05D";

static const wchar_t* kProduct   = L"AURIXON";
static const wchar_t* kVersion   = L"3.4.0";
static const wchar_t* kPublisher = L"HIGH28";
static const wchar_t* kKeyName   = L"AURIXON";

// --------------------------------------------------------------------------
// palette
// --------------------------------------------------------------------------
// Classic keygen skin: artwork fills the window, a near-black panel sits on
// top, and every control is a light 3D bevel with black ink and a hard edge.
static const COLORREF C_BG       = RGB(0x08, 0x09, 0x0B);
static const COLORREF C_HEAD     = RGB(0x08, 0x09, 0x0B);
static const COLORREF C_FOOT     = RGB(0x08, 0x09, 0x0B);
static const COLORREF C_LINE     = RGB(0x3A, 0x3A, 0x3A);
static const COLORREF C_TEXT     = RGB(0x0B, 0x0B, 0x0B);
static const COLORREF C_DIM      = RGB(0x33, 0x33, 0x33);
static const COLORREF C_FAINT    = RGB(0x62, 0x62, 0x62);
static const COLORREF C_ACCENT   = RGB(0x2B, 0xD8, 0xAE);
static const COLORREF C_TRACK    = RGB(0x14, 0x14, 0x14);
static const COLORREF C_FIELD    = RGB(0xFF, 0xFF, 0xFF);
static const COLORREF C_FACE     = RGB(0xEA, 0xEA, 0xEA);
static const COLORREF C_FACE_HI  = RGB(0xFF, 0xFF, 0xFF);
static const COLORREF C_FACE_LO  = RGB(0x84, 0x84, 0x84);
static const COLORREF C_EDGE     = RGB(0x06, 0x06, 0x06);
static const COLORREF C_PANEL    = RGB(0x03, 0x04, 0x05);
static const COLORREF C_INK      = RGB(0x0A, 0x0A, 0x0A);
static const COLORREF C_LABEL    = RGB(0xF2, 0xF2, 0xF2);

static HINSTANCE g_inst = nullptr;
static float     g_scale = 1.0f;
static ULONG_PTR g_gdiplus = 0;
static HWND      g_hwnd = nullptr;
static HWND      g_edit = nullptr;
static HBRUSH    g_field_brush = nullptr;

static inline int S(int v) { return (int)(v * g_scale + 0.5f); }

// --------------------------------------------------------------------------
// helpers
// --------------------------------------------------------------------------
static std::wstring Fmt(const wchar_t* fmt, ...) {
  wchar_t buf[2048];
  va_list ap;
  va_start(ap, fmt);
  _vsnwprintf_s(buf, _TRUNCATE, fmt, ap);
  va_end(ap);
  return std::wstring(buf);
}

static std::wstring Join(const std::wstring& a, const std::wstring& b) {
  if (a.empty()) return b;
  if (a.back() == L'\\' || a.back() == L'/') return a + b;
  return a + L"\\" + b;
}

static std::wstring ShellFolder(REFKNOWNFOLDERID id) {
  PWSTR p = nullptr;
  if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &p)) || !p) return L"";
  std::wstring s(p);
  CoTaskMemFree(p);
  return s;
}

static std::wstring CommonFiles() {
  wchar_t buf[MAX_PATH];
  if (GetEnvironmentVariableW(L"CommonProgramFiles", buf, MAX_PATH)) return buf;
  return L"C:\\Program Files\\Common Files";
}

// A test build writes everything under one temporary folder and keeps its
// registry entries per user, so the wizard can be exercised without elevation.
// The release binaries are compiled without the define and never see this.
#ifdef AURIXON_DEVROOT
static const std::wstring& DevRoot() {
  static std::wstring dir;
  if (dir.empty()) {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    dir = Join(tmp, L"aurixon_dev");
  }
  return dir;
}
static std::wstring Vst3Root()     { return Join(DevRoot(), L"VST3"); }
static std::wstring DocumentsDir() { return Join(DevRoot(), L"Documents"); }
static std::wstring RoamingDir()   { return Join(DevRoot(), L"AppData"); }
static std::wstring LocalDir()     { return Join(DevRoot(), L"LocalData"); }
static std::wstring DesktopDir()   { return Join(DevRoot(), L"Desktop"); }
static std::wstring StartMenuDir() { return Join(DevRoot(), L"StartMenu"); }
static HKEY         RegRoot()      { return HKEY_CURRENT_USER; }
#else
static std::wstring Vst3Root()     { return Join(CommonFiles(), L"VST3"); }
static std::wstring DocumentsDir() { return ShellFolder(FOLDERID_Documents); }
static std::wstring RoamingDir()   { return ShellFolder(FOLDERID_RoamingAppData); }
static std::wstring LocalDir()     { return ShellFolder(FOLDERID_LocalAppData); }
static std::wstring DesktopDir()   { return ShellFolder(FOLDERID_PublicDesktop); }
static std::wstring StartMenuDir() { return Join(ShellFolder(FOLDERID_CommonPrograms), kKeyName); }
static HKEY         RegRoot()      { return HKEY_LOCAL_MACHINE; }
#endif

static std::wstring DefaultDir() { return Join(Vst3Root(), kKeyName); }
static std::wstring DataDir()    { return Join(DocumentsDir(), kKeyName); }

// Destination is chosen on the options page. The uninstaller derives it from
// its own location, so both binaries agree without a lookup.
static std::wstring g_dest;

static std::wstring ExeAt(const std::wstring& d)    { return Join(d, L"AURIXON.exe"); }
static std::wstring UninstAt(const std::wstring& d) { return Join(d, L"AURIXON Uninstall.exe"); }

static void EnsureDir(const std::wstring& p) {
  if (!p.empty()) SHCreateDirectoryExW(nullptr, p.c_str(), nullptr);
}

static void DeleteTree(const std::wstring& dir) {
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(Join(dir, L"*").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
      std::wstring child = Join(dir, fd.cFileName);
      SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) DeleteTree(child);
      else DeleteFileW(child.c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
  }
  RemoveDirectoryW(dir.c_str());
}

static bool DirEmpty(const std::wstring& dir) {
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(Join(dir, L"*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
  bool empty = true;
  do {
    if (wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..")) { empty = false; break; }
  } while (FindNextFileW(h, &fd));
  const DWORD result = GetLastError();
  FindClose(h);
  return empty && result == ERROR_NO_MORE_FILES;
}

#ifndef AURIXON_UNINSTALLER
static std::wstring ResolvedFolder(const std::wstring& path) {
  HANDLE handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE |
                              FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return L"";
  wchar_t buffer[MAX_PATH * 4];
  DWORD length = GetFinalPathNameByHandleW(handle, buffer, ARRAYSIZE(buffer), FILE_NAME_NORMALIZED);
  CloseHandle(handle);
  return (length != 0 && length < ARRAYSIZE(buffer)) ? std::wstring(buffer, length) : L"";
}

static bool SameOrBelow(const std::wstring& path, const std::wstring& root) {
  return !root.empty() && path.size() >= root.size() &&
         !_wcsnicmp(path.c_str(), root.c_str(), root.size()) &&
         (path.size() == root.size() || path[root.size()] == L'\\');
}

static std::vector<std::wstring> UserDataFolders(const std::wstring& documents, const std::wstring& roaming,
                                                 const std::wstring& local) {
  if (documents.empty() || roaming.empty() || local.empty()) return {};
  return { Join(documents, kKeyName), Join(roaming, kKeyName), Join(local, kKeyName) };
}

static bool CanResetUserData(const std::wstring& destination, const std::vector<std::wstring>& roots) {
  const std::wstring install_path = ResolvedFolder(destination);
  if (install_path.empty() || roots.empty()) return false;
  for (const auto& root : roots) {
    if (SameOrBelow(install_path, ResolvedFolder(root))) return false;
  }
  return true;
}

static bool ResetUserData(const std::vector<std::wstring>& roots) {
  // Renaming an AURIXON junction moves the junction itself and leaves its target in place.
  SYSTEMTIME time{};
  GetLocalTime(&time);
  const auto suffix = Fmt(L" Backup %04d%02d%02d-%02d%02d%02d-%03d-%lu", time.wYear, time.wMonth,
                          time.wDay, time.wHour, time.wMinute, time.wSecond, time.wMilliseconds,
                          GetCurrentProcessId());
  wchar_t temp[MAX_PATH]{};
  const DWORD length = GetTempPathW(ARRAYSIZE(temp), temp);
  if (length == 0 || length >= ARRAYSIZE(temp)) return false;
  const std::wstring backup_root = Join(temp, L"AURIXON" + suffix);
  if (!CreateDirectoryW(backup_root.c_str(), nullptr)) return false;
  std::vector<std::pair<std::wstring, std::wstring>> moved;
  auto rollback = [&moved, &backup_root] {
    for (auto it = moved.rbegin(); it != moved.rend(); ++it)
      MoveFileW(it->second.c_str(), it->first.c_str());
    RemoveDirectoryW(backup_root.c_str());
    return false;
  };

  for (const auto& root : roots) {
    const DWORD attrs = GetFileAttributesW(root.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
      const DWORD error = GetLastError();
      if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return rollback();
      continue;
    }
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) return rollback();
    if (!(attrs & FILE_ATTRIBUTE_REPARSE_POINT) && DirEmpty(root)) continue;
    const auto backup = Join(backup_root, std::to_wstring(moved.size()));
    if (!MoveFileW(root.c_str(), backup.c_str())) return rollback();
    moved.emplace_back(root, backup);
  }

  if (moved.empty()) RemoveDirectoryW(backup_root.c_str());
  const std::wstring& data = roots.front();
  EnsureDir(data.substr(0, data.find_last_of(L'\\')));
  if (CreateDirectoryW(data.c_str(), nullptr)) return true;
  const DWORD attrs = GetFileAttributesW(data.c_str());
  if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) &&
      !(attrs & FILE_ATTRIBUTE_REPARSE_POINT) && DirEmpty(data))
    return true;
  return rollback();
}
#endif

static void KillByName(const wchar_t* name) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return;
  PROCESSENTRY32W pe;
  pe.dwSize = sizeof(pe);
  if (Process32FirstW(snap, &pe)) {
    do {
      if (pe.th32ProcessID != GetCurrentProcessId() && !_wcsicmp(pe.szExeFile, name)) {
        HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
        if (p) {
          TerminateProcess(p, 0);
          WaitForSingleObject(p, 3000);
          CloseHandle(p);
        }
      }
    } while (Process32NextW(snap, &pe));
  }
  CloseHandle(snap);
}

// --------------------------------------------------------------------------
// inflate -- raw deflate (RFC 1951). pack.py compresses every payload entry
// with zlib's raw deflate, so the stub carries no decompressor library.
// --------------------------------------------------------------------------
namespace zl {

static const unsigned short kLenBase[29] = {
  3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
  35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const unsigned char kLenExtra[29] = {
  0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
  3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const unsigned short kDistBase[30] = {
  1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
  257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289,
  16385, 24577 };
static const unsigned char kDistExtra[30] = {
  0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
  7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

struct Bits {
  const unsigned char* p = nullptr;
  size_t n = 0;
  size_t pos = 0;
  unsigned int buf = 0;
  int cnt = 0;
  bool bad = false;

  void init(const unsigned char* data, size_t len) { p = data; n = len; }

  unsigned int get(int k) {
    if (!k) return 0;
    while (cnt < k) {
      if (pos >= n) { bad = true; return 0; }
      buf |= (unsigned int)p[pos++] << cnt;
      cnt += 8;
    }
    unsigned int v = buf & ((1u << k) - 1u);
    buf >>= k;
    cnt -= k;
    return v;
  }
};

struct Huff {
  unsigned short count[16];
  unsigned short symbol[288];

  bool build(const unsigned char* lens, int n) {
    memset(count, 0, sizeof(count));
    for (int i = 0; i < n; ++i) ++count[lens[i]];
    if (count[0] == n) return true;
    int left = 1;
    for (int len = 1; len < 16; ++len) {
      left <<= 1;
      left -= count[len];
      if (left < 0) return false;
    }
    unsigned short offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; ++len)
      offs[len + 1] = (unsigned short)(offs[len] + count[len]);
    for (int i = 0; i < n; ++i)
      if (lens[i]) symbol[offs[lens[i]]++] = (unsigned short)i;
    return true;
  }

  int decode(Bits& b) const {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; ++len) {
      code |= (int)b.get(1);
      if (b.bad) return -1;
      int c = count[len];
      if (code < first + c) return symbol[index + (code - first)];
      index += c;
      first = (first + c) << 1;
      code <<= 1;
    }
    return -1;
  }
};

static bool Run(const unsigned char* src, size_t len,
                std::vector<unsigned char>& out, size_t expect) {
  out.clear();
  out.reserve(expect + 64);
  Bits b;
  b.init(src, len);
  bool last = false;
  while (!last) {
    last = b.get(1) != 0;
    unsigned int type = b.get(2);
    if (b.bad) return false;

    if (type == 0) {
      // Stored block: drop the partial byte, then a length/nlength pair.
      b.buf = 0;
      b.cnt = 0;
      if (b.pos + 4 > b.n) return false;
      unsigned int lenv = (unsigned)b.p[b.pos] | ((unsigned)b.p[b.pos + 1] << 8);
      unsigned int nlen = (unsigned)b.p[b.pos + 2] | ((unsigned)b.p[b.pos + 3] << 8);
      b.pos += 4;
      if ((lenv ^ 0xFFFFu) != nlen) return false;
      if (b.pos + lenv > b.n) return false;
      out.insert(out.end(), b.p + b.pos, b.p + b.pos + lenv);
      b.pos += lenv;
      continue;
    }
    if (type == 3) return false;

    Huff lit, dist;
    if (type == 1) {
      unsigned char lens[288];
      int i = 0;
      for (; i < 144; ++i) lens[i] = 8;
      for (; i < 256; ++i) lens[i] = 9;
      for (; i < 280; ++i) lens[i] = 7;
      for (; i < 288; ++i) lens[i] = 8;
      if (!lit.build(lens, 288)) return false;
      for (i = 0; i < 30; ++i) lens[i] = 5;
      if (!dist.build(lens, 30)) return false;
    } else {
      unsigned int hlit = b.get(5) + 257;
      unsigned int hdist = b.get(5) + 1;
      unsigned int hclen = b.get(4) + 4;
      if (b.bad || hlit > 286 || hdist > 30) return false;
      static const unsigned char order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
      unsigned char lens[320];
      memset(lens, 0, sizeof(lens));
      for (unsigned int i = 0; i < hclen; ++i) lens[order[i]] = (unsigned char)b.get(3);
      if (b.bad || !lit.build(lens, 19)) return false;

      unsigned char all[288 + 30];
      unsigned int total = hlit + hdist, i = 0;
      while (i < total) {
        int sym = lit.decode(b);
        if (sym < 0) return false;
        if (sym < 16) { all[i++] = (unsigned char)sym; continue; }
        unsigned char val = 0;
        unsigned int rep = 0;
        if (sym == 16) {
          if (i == 0) return false;
          val = all[i - 1];
          rep = 3 + b.get(2);
        } else if (sym == 17) {
          rep = 3 + b.get(3);
        } else {
          rep = 11 + b.get(7);
        }
        if (b.bad || i + rep > total) return false;
        while (rep--) all[i++] = val;
      }
      if (!lit.build(all, (int)hlit)) return false;
      if (!dist.build(all + hlit, (int)hdist)) return false;
    }

    for (;;) {
      int sym = lit.decode(b);
      if (sym < 0) return false;
      if (sym < 256) {
        out.push_back((unsigned char)sym);
        continue;
      }
      if (sym == 256) break;
      sym -= 257;
      if (sym >= 29) return false;
      unsigned int length = kLenBase[sym] + b.get(kLenExtra[sym]);
      int dsym = dist.decode(b);
      if (b.bad || dsym < 0 || dsym >= 30) return false;
      unsigned int back = kDistBase[dsym] + b.get(kDistExtra[dsym]);
      if (back > out.size()) return false;
      size_t from = out.size() - back;
      for (unsigned int k = 0; k < length; ++k)
        out.push_back(out[from + k]);
    }
  }
  return out.size() == expect;
}

}  // namespace zl

// --------------------------------------------------------------------------
// payload
// --------------------------------------------------------------------------
struct Entry {
  std::wstring name;
  const unsigned char* data = nullptr;
  unsigned int size = 0;      // packed bytes in the image
  unsigned int raw_size = 0;  // bytes after inflate
};

static std::vector<unsigned char> g_image;
static std::vector<Entry> g_payload;

static bool LoadPayload() {
  wchar_t self[MAX_PATH];
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  HANDLE f = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz;
  GetFileSizeEx(f, &sz);
  g_image.resize((size_t)sz.QuadPart);
  DWORD read = 0;
  ReadFile(f, g_image.data(), (DWORD)g_image.size(), &read, nullptr);
  CloseHandle(f);
  if (g_image.size() < 32) return false;

  static const char magic[8] = { 'A', 'U', 'R', 'X', 'P', 'A', 'Y', '1' };
  // The image is signed after the payload is appended, so the certificate
  // table sits behind the trailer. Walk back to find the marker.
  const unsigned char* base = g_image.data();
  long long end = (long long)g_image.size() - 8;
  long long floor = (long long)g_image.size() - (8LL << 20);
  if (floor < 0) floor = 0;
  long long pos = -1;
  for (long long i = end; i >= floor; --i) {
    if (!memcmp(base + i, magic, 8)) { pos = i; break; }
  }
  if (pos < 8) return false;
  unsigned long long off = 0;
  memcpy(&off, base + pos - 8, 8);
  if (off + 8 > (unsigned long long)g_image.size()) return false;

  const unsigned char* p = g_image.data() + off;
  unsigned int fourcc = 0, count = 0;
  memcpy(&fourcc, p, 4); p += 4;
  if (fourcc != 0x58525541u) return false;
  memcpy(&count, p, 4); p += 4;
  for (unsigned int i = 0; i < count; ++i) {
    unsigned int name_bytes = 0, raw = 0, size = 0;
    memcpy(&name_bytes, p, 4); p += 4;
    Entry e;
    e.name.assign((const wchar_t*)p, name_bytes / sizeof(wchar_t));
    p += name_bytes;
    memcpy(&raw, p, 4); p += 4;
    memcpy(&size, p, 4); p += 4;
    e.data = p;
    e.size = size;
    e.raw_size = raw;
    p += size;
    g_payload.push_back(e);
  }
  return true;
}

// Inflates one entry into `out`. Returns false if the stream is malformed or
// does not land on the recorded size.
static bool UnpackEntry(const Entry& e, std::vector<unsigned char>& out) {
  return zl::Run(e.data, e.size, out, e.raw_size);
}

// --------------------------------------------------------------------------
// strings
// --------------------------------------------------------------------------
enum Lang { LANG_JA, LANG_EN };

struct Strings {
  const wchar_t* header_tag;
  const wchar_t* lang_switch;
  const wchar_t* browse;
  const wchar_t* install;
  const wchar_t* cancel;
  const wchar_t* back;

  const wchar_t* welcome_sub;
  const wchar_t* welcome_lead;
  const wchar_t* welcome_where;
  const wchar_t* label_program;
  const wchar_t* label_data;

  const wchar_t* options_title;
  const wchar_t* options_sub;
  const wchar_t* chk_standalone;
  const wchar_t* chk_desktop;
  const wchar_t* chk_startmenu;
  const wchar_t* label_dest;
  const wchar_t* options_note1;
  const wchar_t* options_note2;

  const wchar_t* progress_install;
  const wchar_t* progress_uninstall;
  const wchar_t* st_prepare;
  const wchar_t* st_copy;
  const wchar_t* st_uninstaller;
  const wchar_t* st_presets;
  const wchar_t* st_shortcuts;
  const wchar_t* st_registry;
  const wchar_t* st_trust;
  const wchar_t* st_done;
  const wchar_t* st_partial;
  const wchar_t* st_quit_app;
  const wchar_t* st_del_shortcuts;
  const wchar_t* st_del_files;
  const wchar_t* st_del_registry;
  const wchar_t* st_cleanup;

  const wchar_t* done_install_title;
  const wchar_t* done_install_sub;
  const wchar_t* done_uninstall_title;
  const wchar_t* done_uninstall_sub;
  const wchar_t* done_run;
  const wchar_t* close;

  const wchar_t* un_title;
  const wchar_t* un_lead;
  const wchar_t* un_will_remove;
  const wchar_t* un_shortcuts;
  const wchar_t* un_keeps;
  const wchar_t* un_remove;

  const wchar_t* broken;
  const wchar_t* browse_title;
  const wchar_t* bgm_prompt;

  const wchar_t* about;
  const wchar_t* exit_;
  const wchar_t* presents;
  const wchar_t* about_line1;
  const wchar_t* about_line2;

  const wchar_t* label_product;
  const wchar_t* label_path;
  const wchar_t* label_presets;
  const wchar_t* launch;
  const wchar_t* un_keeps2;
  const wchar_t* reset_note;
  const wchar_t* reset_failed;
  const wchar_t* legacy_vst3_in_use;
};

static const Strings kStrings[2] = {
  {
    L"セットアップ", L"EN",
    L"参照…", L"インストール", L"キャンセル", L"戻る",

    L"VST3 プラグイン / スタンドアロン",
    L"このコンピューターに AURIXON をインストールします。",
    L"セットアップは次の場所にファイルを配置します。",
    L"プログラム", L"プリセット / ユーザーデータ",

    L"インストール オプション",
    L"インストールする内容とショートカットの作成先を選んでください。",
    L"スタンドアロン版 (AURIXON.exe) をインストールする",
    L"デスクトップにショートカットを作成する",
    L"スタートメニューにショートカットを作成する",
    L"インストール先",
    L"アンインストールは「設定 > アプリ」、またはスタートメニューの",
    L"「AURIXON をアンインストール」から実行できます。",

    L"インストールしています", L"削除しています",
    L"準備しています…", L"コピーしています:  ", L"アンインストーラーを配置しています…",
    L"プリセットフォルダーを準備しています…", L"ショートカットを作成しています…",
    L"レジストリを登録しています…", L"署名を信頼済みにしています…",
    L"完了しました", L"インストールを完了できませんでした",
    L"アプリケーションを終了しています…", L"ショートカットを削除しています…",
    L"ファイルを削除しています…", L"レジストリを削除しています…",
    L"アンインストーラーを片付けています…",

    L"インストールが完了しました", L"AURIXON 3.4.0 がこのコンピューターに登録されました。",
    L"アンインストールが完了しました", L"AURIXON のファイルとショートカットを削除しました。",
    L"セットアップを閉じたあと AURIXON を起動する", L"閉じる",

    L"アンインストール", L"AURIXON をこのコンピューターから削除します。",
    L"次の項目が削除されます。", L"デスクトップとスタートメニューのショートカット",
    L"プリセット (%s) は残します。", L"削除",

    L"セットアップデータが壊れています。", L"インストール先を選択",
    L"うるさくしますか？\n\n「はい」を選ぶと、セットアップ中にBGMが流れます。",

    L"バージョン情報", L"終了", L"-  T E A M   H I G H 2 8   P R E S E N T S  -",
    L"VST3 プラグイン / スタンドアロン", L"発行元 HIGH28 ・ 署名済みビルド",
    L"製品 ：", L"場所 ：", L"プリセット ：", L"起動",
    L"プリセットとユーザーデータは残ります。",
    L"AURIXON のデータを退避して初期化します。Vital のデータは保持します。",
    L"AURIXON のユーザーデータを初期化できませんでした。",
    L"旧版の AURIXON VST3 が使用中です。DAW を閉じてから再試行してください。",
  },
  {
    L"SETUP", L"JA",
    L"Browse…", L"Install", L"Cancel", L"Back",

    L"VST3 plug-in / standalone",
    L"AURIXON will be installed on this computer.",
    L"Setup will place files in the following locations.",
    L"Programs", L"Presets / user data",

    L"Install options",
    L"Choose what to install and where shortcuts should go.",
    L"Install the standalone build (AURIXON.exe)",
    L"Create a desktop shortcut",
    L"Create a Start menu shortcut",
    L"Install location",
    L"Uninstall from Settings > Apps, or from the Start menu entry",
    L"named \"AURIXON Uninstall\".",

    L"Installing", L"Removing",
    L"Preparing…", L"Copying:  ", L"Placing the uninstaller…",
    L"Preparing the preset folder…", L"Creating shortcuts…",
    L"Registering the application…", L"Trusting the signature…",
    L"Finished", L"Installation could not finish",
    L"Closing the application…", L"Removing shortcuts…",
    L"Removing files…", L"Removing registry entries…",
    L"Removing the uninstaller…",

    L"Installation complete", L"AURIXON 3.4.0 is now registered on this computer.",
    L"Uninstall complete", L"The AURIXON files and shortcuts have been removed.",
    L"Launch AURIXON after closing setup", L"Close",

    L"Uninstall", L"AURIXON will be removed from this computer.",
    L"The following items will be removed.", L"Desktop and Start menu shortcuts",
    L"Presets (%s) will be kept.", L"Remove",

    L"Setup data is damaged.", L"Choose the install location",
    L"Make some noise?\n\nChoose Yes to play music during setup.",

    L"About", L"Exit", L"-  T E A M   H I G H 2 8   P R E S E N T S  -",
    L"VST3 plug-in / standalone build", L"Published by HIGH28 ・ signed build",
    L"Product :", L"Folder :", L"Presets :", L"Launch",
    L"Presets and user data will be kept.",
    L"AURIXON user data will be backed up and reset. Vital data is kept.",
    L"AURIXON user data could not be reset.",
    L"An older AURIXON VST3 is in use. Close your DAW and run setup again.",
  },
};

static int g_lang = LANG_JA;
static const Strings& T() { return kStrings[g_lang]; }

#ifdef AURIXON_UNINSTALLER
static const wchar_t* kWindowTitleJA = L"AURIXON アンインストール";
static const wchar_t* kWindowTitleEN = L"AURIXON Uninstall";
#else
static const wchar_t* kWindowTitleJA = L"AURIXON 3.4.0 セットアップ";
static const wchar_t* kWindowTitleEN = L"AURIXON 3.4.0 Setup";
#endif

// --------------------------------------------------------------------------
// drawing primitives
// --------------------------------------------------------------------------
static std::map<int, HFONT> g_fonts;

static HFONT Font(int px, int weight) {
  int key = px * 1000 + weight;
  auto it = g_fonts.find(key);
  if (it != g_fonts.end()) return it->second;
  HFONT f = CreateFontW(-S(px), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                        g_lang == LANG_JA ? L"Yu Gothic UI" : L"Segoe UI");
  g_fonts[key] = f;
  return f;
}

static void ResetFonts() {
  for (auto& kv : g_fonts) DeleteObject(kv.second);
  g_fonts.clear();
}

static void Text(HDC dc, const std::wstring& s, int x, int y, int w, int h,
                 int px, int weight, COLORREF c, UINT flags = DT_LEFT | DT_SINGLELINE) {
  HFONT old = (HFONT)SelectObject(dc, Font(px, weight));
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, c);
  RECT r{ S(x), S(y), S(x + w), S(y + h) };
  DrawTextW(dc, s.c_str(), (int)s.size(), &r, flags | DT_NOPREFIX);
  SelectObject(dc, old);
}

static Gdiplus::Image* LoadPng(int id) {
  HRSRC res = FindResourceW(g_inst, MAKEINTRESOURCEW(id), RT_RCDATA);
  if (!res) return nullptr;
  DWORD sz = SizeofResource(g_inst, res);
  HGLOBAL h = LoadResource(g_inst, res);
  if (!h || !sz) return nullptr;
  void* data = LockResource(h);
  HGLOBAL copy = GlobalAlloc(GMEM_MOVEABLE, sz);
  void* dst = GlobalLock(copy);
  memcpy(dst, data, sz);
  GlobalUnlock(copy);
  IStream* stream = nullptr;
  if (FAILED(CreateStreamOnHGlobal(copy, TRUE, &stream)) || !stream) {
    GlobalFree(copy);
    return nullptr;
  }
  Gdiplus::Image* img = Gdiplus::Image::FromStream(stream);
  stream->Release();
  if (!img || img->GetLastStatus() != Gdiplus::Ok) return nullptr;
  return img;
}

static void DrawPng(HDC dc, int id, int x, int y, int w, int h) {
  static std::map<int, Gdiplus::Image*> cache;
  auto it = cache.find(id);
  if (it == cache.end()) it = cache.insert({ id, LoadPng(id) }).first;
  Gdiplus::Image* img = it->second;
  if (!img) return;
  Gdiplus::Graphics g(dc);
  g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
  g.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
  g.DrawImage(img, S(x), S(y), S(w), S(h));
}

static void RoundPath(Gdiplus::GraphicsPath* p, const RECT& r, int rad) {
  int d = rad * 2;
  p->AddArc(r.left, r.top, d, d, 180, 90);
  p->AddArc(r.right - d, r.top, d, d, 270, 90);
  p->AddArc(r.right - d, r.bottom - d, d, d, 0, 90);
  p->AddArc(r.left, r.bottom - d, d, d, 90, 90);
  p->CloseFigure();
}

static RECT LRect(int x, int y, int w, int h) {
  return RECT{ S(x), S(y), S(x + w), S(y + h) };
}

static void FillRoundColor(HDC dc, RECT r, int rad, COLORREF c) {
  Gdiplus::Graphics g(dc);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  Gdiplus::GraphicsPath p;
  RoundPath(&p, r, S(rad));
  Gdiplus::SolidBrush b(Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)));
  g.FillPath(&b, &p);
}

static void StrokeRoundColor(HDC dc, RECT r, int rad, COLORREF c) {
  Gdiplus::Graphics g(dc);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  Gdiplus::GraphicsPath p;
  RoundPath(&p, r, S(rad));
  Gdiplus::Pen pen(Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)), (float)S(1));
  g.DrawPath(&pen, &p);
}

static void FillSolid(HDC dc, int x, int y, int w, int h, COLORREF c) {
  RECT r{ S(x), S(y), S(x + w), S(y + h) };
  HBRUSH b = CreateSolidBrush(c);
  FillRect(dc, &r, b);
  DeleteObject(b);
}

// --------------------------------------------------------------------------
// shortcuts and registry
// --------------------------------------------------------------------------
static bool MakeShortcut(const std::wstring& lnk, const std::wstring& target,
                         const std::wstring& desc, const std::wstring& icon) {
  IShellLinkW* link = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                              IID_IShellLinkW, (void**)&link)))
    return false;
  EnsureDir(lnk.substr(0, lnk.find_last_of(L'\\')));
  link->SetPath(target.c_str());
  link->SetDescription(desc.c_str());
  if (!icon.empty()) link->SetIconLocation(icon.c_str(), 0);
  link->SetWorkingDirectory(target.substr(0, target.find_last_of(L'\\')).c_str());
  IPersistFile* pf = nullptr;
  bool ok = false;
  if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, (void**)&pf))) {
    ok = SUCCEEDED(pf->Save(lnk.c_str(), TRUE));
    pf->Release();
  }
  link->Release();
  return ok;
}

static void WriteString(HKEY k, const wchar_t* name, const std::wstring& v) {
  RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(),
                 (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}

static void WriteDword(HKEY k, const wchar_t* name, DWORD v) {
  RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
}

static void RegisterInstall(bool standalone) {
  HKEY k = nullptr;
  std::wstring sub = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\") + kKeyName;
  if (SUCCEEDED(RegCreateKeyExW(RegRoot(), sub.c_str(), 0, nullptr, 0,
                                KEY_WRITE, nullptr, &k, nullptr))) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    WriteString(k, L"DisplayName", std::wstring(kProduct) + L" " + kVersion);
    WriteString(k, L"DisplayVersion", kVersion);
    WriteString(k, L"Publisher", kPublisher);
    WriteString(k, L"InstallLocation", g_dest);
    WriteString(k, L"DisplayIcon", ExeAt(g_dest));
    WriteString(k, L"UninstallString", Fmt(L"\"%s\"", UninstAt(g_dest).c_str()));
    WriteString(k, L"QuietUninstallString", Fmt(L"\"%s\" /S", UninstAt(g_dest).c_str()));
    WriteString(k, L"InstallDate", Fmt(L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay));
    WriteDword(k, L"NoModify", 1);
    WriteDword(k, L"NoRepair", 1);
    WriteDword(k, L"EstimatedSize", standalone ? 15700 : 7600);
    RegCloseKey(k);
  }
  HKEY a = nullptr;
  if (SUCCEEDED(RegCreateKeyExW(RegRoot(), (std::wstring(L"SOFTWARE\\") + kKeyName).c_str(),
                                0, nullptr, 0, KEY_WRITE, nullptr, &a, nullptr))) {
    WriteString(a, L"InstallDir", g_dest);
    WriteString(a, L"Version", kVersion);
    WriteString(a, L"Publisher", kPublisher);
    RegCloseKey(a);
  }
}

static void UnregisterInstall() {
  std::wstring sub = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\") + kKeyName;
  RegDeleteTreeW(RegRoot(), sub.c_str());
  RegDeleteTreeW(RegRoot(), (std::wstring(L"SOFTWARE\\") + kKeyName).c_str());
}

// --------------------------------------------------------------------------
// certificate
// --------------------------------------------------------------------------
static bool HexToBytes(const std::wstring& hex, BYTE* out, DWORD size) {
  if (hex.size() != size * 2) return false;
  for (DWORD i = 0; i < size; ++i) {
    wchar_t two[3] = { hex[i * 2], hex[i * 2 + 1], 0 };
    wchar_t* end = nullptr;
    long v = wcstol(two, &end, 16);
    if (end == two) return false;
    out[i] = (BYTE)v;
  }
  return true;
}

static bool TrustCertificate() {
#ifdef AURIXON_DEVROOT
  return true;
#else
  HRSRC res = FindResourceW(g_inst, MAKEINTRESOURCEW(IDR_CERT), RT_RCDATA);
  if (!res) return false;
  DWORD sz = SizeofResource(g_inst, res);
  HGLOBAL h = LoadResource(g_inst, res);
  if (!h || !sz) return false;
  const BYTE* der = (const BYTE*)LockResource(h);
  if (!der) return false;

  const wchar_t* stores[] = { L"ROOT", L"TRUSTEDPUBLISHER" };
  bool ok = false;
  for (const wchar_t* name : stores) {
    HCERTSTORE st = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
                                  CERT_SYSTEM_STORE_LOCAL_MACHINE | CERT_STORE_OPEN_EXISTING_FLAG,
                                  name);
    if (!st) continue;
    if (CertAddEncodedCertificateToStore(st, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING,
                                         der, sz, CERT_STORE_ADD_REPLACE_EXISTING, nullptr))
      ok = true;
    CertCloseStore(st, 0);
  }
  return ok;
#endif
}

static void UntrustCertificate() {
#ifdef AURIXON_DEVROOT
  return;
#else
  BYTE hash[20];
  if (!HexToBytes(kCertThumb, hash, sizeof(hash))) return;
  const wchar_t* stores[] = { L"ROOT", L"TRUSTEDPUBLISHER" };
  for (const wchar_t* name : stores) {
    HCERTSTORE st = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
                                  CERT_SYSTEM_STORE_LOCAL_MACHINE | CERT_STORE_OPEN_EXISTING_FLAG,
                                  name);
    if (!st) continue;
    for (;;) {
      PCCERT_CONTEXT c = CertFindCertificateInStore(st, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING,
                                                    0, CERT_FIND_HASH, hash, nullptr);
      if (!c) break;
      CertDeleteCertificateFromStore(c);
    }
    CertCloseStore(st, 0);
  }
#endif
}

static void FillRoundAlpha(HDC dc, RECT r, int rad, COLORREF c, BYTE alpha) {
  Gdiplus::Graphics g(dc);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  Gdiplus::GraphicsPath p;
  RoundPath(&p, r, S(rad));
  Gdiplus::SolidBrush b(Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c)));
  g.FillPath(&b, &p);
}

// --------------------------------------------------------------------------
// state
// --------------------------------------------------------------------------
enum Page { PAGE_WELCOME, PAGE_PROGRESS, PAGE_DONE };
enum Mode { MODE_INSTALL, MODE_UNINSTALL };
enum BtnRole { BTN_NONE, BTN_PRIMARY, BTN_SECONDARY, BTN_ABOUT, BTN_EXIT };

static struct Ui {
  Mode mode = MODE_INSTALL;
  Page page = PAGE_WELCOME;
  bool optStandalone = true;
  bool optDesktop = true;
  bool optStartMenu = true;
  bool runAfter = true;
  bool upgrade = false;
  bool install_ok = true;
  bool factory_installed = true;
  bool busy = false;
  bool about = false;
  float progress = 0.0f;
  std::wstring status;
} g;

// Three wide slots, then a fixed row of small square buttons (about / language
// / close) on the right, exactly like the reference skin's bottom row.
static RECT g_rBtn[3]{};
static bool g_hasBtn[3]{};
static int g_role[3]{};
static std::wstring g_btnLabel[3];

static RECT g_rAbout{}, g_rClose{}, g_rLang{}, g_rChk1{}, g_rChk2{}, g_rChk3{},
            g_rChk4{}, g_rBrowse{};
static bool g_showAbout = false, g_hasChk1 = false, g_hasChk2 = false, g_hasChk3 = false,
            g_hasChk4 = false, g_hasBrowse = false;

// Square window: artwork on top, panel over the lower half.
static const int kW = 528;
static const int kH = 530;
static const int kPanelX = 10;
static const int kPanelW = 508;
static const int kPanelY = 238;
static const int kPanelH = kH - 10 - kPanelY;
static const int kLabelX = 18;
static const int kLabelW = 98;
static const int kFieldX = 122;
static const int kFieldW = 378;
static const int kFieldY = 252;
static const int kRowH = 26;
static const int kTextX = kFieldX;
static const int kMarqueeY = 436;
static const int kRowChk1 = 352;
static const int kRowChk2 = 380;
static const int kRowChk3 = 408;
static const int kBtnY = 474;
static const int kBtnH = 30;
static const int kSq = 26;

static bool InRect(const RECT& r, POINT p) { return PtInRect(&r, p) != FALSE; }

// --------------------------------------------------------------------------
// widgets
// --------------------------------------------------------------------------
static void Bevel(HDC dc, const RECT& r, bool raised, COLORREF face) {
  HBRUSH fb = CreateSolidBrush(face);
  FillRect(dc, &r, fb);
  DeleteObject(fb);

  HBRUSH edge = CreateSolidBrush(C_EDGE);
  FrameRect(dc, &r, edge);
  DeleteObject(edge);

  HPEN hi = CreatePen(PS_SOLID, 1, raised ? C_FACE_HI : C_FACE_LO);
  HPEN lo = CreatePen(PS_SOLID, 1, raised ? C_FACE_LO : C_FACE_HI);
  HPEN old = (HPEN)SelectObject(dc, hi);
  MoveToEx(dc, r.left + 1, r.bottom - 1, nullptr);
  LineTo(dc, r.left + 1, r.top + 1);
  LineTo(dc, r.right - 1, r.top + 1);
  SelectObject(dc, lo);
  MoveToEx(dc, r.left + 1, r.bottom - 1, nullptr);
  LineTo(dc, r.right - 1, r.bottom - 1);
  LineTo(dc, r.right - 1, r.top + 1);
  SelectObject(dc, old);
  DeleteObject(hi);
  DeleteObject(lo);
}

// White bold label text with a black halo, so it reads over the artwork the
// way the reference skin does.
static void TextOutline(HDC dc, const std::wstring& s, int x, int y, int w, int h,
                        int px, int weight, COLORREF c,
                        UINT flags = DT_LEFT | DT_SINGLELINE) {
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
      if (!dx && !dy) continue;
      Text(dc, s, x + dx, y + dy, w, h, px, weight, RGB(0x04, 0x04, 0x04), flags);
    }
  Text(dc, s, x, y, w, h, px, weight, c, flags);
}

static void FieldBox(HDC dc, RECT r) {
  Bevel(dc, r, false, C_FIELD);
}

static void Checkbox(HDC dc, RECT box, bool on, bool enabled) {
  Bevel(dc, box, false, enabled ? C_FIELD : RGB(0xC8, 0xC8, 0xC8));
  if (on && enabled) {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::Pen pen(Gdiplus::Color(255, 0x0A, 0x0A, 0x0A), (float)S(2.0));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    int x = box.left, y = box.top, u = box.right - box.left;
    g.DrawLine(&pen, x + u * 3 / 14, y + u * 7 / 14, x + u * 6 / 14, y + u * 10 / 14);
    g.DrawLine(&pen, x + u * 6 / 14, y + u * 10 / 14, x + u * 12 / 14, y + u * 4 / 14);
  }
}

static void ButtonAt(HDC dc, int x, int y, int w, int h, const std::wstring& label,
                     bool primary, bool enabled, RECT* out) {
  RECT r = LRect(x, y, w, h);
  if (out) *out = r;
  Bevel(dc, r, true, enabled ? C_FACE : RGB(0xB8, 0xB8, 0xB8));
  Text(dc, label, x, y + 1, w, h, 12, primary ? 700 : 400,
       enabled ? C_INK : C_FAINT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  if (primary && enabled) {
    // The primary button keeps the only accent in the skin: a 2px underline.
    FillSolid(dc, x + 2, y + h - 3, w - 4, 2, C_ACCENT);
  }
}


// The illustration covers the whole window; the panel is laid over it, so the
// skin reads as one piece the way the reference keygen does.
static void Backdrop(HDC dc) {
  static Gdiplus::Image* art = nullptr;
  static bool tried = false;
  if (!tried) {
    tried = true;
    art = LoadPng(IDB_BG);
  }

  int w = S(kW), h = S(kH);
  bool drawn = false;
  if (art && art->GetLastStatus() == Gdiplus::Ok) {
    Gdiplus::Graphics graphics(dc);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
    float sw = (float)art->GetWidth(), sh = (float)art->GetHeight();
    if (sw > 0.0f && sh > 0.0f) {
      float scale = std::max((float)w / sw, (float)h / sh);
      float dw = sw * scale, dh = sh * scale;
      graphics.DrawImage(art, Gdiplus::RectF((w - dw) * 0.5f, (h - dh) * 0.04f, dw, dh));
      drawn = true;
    }
  }
  if (!drawn)
    FillSolid(dc, 0, 0, kW, kH, C_BG);

  Gdiplus::Graphics overlay(dc);
  Gdiplus::SolidBrush dim(Gdiplus::Color(26, 0x00, 0x00, 0x00));
  overlay.FillRectangle(&dim, Gdiplus::Rect(0, 0, w, h));
}

static void Panel(HDC dc) {
  RECT r = LRect(kPanelX, kPanelY, kPanelW, kPanelH);
  Gdiplus::Graphics g(dc);
  g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
  Gdiplus::Rect gr(r.left, r.top, r.right - r.left, r.bottom - r.top);
  g.FillRectangle(&Gdiplus::SolidBrush(Gdiplus::Color(176, 0x03, 0x04, 0x05)), gr);
  g.DrawRectangle(&Gdiplus::Pen(Gdiplus::Color(255, 0xB6, 0xB6, 0xB6), (float)S(1)),
                  r.left, r.top, r.right - r.left - 1, r.bottom - r.top - 1);
}

static void ProgressBar(HDC dc, int x, int y, int w, int h, float t) {
  RECT r = LRect(x, y, w, h);
  Bevel(dc, r, false, RGB(0x0E, 0x0E, 0x0E));
  int iw = w - 4;
  int fw = (int)(iw * (t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t)));
  if (fw > 0) FillSolid(dc, x + 2, y + 2, fw, h - 4, C_ACCENT);
}

// The marquee bar: light face, mono ink, centred — the one line that ties the
// whole skin to the reference keygen.
static void Marquee(HDC dc) {
  RECT r = LRect(kFieldX, kMarqueeY, kFieldW, 28);
  Bevel(dc, r, false, C_FACE);
  Text(dc, T().presents, kFieldX, kMarqueeY + 1, kFieldW, 28, 11, 700,
       RGB(0x2A, 0x2A, 0x2A), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// --------------------------------------------------------------------------
// pages
// --------------------------------------------------------------------------
static void Label(HDC dc, const std::wstring& s, int y) {
  TextOutline(dc, s, kLabelX, y + 5, kLabelW, 20, 11, 700, C_LABEL,
              DT_RIGHT | DT_SINGLELINE);
}

static void PageWelcome(HDC dc) {
  int y1 = kFieldY, y2 = kFieldY + 34, y3 = kFieldY + 68;

  Label(dc, T().label_product, y1);
  FieldBox(dc, LRect(kFieldX, y1, kFieldW, kRowH));
  Text(dc, Fmt(L"%s  %s", kProduct, kVersion), kFieldX + 9, y1 + 4, kFieldW - 18, 20,
       11, 500, C_INK);

  Label(dc, T().label_path, y2);
  FieldBox(dc, LRect(kFieldX, y2, kFieldW, kRowH));
  g_rBrowse = LRect(kFieldX + kFieldW - kSq, y2 + 1, kSq, kRowH - 2);
  g_hasBrowse = true;
  Bevel(dc, g_rBrowse, true, C_FACE);
  Text(dc, L"\u2026", g_rBrowse.left, g_rBrowse.top + 1, kSq, kRowH - 2, 12, 700, C_INK,
       DT_CENTER | DT_VCENTER | DT_SINGLELINE);

  Label(dc, T().label_presets, y3);
  Text(dc, DataDir(), kFieldX + 2, y3 + 3, kFieldW - 4, 20, 10, 500, RGB(0xD8, 0xD8, 0xD8));
  TextOutline(dc, g.upgrade
                   ? (g_lang == LANG_JA ? L"更新時は現在のプリセットと設定を保持します。"
                                        : L"Your presets and settings will be kept during this update.")
                   : T().reset_note, kPanelX + 12, 432, kPanelW - 24, 20, 9, 500,
              C_LABEL, DT_CENTER | DT_SINGLELINE);

  bool st = g.optStandalone;
  g_rChk1 = LRect(kFieldX, kRowChk1, kFieldW, 22);
  g_hasChk1 = true;
  Checkbox(dc, LRect(kFieldX, kRowChk1 + 2, 16, 16), st, true);
  TextOutline(dc, T().chk_standalone, kFieldX + 26, kRowChk1, kFieldW - 26, 22, 10, 500,
              st ? C_LABEL : RGB(0x9A, 0x9A, 0x9A));

  g_rChk2 = LRect(kFieldX, kRowChk2, kFieldW, 22);
  g_hasChk2 = true;
  Checkbox(dc, LRect(kFieldX, kRowChk2 + 2, 16, 16), g.optDesktop && st, st);
  TextOutline(dc, T().chk_desktop, kFieldX + 26, kRowChk2, kFieldW - 26, 22, 10, 500,
              st ? (g.optDesktop ? C_LABEL : RGB(0x9A, 0x9A, 0x9A)) : RGB(0x6E, 0x6E, 0x6E));

  g_rChk3 = LRect(kFieldX, kRowChk3, kFieldW, 22);
  g_hasChk3 = true;
  Checkbox(dc, LRect(kFieldX, kRowChk3 + 2, 16, 16), g.optStartMenu && st, st);
  TextOutline(dc, T().chk_startmenu, kFieldX + 26, kRowChk3, kFieldW - 26, 22, 10, 500,
              st ? (g.optStartMenu ? C_LABEL : RGB(0x9A, 0x9A, 0x9A)) : RGB(0x6E, 0x6E, 0x6E));

  g_hasBtn[0] = g_hasBtn[1] = true;
  g_role[0] = BTN_PRIMARY;
  g_role[1] = BTN_SECONDARY;
  g_btnLabel[0] = T().install;
  g_btnLabel[1] = T().cancel;
}

static void PageProgress(HDC dc) {
  int x = kPanelX + 20, w = kPanelW - 40;

  TextOutline(dc, g.mode == MODE_INSTALL ? T().progress_install : T().progress_uninstall,
              x, 252, w, 24, 13, 700, C_LABEL, DT_CENTER | DT_SINGLELINE);
  ProgressBar(dc, x, 288, w, 18, g.progress);
  TextOutline(dc, Fmt(L"%d%%", (int)(g.progress * 100.0f)), x, 312, w, 20, 11, 700,
              C_ACCENT, DT_CENTER | DT_SINGLELINE);

  FieldBox(dc, LRect(x, 340, w, 34));
  Text(dc, g.status, x + 10, 347, w - 20, 20, 10, 500, C_INK, DT_LEFT | DT_SINGLELINE);
}

static void PageDone(HDC dc) {
  int cx = kW / 2;
  RECT box = LRect(cx - 22, 254, 44, 44);
  FieldBox(dc, box);
  {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::Pen pen(Gdiplus::Color(255, 0x1E, 0xB8, 0x92), (float)S(3.0));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    g.DrawLine(&pen, S(cx - 10), S(276), S(cx - 3), S(283));
    g.DrawLine(&pen, S(cx - 3), S(283), S(cx + 11), S(268));
  }

  const bool failed = g.mode == MODE_INSTALL && !g.install_ok;
  const wchar_t* title = g.mode == MODE_INSTALL ? T().done_install_title : T().done_uninstall_title;
  TextOutline(dc, failed ? T().st_partial : title,
              kPanelX, 312, kPanelW, 24, 14, 700, C_LABEL,
              DT_CENTER | DT_SINGLELINE);
  const wchar_t* subtitle = g.mode == MODE_INSTALL ? T().done_install_sub : T().done_uninstall_sub;
  TextOutline(dc, (failed || (g.mode == MODE_INSTALL && !g.factory_installed)) ? g.status : subtitle,
              kPanelX, 338, kPanelW, 20, 9, 500, RGB(0xCE, 0xCE, 0xCE),
              DT_CENTER | DT_SINGLELINE);

  if (g.mode == MODE_INSTALL && g.install_ok && g.optStandalone) {
    int w = 300, x = cx - w / 2;
    g_rChk4 = LRect(x, 376, w, 22);
    g_hasChk4 = true;
    Checkbox(dc, LRect(x, 378, 16, 16), g.runAfter, true);
    TextOutline(dc, T().done_run, x + 26, 376, w - 26, 22, 10, 500,
                g.runAfter ? C_LABEL : RGB(0x9A, 0x9A, 0x9A));
  }

  if (g.mode == MODE_INSTALL) {
    g_hasBtn[0] = g_hasBtn[1] = true;
    g_role[0] = BTN_PRIMARY;
    g_role[1] = BTN_SECONDARY;
    g_btnLabel[0] = T().launch;
    g_btnLabel[1] = T().close;
  } else {
    g_hasBtn[0] = true;
    g_role[0] = BTN_PRIMARY;
    g_btnLabel[0] = T().close;
  }
}

static void PageUninstallWelcome(HDC dc) {
  TextOutline(dc, T().un_lead, kPanelX, 250, kPanelW, 24, 13, 700, C_LABEL,
              DT_CENTER | DT_SINGLELINE);
  TextOutline(dc, T().un_will_remove, kPanelX, 276, kPanelW, 20, 9, 500,
              RGB(0xCE, 0xCE, 0xCE), DT_CENTER | DT_SINGLELINE);

  Label(dc, T().label_path, 306);
  FieldBox(dc, LRect(kFieldX, 306, kFieldW, kRowH));
  Text(dc, g_dest, kFieldX + 9, 310, kFieldW - 18, 20, 10, 500, C_INK);

  Label(dc, T().label_presets, 340);
  Text(dc, DataDir(), kFieldX + 2, 343, kFieldW - 4, 20, 10, 500, RGB(0xD8, 0xD8, 0xD8));

  TextOutline(dc, T().un_shortcuts, kPanelX, 380, kPanelW, 20, 9, 500,
              RGB(0x9A, 0x9A, 0x9A), DT_CENTER | DT_SINGLELINE);
  TextOutline(dc, T().un_keeps2, kPanelX, 400, kPanelW, 20, 9, 500,
              RGB(0x9A, 0x9A, 0x9A), DT_CENTER | DT_SINGLELINE);

  g_hasBtn[0] = g_hasBtn[1] = true;
  g_role[0] = BTN_PRIMARY;
  g_role[1] = BTN_SECONDARY;
  g_btnLabel[0] = T().un_remove;
  g_btnLabel[1] = T().cancel;
}

static void PageAbout(HDC dc) {
  Gdiplus::Graphics cover(dc);
  cover.FillRectangle(&Gdiplus::SolidBrush(Gdiplus::Color(200, 0x00, 0x00, 0x00)),
                      Gdiplus::Rect(0, 0, S(kW), S(kH)));

  RECT card = LRect(kPanelX + 14, 196, kPanelW - 28, 276);
  Gdiplus::Rect cardr(card.left, card.top, card.right - card.left, card.bottom - card.top);
  cover.FillRectangle(&Gdiplus::SolidBrush(Gdiplus::Color(242, 0x03, 0x04, 0x05)), cardr);
  cover.DrawRectangle(&Gdiplus::Pen(Gdiplus::Color(255, 0xB6, 0xB6, 0xB6), (float)S(1)),
                      card.left, card.top, card.right - card.left - 1, card.bottom - card.top - 1);

  int x = kPanelX + 44, w = kPanelW - 88;
  DrawPng(dc, IDR_WORDMARK, x, 220, 200, 58);
  TextOutline(dc, Fmt(L"%s  %s", kProduct, kVersion), x, 288, w, 20, 11, 700, C_ACCENT);
  TextOutline(dc, T().about_line1, x, 314, w, 20, 10, 500, C_LABEL);
  TextOutline(dc, T().about_line2, x, 336, w, 20, 9, 500, RGB(0xC0, 0xC0, 0xC0));
  TextOutline(dc, Fmt(L"SHA-1  %s", kCertThumb), x, 358, w, 20, 8, 500,
              RGB(0x8E, 0x8E, 0x8E));
  TextOutline(dc, T().options_note1, x, 388, w, 18, 8, 500, RGB(0x8E, 0x8E, 0x8E));
  TextOutline(dc, T().options_note2, x, 406, w, 18, 8, 500, RGB(0x8E, 0x8E, 0x8E));
  TextOutline(dc, T().presents, x, 436, w, 20, 9, 700, RGB(0xA8, 0xA8, 0xA8),
              DT_CENTER | DT_SINGLELINE);

  g_hasBtn[0] = true;
  g_role[0] = BTN_PRIMARY;
  g_btnLabel[0] = T().close;
}

static void SyncEdit() {
  // The path field is a real EDIT control so typing, selection and paste work.
  // It sits inside the white field on the install page only.
  if (!g_edit) return;
  bool show = (g.page == PAGE_WELCOME && g.mode == MODE_INSTALL && !g.about && !g.busy);
  if (!show) {
    ShowWindow(g_edit, SW_HIDE);
    return;
  }
  int y2 = kFieldY + 34;
  SetWindowPos(g_edit, HWND_TOP, S(kFieldX + 7), S(y2 + 4), S(kFieldW - kSq - 18), S(19),
               SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void Paint(HDC dc) {
  Backdrop(dc);

  for (int i = 0; i < 3; ++i) {
    g_hasBtn[i] = false;
    g_role[i] = BTN_NONE;
    g_btnLabel[i].clear();
    g_rBtn[i] = RECT{ 0, 0, 0, 0 };
  }
  g_hasChk1 = g_hasChk2 = g_hasChk3 = g_hasChk4 = false;
  g_hasBrowse = false;
  g_showAbout = !g.about && !g.busy;

  if (g.about) {
    PageAbout(dc);
  } else {
    Panel(dc);
    if (g.page == PAGE_PROGRESS) PageProgress(dc);
    else if (g.page == PAGE_DONE) PageDone(dc);
    else if (g.mode == MODE_UNINSTALL) PageUninstallWelcome(dc);
    else PageWelcome(dc);
    Marquee(dc);
  }

  // Bottom row: wide actions on the left, then the small square buttons
  // (about / language / close) at the right edge.
  int sqClose = kFieldX + kFieldW - kSq;
  int sqLang = sqClose - kSq - 6;
  int sqAbout = sqLang - kSq - 6;

  int right = (g_showAbout ? sqAbout : sqLang) - 8;
  int count = 0;
  for (int i = 0; i < 3; ++i)
    if (g_hasBtn[i]) ++count;

  if (count > 0) {
    int gap = 8;
    int bw = (count == 1) ? (right - kFieldX)
                          : (right - kFieldX - gap * (count - 1)) / count;
    int bx = kFieldX;
    for (int i = 0; i < 3; ++i) {
      if (!g_hasBtn[i]) continue;
      ButtonAt(dc, bx, kBtnY, bw, kBtnH, g_btnLabel[i], g_role[i] == BTN_PRIMARY, true,
               &g_rBtn[i]);
      bx += bw + gap;
    }
  }

  if (g_showAbout) {
    g_rAbout = LRect(sqAbout, kBtnY, kSq, kBtnH);
    ButtonAt(dc, sqAbout, kBtnY, kSq, kBtnH, L"?", false, true, &g_rAbout);
  }
  g_rLang = LRect(sqLang, kBtnY, kSq, kBtnH);
  ButtonAt(dc, sqLang, kBtnY, kSq, kBtnH, T().lang_switch, false, true, &g_rLang);
  g_rClose = LRect(sqClose, kBtnY, kSq, kBtnH);
  ButtonAt(dc, sqClose, kBtnY, kSq, kBtnH, L"X", false, true, &g_rClose);
}

// --------------------------------------------------------------------------
// install / uninstall
// --------------------------------------------------------------------------
static void Pump(int ms) {
  DWORD end = GetTickCount() + ms;
  while (GetTickCount() < end) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) return;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (g_hwnd) RedrawWindow(g_hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    Sleep(8);
  }
}

static bool WriteMemory(const std::wstring& path, const unsigned char* data, unsigned int size) {
  EnsureDir(path.substr(0, path.find_last_of(L'\\')));
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  bool ok = WriteFile(f, data, size, &written, nullptr) && written == size;
  CloseHandle(f);
  return ok;
}

static bool RetireLegacyVst3() {
  const auto path = Join(Vst3Root(), L"AURIXON.vst3");
  const auto attributes = GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
    return true;

  const DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
  std::vector<unsigned char> version(size);
  if (size == 0 || !GetFileVersionInfoW(path.c_str(), 0, size, version.data()))
    return true;
  void* value = nullptr;
  UINT length = 0;
  if (!VerQueryValueW(version.data(), L"\\", &value, &length) || length < sizeof(VS_FIXEDFILEINFO))
    return true;
  const auto* info = static_cast<const VS_FIXEDFILEINFO*>(value);
  if (info->dwSignature != 0xfeef04bd || HIWORD(info->dwProductVersionMS) >= 3)
    return true;
  struct Translation { WORD language; WORD codepage; };
  if (!VerQueryValueW(version.data(), L"\\VarFileInfo\\Translation", &value, &length) || length < sizeof(Translation))
    return true;
  const auto id = *static_cast<const Translation*>(value);
  const auto product = Fmt(L"\\StringFileInfo\\%04x%04x\\ProductName", id.language, id.codepage);
  if (!VerQueryValueW(version.data(), product.c_str(), &value, &length) || length == 0 ||
      _wcsicmp(static_cast<const wchar_t*>(value), kProduct) != 0)
    return true;

  const auto backup = path + L".legacy-" + std::to_wstring(GetTickCount64()) + L".old";
  return MoveFileW(path.c_str(), backup.c_str()) != FALSE;
}

static bool InstallFactory(std::vector<unsigned char>& blob) {
  const auto root = DataDir();
  if (root.empty()) return false;
  std::wstring executable = Join(g_dest, L"AURIXON.exe");
  std::wstring temporary;
  if (!g.optStandalone) {
    wchar_t directory[MAX_PATH]{};
    const DWORD length = GetTempPathW(ARRAYSIZE(directory), directory);
    if (length == 0 || length >= ARRAYSIZE(directory)) return false;
    temporary = Join(directory, L"AURIXON Factory " + std::to_wstring(GetCurrentProcessId()) +
                                L"-" + std::to_wstring(GetTickCount64()));
    if (!CreateDirectoryW(temporary.c_str(), nullptr)) return false;
    executable = Join(temporary, L"AURIXON.exe");
    bool extracted = false;
    for (const Entry& entry : g_payload) {
      if (entry.name != L"AURIXON.exe") continue;
      extracted = UnpackEntry(entry, blob) &&
                  WriteMemory(executable, blob.data(), static_cast<unsigned int>(blob.size()));
      break;
    }
    if (!extracted) {
      DeleteFileW(executable.c_str());
      RemoveDirectoryW(temporary.c_str());
      return false;
    }
  }

  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  std::wstring command = L"\"" + executable + L"\" --install-factory \"" + root + L"\"";
  bool ok = false;
  if (CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                     nullptr, nullptr, &startup, &process)) {
    while (WaitForSingleObject(process.hProcess, 50) == WAIT_TIMEOUT)
      Pump(8);
    DWORD status = 1;
    ok = GetExitCodeProcess(process.hProcess, &status) && status == 0;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
  }
  if (!temporary.empty()) {
    DeleteFileW(executable.c_str());
    RemoveDirectoryW(temporary.c_str());
  }
  return ok;
}

// Only these names land on disk; anything else in the payload (the BGM) is
// consumed in memory.
static bool IsInstallTarget(const wchar_t* name) {
  return !_wcsicmp(name, L"AURIXON.exe") ||
         !_wcsicmp(name, L"AURIXON.vst3\\Contents\\x86_64-win\\AURIXON.vst3") ||
         !_wcsicmp(name, L"AURIXON Uninstall.exe") ||
         !_wcsicmp(name, L"Licenses\\SFZero.txt");
}

static bool Wanted(const Entry& e) {
  if (!IsInstallTarget(e.name.c_str())) return false;
  if (!g.optStandalone && e.name == L"AURIXON.exe") return false;
  return true;
}

static bool FinishInstall(bool ok, const wchar_t* status) {
  g.progress = 1.0f;
  g.install_ok = ok;
  g.status = status;
  Pump(240);
  g.busy = false;
  g.page = PAGE_DONE;
  SyncEdit();
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
  return ok;
}

static bool DoInstall() {
#ifdef AURIXON_UNINSTALLER
  return false;
#else
  g.page = PAGE_PROGRESS;
  g.busy = true;
  g.progress = 0.02f;
  g.status = T().st_prepare;
  SyncEdit();
  Pump(120);

  EnsureDir(g_dest);
  const auto user_data = UserDataFolders(DocumentsDir(), RoamingDir(), LocalDir());
  if (!g.upgrade && !CanResetUserData(g_dest, user_data))
    return FinishInstall(false, T().reset_failed);
  KillByName(L"AURIXON.exe");

  bool ok = true;
  int total = 0;
  for (const Entry& e : g_payload) if (Wanted(e)) ++total;
  int done = 0;
  std::vector<unsigned char> blob;
  for (const Entry& e : g_payload) {
    if (!Wanted(e)) continue;
    g.status = T().st_copy + e.name;
    g.progress = 0.02f + 0.66f * (float)done / (float)(total ? total : 1);
    Pump(8);
    std::wstring dest = Join(g_dest, e.name);
    if (!UnpackEntry(e, blob)) {
      ok = false;
      ++done;
      continue;
    }
    const unsigned int size = (unsigned int)blob.size();
    if (!WriteMemory(dest, blob.data(), size)) {
      KillByName(L"AURIXON.exe");
      Sleep(250);
      if (!WriteMemory(dest, blob.data(), size)) ok = false;
    }
    ++done;
  }

  g.progress = 0.72f;
  g.status = T().st_uninstaller;
  Pump(60);

  g.progress = 0.78f;
  g.status = T().st_presets;
  Pump(50);
  if (!ok) return FinishInstall(false, T().st_partial);
  if (!RetireLegacyVst3()) return FinishInstall(false, T().legacy_vst3_in_use);
  if (!g.upgrade && (!CanResetUserData(g_dest, user_data) || !ResetUserData(user_data)))
    return FinishInstall(false, T().reset_failed);
  g.factory_installed = InstallFactory(blob);
  EnsureDir(Join(DataDir(), L"User\\Soundfonts"));

  g.progress = 0.84f;
  g.status = T().st_shortcuts;
  Pump(50);
  std::wstring desktopLnk = Join(DesktopDir(), L"AURIXON.lnk");
  std::wstring menuDir = StartMenuDir();
  std::wstring menuLnk = Join(menuDir, L"AURIXON.lnk");
  std::wstring menuUn = Join(menuDir, L"AURIXON Uninstall.lnk");
  bool shortcuts = g.optStandalone;
  if (shortcuts && g.optDesktop) MakeShortcut(desktopLnk, ExeAt(g_dest), L"AURIXON", ExeAt(g_dest));
  else DeleteFileW(desktopLnk.c_str());
  if (shortcuts && g.optStartMenu) {
    MakeShortcut(menuLnk, ExeAt(g_dest), L"AURIXON", ExeAt(g_dest));
    MakeShortcut(menuUn, UninstAt(g_dest), L"AURIXON Uninstall", UninstAt(g_dest));
  } else {
    DeleteFileW(menuLnk.c_str());
    DeleteFileW(menuUn.c_str());
    RemoveDirectoryW(menuDir.c_str());
  }

  g.progress = 0.92f;
  g.status = T().st_registry;
  Pump(50);
  RegisterInstall(g.optStandalone);

  g.progress = 0.96f;
  g.status = T().st_trust;
  Pump(50);
  TrustCertificate();

  return FinishInstall(true, g.factory_installed ? T().st_done :
      (g_lang == LANG_JA ? L"Factory素材はAURIXONからインストールできます。" :
                           L"Open AURIXON to finish installing the Factory library."));
#endif
}

static void DoUninstall() {
  g.page = PAGE_PROGRESS;
  g.busy = true;
  g.progress = 0.05f;
  g.status = T().st_quit_app;
  SyncEdit();
  Pump(140);

  KillByName(L"AURIXON.exe");
  Sleep(250);

  g.progress = 0.25f;
  g.status = T().st_del_shortcuts;
  Pump(90);
  DeleteFileW(Join(DesktopDir(), L"AURIXON.lnk").c_str());
  DeleteTree(StartMenuDir());

  g.progress = 0.45f;
  g.status = T().st_del_files;
  Pump(90);

  wchar_t self[MAX_PATH];
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  std::wstring file = self;
  std::wstring dir = g_dest;

  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(Join(dir, L"*").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
      std::wstring child = Join(dir, fd.cFileName);
      if (!_wcsicmp(child.c_str(), file.c_str())) continue;
      SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) DeleteTree(child);
      else DeleteFileW(child.c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
  }

  g.progress = 0.8f;
  g.status = T().st_del_registry;
  Pump(90);
  UnregisterInstall();
  UntrustCertificate();

  // A running image cannot be deleted, but it can be renamed. Move it out of
  // the install folder so the folder itself goes now, and let the boot-time
  // delete remove the renamed file.
  wchar_t tmpdir[MAX_PATH];
  GetTempPathW(MAX_PATH, tmpdir);
  std::wstring parked = Join(tmpdir, L"aurixon_uninstall_old.exe");
  bool parked_ok = MoveFileExW(file.c_str(), parked.c_str(),
                               MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != FALSE;
  RemoveDirectoryW(dir.c_str());

  if (DirEmpty(DataDir())) RemoveDirectoryW(DataDir().c_str());

  g.progress = 0.96f;
  g.status = T().st_cleanup;
  Pump(90);
  MoveFileExW(parked_ok ? parked.c_str() : file.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);

  g.progress = 1.0f;
  g.status = T().st_done;
  Pump(260);
  g.busy = false;
  g.page = PAGE_DONE;
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

// --------------------------------------------------------------------------
// window
// --------------------------------------------------------------------------
static std::wstring EditText() {
  if (!g_edit) return g_dest;
  int n = GetWindowTextLengthW(g_edit);
  std::wstring s((size_t)n + 1, L'\0');
  GetWindowTextW(g_edit, &s[0], n + 1);
  s.resize((size_t)n);
  while (!s.empty() && (s.back() == L' ' || s.back() == L'\\')) s.pop_back();
  return s.empty() ? DefaultDir() : s;
}

static void BrowseForFolder() {
  BROWSEINFOW bi{};
  bi.hwndOwner = g_hwnd;
  bi.lpszTitle = T().browse_title;
  bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_USENEWUI;
  PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&bi);
  if (!id) return;
  wchar_t path[MAX_PATH];
  if (SHGetPathFromIDListW(id, path)) SetWindowTextW(g_edit, path);
  CoTaskMemFree(id);
}

static void OnPrimary() {
  if (g.page == PAGE_DONE) {
    if (g.mode == MODE_INSTALL && g.install_ok && g.optStandalone && g.runAfter)
      ShellExecuteW(nullptr, L"open", ExeAt(g_dest).c_str(), nullptr, g_dest.c_str(),
                    SW_SHOWNORMAL);
    DestroyWindow(g_hwnd);
  } else if (g.page == PAGE_WELCOME) {
    if (g.mode == MODE_UNINSTALL) {
      DoUninstall();
    } else {
      g_dest = EditText();
      DoInstall();
    }
  }
}

static void OnClick(POINT p) {
  if (g.busy) {
    if (InRect(g_rClose, p)) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    return;
  }

  if (InRect(g_rClose, p)) { PostMessageW(g_hwnd, WM_CLOSE, 0, 0); return; }

  if (InRect(g_rLang, p)) {
    g_lang = (g_lang == LANG_JA) ? LANG_EN : LANG_JA;
    ResetFonts();
    SetWindowTextW(g_hwnd, g_lang == LANG_JA ? kWindowTitleJA : kWindowTitleEN);
    if (g_edit) SendMessageW(g_edit, WM_SETFONT, (WPARAM)Font(10, 500), TRUE);
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    return;
  }

  if (g.about && InRect(g_rAbout, p)) {
    g.about = false;
    SyncEdit();
    InvalidateRect(g_hwnd, nullptr, FALSE);
    return;
  }

  if (g_showAbout && InRect(g_rAbout, p)) {
    g.about = true;
    SyncEdit();
    InvalidateRect(g_hwnd, nullptr, FALSE);
    return;
  }

  for (int i = 0; i < 3; ++i) {
    if (!g_hasBtn[i] || !InRect(g_rBtn[i], p)) continue;

    if (g_role[i] == BTN_PRIMARY) {
      OnPrimary();
    } else if (g_role[i] == BTN_SECONDARY) {
      if (g.about) {
        g.about = false;
        SyncEdit();
        InvalidateRect(g_hwnd, nullptr, FALSE);
      } else {
        DestroyWindow(g_hwnd);
      }
    }
    return;
  }

  if (g.about)
    return;

  if (g_hasBrowse && InRect(g_rBrowse, p)) { BrowseForFolder(); return; }

  if (g_hasChk1 && InRect(g_rChk1, p)) {
    g.optStandalone = !g.optStandalone;
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    return;
  }
  if (g.optStandalone) {
    if (g_hasChk2 && InRect(g_rChk2, p)) {
      g.optDesktop = !g.optDesktop;
      if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
      return;
    }
    if (g_hasChk3 && InRect(g_rChk3, p)) {
      g.optStartMenu = !g.optStartMenu;
      if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
      return;
    }
    if (g_hasChk4 && InRect(g_rChk4, p)) {
      g.runAfter = !g.runAfter;
      if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
      return;
    }
  }
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
  case WM_ERASEBKGND:
    return 1;
  case WM_CTLCOLOREDIT: {
    HDC dc = (HDC)w;
    SetTextColor(dc, C_INK);
    SetBkColor(dc, C_FIELD);
    return (LRESULT)g_field_brush;
  }
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HBITMAP old = (HBITMAP)SelectObject(mem, bmp);
    Paint(mem);
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(h, &ps);
    return 0;
  }
  case WM_PRINTCLIENT:
    Paint((HDC)w);
    return 0;
  case WM_LBUTTONUP: {
    POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    OnClick(p);
    SetFocus(h);
    return 0;
  }
  case WM_SETCURSOR: {
    POINT p;
    GetCursorPos(&p);
    ScreenToClient(h, &p);
    bool hand = InRect(g_rClose, p) || InRect(g_rLang, p) ||
                (g_showAbout && InRect(g_rAbout, p)) ||
                (g_hasBrowse && InRect(g_rBrowse, p)) ||
                (g_hasChk1 && InRect(g_rChk1, p)) ||
                (g.optStandalone && g_hasChk2 && InRect(g_rChk2, p)) ||
                (g.optStandalone && g_hasChk3 && InRect(g_rChk3, p)) ||
                (g.optStandalone && g_hasChk4 && InRect(g_rChk4, p));
    for (int i = 0; i < 3 && !hand; ++i)
      hand = g_hasBtn[i] && InRect(g_rBtn[i], p);
    SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
    return TRUE;
  }
  case WM_NCHITTEST: {
    LRESULT r = DefWindowProcW(h, m, w, l);
    if (r == HTCLIENT) {
      POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
      ScreenToClient(h, &p);
      // The artwork above the panel acts as a drag handle.
      if (p.y < S(kPanelY) - 2 && !g.about) return HTCAPTION;
    }
    return r;
  }
  case WM_KEYDOWN:
    if (w == VK_ESCAPE && !g.busy) {
      if (g.about) {
        g.about = false;
        SyncEdit();
        InvalidateRect(h, nullptr, FALSE);
      } else {
        PostMessageW(h, WM_CLOSE, 0, 0);
      }
      return 0;
    }
    if (w == VK_RETURN && !g.busy && GetFocus() != g_edit) {
      for (int i = 0; i < 3; ++i) {
        if (g_hasBtn[i] && g_role[i] == BTN_PRIMARY) {
          OnPrimary();
          break;
        }
      }
      return 0;
    }
    return 0;
  case WM_CLOSE:
    if (g.busy) return 0;
    DestroyWindow(h);
    return 0;
  case WM_DESTROY:
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

// --------------------------------------------------------------------------
// splash
// --------------------------------------------------------------------------
static void PumpMs(int ms) {
  DWORD end = GetTickCount() + ms;
  while (GetTickCount() < end) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    Sleep(6);
  }
}

static std::vector<unsigned char> g_bgm;

// The BGM rides in the payload as a deflated 16-bit PCM WAV. It is inflated
// once and the buffer lives for the rest of the process, which is what
// PlaySound's SND_MEMORY contract requires.
static void StartBgm() {
  const Entry* bgm = nullptr;
  for (const Entry& e : g_payload)
    if (e.name == L"bgm.wav") { bgm = &e; break; }
  if (!bgm) return;
  if (!UnpackEntry(*bgm, g_bgm) || g_bgm.size() < 64) return;

  BOOL played = PlaySoundW((LPCWSTR)g_bgm.data(), nullptr,
                           SND_MEMORY | SND_LOOP | SND_ASYNC | SND_NODEFAULT);
  (void)played;
#ifdef AURIXON_DEVROOT
  {
    wchar_t path[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, path)) {
      wcscat_s(path, L"aurixon_bgm.log");
      FILE* f = nullptr;
      if (_wfopen_s(&f, path, L"a, ccs=UTF-8") == 0 && f) {
        fwprintf(f, L"bgm bytes=%lu played=%d\n", (unsigned long)g_bgm.size(), (int)played);
        fclose(f);
      }
    }
  }
#endif
}

static void StopBgm() {
  if (g_bgm.empty()) return;
  PlaySoundW(nullptr, nullptr, 0);
  g_bgm.clear();
  g_bgm.shrink_to_fit();
}

static void ShowSplash(int width, int height) {
  Gdiplus::Image* img = LoadPng(IDB_SPLASH);
  if (!img) return;

  HWND w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                           L"AURIXONSplash", L"", WS_POPUP, 0, 0, width, height,
                           nullptr, nullptr, g_inst, nullptr);
  if (!w) return;

  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = width;
  bi.bmiHeader.biHeight = -height;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HBITMAP oldb = (HBITMAP)SelectObject(mem, dib);
  {
    Gdiplus::Graphics g(mem);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.DrawImage(img, 0, 0, width, height);
  }

  RECT work;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  int x = work.left + ((work.right - work.left) - width) / 2;
  int y = work.top + ((work.bottom - work.top) - height) / 2;

  auto present = [&](BYTE alpha) {
    POINT src{ 0, 0 }, dst{ x, y };
    SIZE sz{ width, height };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA };
    UpdateLayeredWindow(w, screen, &dst, &sz, mem, &src, 0, &bf, ULW_ALPHA);
  };

  ShowWindow(w, SW_SHOWNOACTIVATE);
  for (int a = 0; a <= 255; a += 15) { present((BYTE)(a > 255 ? 255 : a)); PumpMs(10); }
  present(255);
  PumpMs(1150);
  for (int a = 255; a >= 0; a -= 15) { present((BYTE)(a < 0 ? 0 : a)); PumpMs(9); }

  SelectObject(mem, oldb);
  DeleteObject(dib);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
  DestroyWindow(w);
}

// --------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
  g_inst = inst;
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  HDC dc = GetDC(nullptr);
  g_scale = (float)GetDeviceCaps(dc, LOGPIXELSX) / 96.0f;
  ReleaseDC(nullptr, dc);
  if (g_scale < 1.0f) g_scale = 1.0f;

  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  Gdiplus::GdiplusStartupInput gi;
  Gdiplus::GdiplusStartup(&g_gdiplus, &gi, nullptr);
  INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES };
  InitCommonControlsEx(&icc);
  g_field_brush = CreateSolidBrush(C_FIELD);

  bool uninstall = false, silent = false, upgrade = false;
  for (int i = 1; i < __argc; ++i) {
    if (!_wcsicmp(__wargv[i], L"/upgrade")) upgrade = true;
    if (!_wcsicmp(__wargv[i], L"/uninstall") || !_wcsicmp(__wargv[i], L"/u")) uninstall = true;
    if (!_wcsicmp(__wargv[i], L"/S") || !_wcsicmp(__wargv[i], L"/silent") ||
        !_wcsicmp(__wargv[i], L"/quiet")) silent = true;
  }
#ifdef AURIXON_UNINSTALLER
  uninstall = true;
#endif

  g_lang = (PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_JAPANESE) ? LANG_JA : LANG_EN;
  g.mode = uninstall ? MODE_UNINSTALL : MODE_INSTALL;
  g.upgrade = !uninstall && upgrade;
  g_dest = DefaultDir();

  if (!uninstall) {
    if (!LoadPayload()) {
      MessageBoxW(nullptr, kStrings[g_lang].broken, L"AURIXON", MB_ICONERROR);
      return 1;
    }
  } else {
    // The uninstaller works on the folder it was started from.
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring s = self;
    g_dest = s.substr(0, s.find_last_of(L'\\'));
  }

  WNDCLASSEXW sc{};
  sc.cbSize = sizeof(sc);
  sc.lpfnWndProc = DefWindowProcW;
  sc.hInstance = inst;
  sc.lpszClassName = L"AURIXONSplash";
  RegisterClassExW(&sc);

  if (silent) {
    
    const bool ok = uninstall ? (DoUninstall(), true) : DoInstall();
    Gdiplus::GdiplusShutdown(g_gdiplus);
    CoUninitialize();
    return ok ? 0 : 1;
  }

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
  wc.hIconSm = wc.hIcon;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = L"AURIXONSetup";
  wc.style = CS_DROPSHADOW;
  RegisterClassExW(&wc);

  if (!uninstall && MessageBoxW(nullptr, T().bgm_prompt, kProduct,
                                MB_YESNO | MB_DEFBUTTON2 | MB_SETFOREGROUND) == IDYES) {
    StartBgm();
  }
  ShowSplash(S(640), S(300));

  RECT work;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  int w = S(kW), h = S(kH);
  int x = work.left + ((work.right - work.left) - w) / 2;
  int y = work.top + ((work.bottom - work.top) - h) / 2;

  g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"AURIXONSetup",
                           g_lang == LANG_JA ? kWindowTitleJA : kWindowTitleEN,
                           WS_POPUP, x, y, w, h, nullptr, nullptr, inst, nullptr);
  if (!g_hwnd) return 1;

  g_edit = CreateWindowExW(0, L"EDIT", g_dest.c_str(),
                           WS_CHILD | ES_AUTOHSCROLL | ES_LEFT,
                           0, 0, 10, 10, g_hwnd, nullptr, inst, nullptr);
  if (g_edit) {
    SendMessageW(g_edit, WM_SETFONT, (WPARAM)Font(10, 500), TRUE);
    SendMessageW(g_edit, EM_SETLIMITTEXT, MAX_PATH - 1, 0);
    ShowWindow(g_edit, SW_HIDE);
  }

  ShowWindow(g_hwnd, SW_SHOW);
  UpdateWindow(g_hwnd);
  SyncEdit();
  // A freshly started process is not allowed to steal the foreground, so lift
  // the window above the current foreground app explicitly.
  SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
  SetWindowPos(g_hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
  SetForegroundWindow(g_hwnd);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  StopBgm();
  Gdiplus::GdiplusShutdown(g_gdiplus);
  CoUninitialize();
  return 0;
}



