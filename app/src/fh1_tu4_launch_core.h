// FH1-nx: how fh1nx.nro starts the Title Update 4 program it carries (docs/single-nro-tu4.md): the setting, the checks
// of the update's files, the unpacking, the copy of the saves and the count of failed starts.
// Plain C stdio and POSIX, no SDK and no exceptions: fh1_tu4_launcher.cpp runs it before the C++ constructors, and
// tools/tests/tu4_launch_test.cpp on the PC.
#pragma once

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <zstd.h>

#ifdef __SWITCH__
#include <switch.h>  // not switch/crypto/sha256.h alone: only switch.h declares libnx as extern "C"
#else
#include "thirdparty/crypto/sha256.h"
#endif

#include "fh1_dlc_core.h"

namespace fh1nx::tu4 {

// THE DEFAULT OF fh1_title_update, the only place it is set: "auto" starts Title Update 4 when its files are complete,
// "off" is always the base game. A public release ships "off" until Title Update 4 has passed a drive on a real
// console (docs/installer.md, "A new release").
inline constexpr char kTitleUpdateDefault[] = "auto";

inline constexpr char kUpdateFolder[] = "title-update-v4";
inline constexpr char kProgramFolder[] = "tu4";              // in the NRO's folder: the unpacked program
inline constexpr char kProgramPrefix[] = "fh1nx-tu4-";
inline constexpr char kStartsFile[] = "failed-starts.txt";   // in kProgramFolder
inline constexpr char kBaseSaves[] = "fh1nx";                // the SDK's user_data_root, in the NRO's folder
inline constexpr char kTu4Saves[] = "fh1nx-tu4";
inline constexpr int kMaxFailedStarts = 2;
inline constexpr size_t kChunk = 1024 * 1024;

enum class Mode { kOff, kAuto, kOn };

inline Mode ParseMode(std::string_view text) {
  std::string v;
  for (unsigned char c : text) v.push_back(static_cast<char>(std::tolower(c)));
  if (v == "off" || v == "false" || v == "0") return Mode::kOff;
  if (v == "on" || v == "true" || v == "1") return Mode::kOn;
  if (v == "auto" || v == kTitleUpdateDefault) return Mode::kAuto;
  return ParseMode(kTitleUpdateDefault);  // not set, or a value nobody knows
}

// The value of `key = ...` in a TOML file, unquoted; "" if there is none. The SDK reads the file much later.
inline std::string TomlValue(const std::string& path, std::string_view key) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return {};
  std::string text;
  char buf[4096];
  for (size_t n; (n = std::fread(buf, 1, sizeof(buf), f)) > 0;) text.append(buf, n);
  std::fclose(f);
  for (size_t pos = 0; pos < text.size();) {
    const size_t end = std::min(text.find('\n', pos), text.size());
    const std::string line = dlc::TrimAscii(std::string_view(text).substr(pos, end - pos));
    pos = end + 1;
    if (line.compare(0, key.size(), key) != 0) continue;
    std::string value = dlc::TrimAscii(std::string_view(line).substr(key.size()));
    if (value.empty() || value[0] != '=') continue;  // another, longer key
    value = dlc::TrimAscii(std::string_view(value).substr(1));
    if (!value.empty() && (value[0] == '"' || value[0] == '\'')) {
      const size_t close = value.find(value[0], 1);
      return close == std::string::npos ? std::string() : value.substr(1, close - 1);
    }
    return dlc::TrimAscii(std::string_view(value).substr(0, value.find('#')));
  }
  return {};
}

struct Sha256 {
#ifdef __SWITCH__
  Sha256() { sha256ContextCreate(&context); }
  void Add(const void* data, size_t size) { sha256ContextUpdate(&context, data, size); }
  std::string Hex() {
    uint8_t digest[32];
    sha256ContextGetHash(&context, digest);
    return dlc::BytesToUpperHex(digest, sizeof(digest));
  }
  Sha256Context context;
#else
  void Add(const void* data, size_t size) { hasher.add(data, size); }
  std::string Hex() { return dlc::ToUpperAscii(hasher.getHash()); }
  sha256::SHA256 hasher;
#endif
};

// A buffer without the exceptions of operator new.
struct Buffer {
  explicit Buffer(size_t n) : data(static_cast<uint8_t*>(std::malloc(n))) {}
  ~Buffer() { std::free(data); }
  Buffer(const Buffer&) = delete;
  uint8_t* data;
};

inline int64_t FileSize(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) ? int64_t(st.st_size) : -1;
}

inline bool IsFolder(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

inline std::string FileSha256(const std::string& path) {
  FILE* f = std::fopen(path.c_str(), "rb");
  Buffer buf(kChunk);
  if (!f || !buf.data) {
    if (f) std::fclose(f);
    return {};
  }
  Sha256 sha;
  for (size_t n; (n = std::fread(buf.data, 1, kChunk, f)) > 0;) sha.Add(buf.data, n);
  const bool ok = !std::ferror(f);
  std::fclose(f);
  return ok ? sha.Hex() : std::string();
}

// The update's four files: their sizes, and the hashes of the three patches (4.6 MB). media.zip is not hashed: reading
// its 11 MB at every start is slower, and a bad one is not a program that crashes.
inline bool CheckUpdateFiles(const std::string& folder, std::string& why) {
  for (const auto& spec : dlc::kTu4Files) {
    const int64_t size = FileSize(folder + "/" + spec.guest_path);
    if (size != int64_t(spec.size_bytes)) {
      why = std::string(spec.guest_path) + (size < 0 ? " is missing" : " has " + std::to_string(size) + " bytes, not " +
                                                                           std::to_string(spec.size_bytes));
      return false;
    }
  }
  for (const auto& spec : dlc::kTu4Files) {
    if (std::strcmp(spec.guest_path, "media.zip") != 0 &&
        FileSha256(folder + "/" + spec.guest_path) != spec.sha256) {
      why = std::string(spec.guest_path) + " is damaged (SHA-256)";
      return false;
    }
  }
  return true;
}

// The packed program, made by tools/switch/build_single_nro.sh: fh1nx.nro.zst and manifest.txt ("<bytes> <SHA-256>").
struct Payload {
  uint64_t size = 0;
  std::string sha256;
  std::string FileName() const { return kProgramPrefix + sha256.substr(0, 16) + ".bin"; }  // not .nro: hbmenu lists those
};

inline bool ReadManifest(const std::string& folder, Payload& payload) {
  FILE* f = std::fopen((folder + "/manifest.txt").c_str(), "rb");
  if (!f) return false;
  unsigned long long size = 0;
  char sha[65] = {};
  const bool ok = std::fscanf(f, "%llu %64[0-9A-Fa-f]", &size, sha) == 2 && size > 0 && std::strlen(sha) == 64;
  std::fclose(f);
  payload.size = size;
  payload.sha256 = dlc::ToUpperAscii(sha);
  return ok;
}

// Unpacks `packed` into `path`: written beside it, checked, then renamed, so that `path` is complete or absent.
inline bool Unpack(const std::string& packed, const std::string& path, const Payload& payload, std::string& why) {
  const std::string part = path + ".part";
  FILE* in = std::fopen(packed.c_str(), "rb");
  FILE* out = in ? std::fopen(part.c_str(), "wb") : nullptr;
  Buffer in_buf(kChunk), out_buf(kChunk);
  ZSTD_DStream* zstd = ZSTD_createDStream();
  why.clear();
  if (!in) why = "the packed program is missing";
  else if (!out) why = "cannot write to the SD card";
  else if (!in_buf.data || !out_buf.data || !zstd) why = "not enough memory";
  Sha256 sha;
  uint64_t total = 0;
  ZSTD_inBuffer src{in_buf.data, 0, 0};
  bool full = false;  // the last call filled the output: more may come without new input
  while (why.empty()) {
    if (src.pos == src.size && !full) {
      src.size = std::fread(in_buf.data, 1, kChunk, in);
      src.pos = 0;
      if (src.size == 0) {
        why = "the packed program is cut short";
        break;
      }
    }
    ZSTD_outBuffer dst{out_buf.data, kChunk, 0};
    const size_t left = ZSTD_decompressStream(zstd, &dst, &src);
    if (ZSTD_isError(left)) {
      why = std::string("the packed program is damaged: ") + ZSTD_getErrorName(left);
      break;
    }
    full = dst.pos == dst.size;
    total += dst.pos;
    if (total > payload.size) {
      why = "the packed program is not the manifest's";
      break;
    }
    sha.Add(out_buf.data, dst.pos);
    if (dst.pos && std::fwrite(out_buf.data, 1, dst.pos, out) != dst.pos) {
      why = "writing to the SD card failed";
      break;
    }
    if (left == 0) break;
  }
  ZSTD_freeDStream(zstd);
  if (in) std::fclose(in);
  if (out && std::fclose(out) != 0 && why.empty()) why = "writing to the SD card failed";
  if (why.empty() && (total != payload.size || sha.Hex() != payload.sha256)) {
    why = "the unpacked program is damaged (SHA-256)";
  }
  if (why.empty() && std::rename(part.c_str(), path.c_str()) != 0) why = "cannot rename the unpacked program";
  if (!why.empty() && out) std::remove(part.c_str());
  return why.empty();
}

// `folder` (<NRO folder>/tu4) holds the payload's program: found there (with its hash checked if `rehash`) or unpacked.
inline bool EnsureProgram(const std::string& packed_folder, const std::string& folder, const Payload& payload,
                          bool rehash, std::string& path, std::string& why) {
  path = folder + "/" + payload.FileName();
  if (FileSize(path) == int64_t(payload.size) && (!rehash || FileSha256(path) == payload.sha256)) return true;
  mkdir(folder.c_str(), 0777);
  // Another release's program, or what an interrupted unpacking left: 100 MB each.
  if (DIR* dir = opendir(folder.c_str())) {
    std::string old;  // one a pass: a folder is not read on after a file in it is removed
    do {
      old.clear();
      rewinddir(dir);
      while (dirent* e = readdir(dir)) {
        if (std::strncmp(e->d_name, kProgramPrefix, sizeof(kProgramPrefix) - 1) == 0) old = folder + "/" + e->d_name;
      }
    } while (!old.empty() && std::remove(old.c_str()) == 0);
    closedir(dir);
  }
  struct statvfs fs;
  const uint64_t needed = payload.size + 16 * kChunk;
  if (statvfs(folder.c_str(), &fs) == 0 && uint64_t(fs.f_bavail) * fs.f_frsize < needed) {
    why = "the SD card needs " + std::to_string(needed / kChunk) + " MB free";
    return false;
  }
  return Unpack(packed_folder + "/fh1nx.nro.zst", path, payload, why);
}

inline bool RemoveTree(const std::string& path) {
  if (!IsFolder(path)) return std::remove(path.c_str()) == 0;
  DIR* dir = opendir(path.c_str());
  if (!dir) return false;
  bool ok = true;
  for (bool found = true; ok && found;) {
    found = false;
    rewinddir(dir);
    while (dirent* e = readdir(dir)) {
      if (std::strcmp(e->d_name, ".") == 0 || std::strcmp(e->d_name, "..") == 0) continue;
      found = true;
      ok = RemoveTree(path + "/" + e->d_name);
      break;
    }
  }
  closedir(dir);
  return rmdir(path.c_str()) == 0 && ok;
}

inline bool CopyFile(const std::string& from, const std::string& to) {
  FILE* in = std::fopen(from.c_str(), "rb");
  FILE* out = in ? std::fopen(to.c_str(), "wb") : nullptr;
  Buffer buf(kChunk);
  bool ok = in && out && buf.data;
  for (size_t n; ok && (n = std::fread(buf.data, 1, kChunk, in)) > 0;) {
    ok = std::fwrite(buf.data, 1, n, out) == n;
  }
  if (in) {
    ok = !std::ferror(in) && ok;
    std::fclose(in);
  }
  if (out) ok = std::fclose(out) == 0 && ok;
  return ok;
}

// `relative`: of `from` in the saves' folder. The guest's cache: partition and installed DLC are not copied.
inline bool CopyTree(const std::string& from, const std::string& to, const std::string& relative = {}) {
  if (mkdir(to.c_str(), 0777) != 0) return false;
  DIR* dir = opendir(from.c_str());
  if (!dir) return false;
  bool ok = true;
  while (dirent* e = ok ? readdir(dir) : nullptr) {
    if (std::strcmp(e->d_name, ".") == 0 || std::strcmp(e->d_name, "..") == 0) continue;
    const std::string rel = relative + "/" + e->d_name;
    if (rel == "/cache" || rel == "/0000000000000000/4D5309C9/00000002" ||
        rel == "/0000000000000000/4D5309C9/Disabled" ||
        rel == "/0000000000000000/4D5309C9/Headers/00000002") {
      continue;
    }
    const std::string source = from + "/" + e->d_name, target = to + "/" + e->d_name;
    ok = IsFolder(source) ? CopyTree(source, target, rel) : CopyFile(source, target);
  }
  closedir(dir);
  return ok;
}

// The saves in `from` copied to `to`, once: an existing `to` is never touched, and `from` is only read.
inline bool CopySavesOnce(const std::string& from, const std::string& to) {
  const std::string partial = to + ".partial";
  struct stat st;
  if (stat(to.c_str(), &st) == 0) return true;
  if (stat(partial.c_str(), &st) == 0 && !RemoveTree(partial)) return false;
  if (!IsFolder(from)) return true;
  if (CopyTree(from, partial) && std::rename(partial.c_str(), to.c_str()) == 0) return true;
  RemoveTree(partial);
  return false;
}

// Title Update 4 rewrites a save so that the base game no longer reads it: it plays its own copy.
inline bool CopyBaseSaves(const std::string& folder) {
  return CopySavesOnce(folder + "/" + kBaseSaves, folder + "/" + kTu4Saves);
}

// The folder the game plays in with cheats on: a copy of the player's `saves` beside them. "" if the copy failed.
inline std::string CheatSaves(const std::string& saves) {
  const std::string modded = saves + "-modded";
  return CopySavesOnce(saves, modded) ? modded : std::string();
}

// Starts of the program with this hash that never got to a running game (ClearFailedStarts).
inline int ReadFailedStarts(const std::string& folder, const Payload& payload) {
  FILE* f = std::fopen((folder + "/" + kStartsFile).c_str(), "rb");
  if (!f) return 0;
  char sha[65] = {};
  int count = 0;
  const bool ok = std::fscanf(f, "%64s %d", sha, &count) == 2 && payload.sha256 == sha;
  std::fclose(f);
  return ok ? count : 0;
}

inline bool WriteFailedStarts(const std::string& folder, const Payload& payload, int count) {
  FILE* f = std::fopen((folder + "/" + kStartsFile).c_str(), "wb");
  if (!f) return false;
  const bool ok = std::fprintf(f, "%s %d\n", payload.sha256.c_str(), count) > 0;
  return std::fclose(f) == 0 && ok;
}

inline void ClearFailedStarts(const std::string& nro_folder) {
  std::remove((nro_folder + "/" + kProgramFolder + "/" + kStartsFile).c_str());
}

struct Request {
  std::string nro_folder;                  // no '/' at the end
  std::string payload_folder;              // "romfs:/tu4"
  bool can_chain = false;                  // the loader takes a next program
  bool (*open_payload)() = nullptr;        // mounts the RomFS; only called when everything before it is in order
};

// The Title Update 4 program to start, or "" for the base game; `note` says why (a line for the log).
inline std::string Choose(const Request& request, std::string& note) {
  const std::string& folder = request.nro_folder;
  const std::string toml = folder + "/fh1nx.toml";
  const Mode mode = ParseMode(TomlValue(toml, "fh1_title_update"));
  const std::string programs = folder + "/" + kProgramFolder;
  if (mode == Mode::kOff) {
    ClearFailedStarts(folder);  // back to "auto" tries again
    note = "base game: fh1_title_update is off";
    return {};
  }
  std::string update = TomlValue(toml, "fh1_update_root");
  if (update.empty()) update = folder + "/" + kUpdateFolder;
  if (!IsFolder(update)) {
    note = "base game: no " + update;
    return {};
  }
  std::string why;
  Payload payload;
  if (!CheckUpdateFiles(update, why)) {
    note = "base game: Title Update 4 is incomplete: " + why;
    return {};
  }
  if (!request.can_chain) {
    note = "base game: this homebrew loader cannot start a second program";
    return {};
  }
  if ((request.open_payload && !request.open_payload()) || !ReadManifest(request.payload_folder, payload)) {
    note = "base game: this fh1nx.nro was built without the Title Update 4 program";
    return {};
  }
  const int failed = ReadFailedStarts(programs, payload);
  if (failed >= kMaxFailedStarts) {
    if (mode == Mode::kOn) ClearFailedStarts(folder);
    note = "base game: Title Update 4 did not get to a running game " + std::to_string(failed) + " times in a row (" +
           (mode == Mode::kOn ? "the next start tries it again)" : "fh1_title_update = \"on\" tries it again)");
    return {};
  }
  std::string program;
  if (!EnsureProgram(request.payload_folder, programs, payload, failed > 0, program, why)) {
    note = "base game: unpacking Title Update 4 failed: " + why;
    return {};
  }
  if (!CopyBaseSaves(folder)) {
    note = "base game: the saves could not be copied for Title Update 4 (SD card full?)";
    return {};
  }
  if (!WriteFailedStarts(programs, payload, failed + 1)) {
    note = "base game: cannot write to " + programs;
    return {};
  }
  note = "Title Update 4: " + program;
  return program;
}

// The command line for the next program: this program's own, so that the settings, logs and saves stay in its folder.
// "" if it cannot be passed on (libnx splits at spaces and knows no escape for a quote).
inline std::string JoinArguments(int argc, char* const* argv, size_t max_size) {
  std::string line;
  for (int i = 0; i < argc; ++i) {
    if (std::strchr(argv[i], '"')) return {};
    line += (i ? " \"" : "\"") + std::string(argv[i]) + "\"";
  }
  return line.size() < max_size ? line : std::string();
}

}  // namespace fh1nx::tu4
