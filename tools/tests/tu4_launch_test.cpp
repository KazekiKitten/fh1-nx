// FH1-nx host test: how fh1nx.nro chooses, unpacks and starts Title Update 4 (app/src/fh1_tu4_launch_core.h), on a
// made-up SD card. No game files: the update's own files are checked by size and hash, so a complete set is only faked
// where the check itself is not under test (FakeUpdate).

#include <sys/resource.h>

#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

#include "../../app/src/fh1_tu4_launch_core.h"

namespace fs = std::filesystem;
using namespace fh1nx::tu4;

static int g_failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      std::cerr << "FAIL " << __LINE__ << ": " << #cond << "\n"; \
      ++g_failures; \
    } \
  } while (0)

static void Write(const fs::path& path, const std::string& text) {
  fs::create_directories(path.parent_path());
  std::ofstream(path, std::ios::binary) << text;
}

static std::string Read(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

static std::string Sha(const std::string& text) {
  Sha256 sha;
  sha.Add(text.data(), text.size());
  return sha.Hex();
}

static std::string Program(size_t size, uint32_t seed) {
  std::string s(size, '\0');
  for (size_t i = 0; i < size; ++i) {
    seed = seed * 1664525 + 1013904223;
    s[i] = char((i / 64) % 3 ? seed >> 24 : i >> 8);  // compresses a little
  }
  return s;
}

static Payload Pack(const fs::path& folder, const std::string& program) {
  std::string packed(ZSTD_compressBound(program.size()), '\0');
  packed.resize(ZSTD_compress(packed.data(), packed.size(), program.data(), program.size(), 3));
  Write(folder / "fh1nx.nro.zst", packed);
  Write(folder / "manifest.txt", std::to_string(program.size()) + " " + Sha(program) + "\n");
  Payload payload;
  CHECK(ReadManifest(folder.string(), payload));
  return payload;
}

static size_t FilesIn(const fs::path& folder) {
  return fs::exists(folder) ? size_t(std::distance(fs::directory_iterator(folder), {})) : 0;
}

static void TestSetting(const fs::path& t) {
  CHECK(ParseMode("off") == Mode::kOff && ParseMode("False") == Mode::kOff);
  CHECK(ParseMode("on") == Mode::kOn && ParseMode("TRUE") == Mode::kOn && ParseMode("Auto") == Mode::kAuto);
  CHECK(ParseMode("") == ParseMode(kTitleUpdateDefault) && ParseMode("maybe") == ParseMode(kTitleUpdateDefault));
  const std::string toml = (t / "fh1nx.toml").string();
  CHECK(TomlValue(toml, "fh1_title_update").empty());  // no file yet
  Write(toml,
        "\xEF\xBB\xBF# fh1_title_update = \"on\"\r\n#fh1_title_update = \"on\"\r\nfh1_title_update_other = \"x\"\r\n"
        "  fh1_title_update  =  \"off\"   # a comment\r\nfh1_update_root = 'sdmc:/my #1 update'\r\nfh1_vsync = true # yes\r\n"
        "open = \"no end\nlast = bare");
  CHECK(TomlValue(toml, "fh1_title_update") == "off");
  CHECK(TomlValue(toml, "fh1_update_root") == "sdmc:/my #1 update");
  CHECK(TomlValue(toml, "fh1_vsync") == "true");
  CHECK(TomlValue(toml, "open").empty());
  CHECK(TomlValue(toml, "last") == "bare");
  CHECK(TomlValue(toml, "fh1_title").empty());
}

static void TestUpdateFiles(const fs::path& t) {
  const fs::path u = t / "update";
  std::string why;
  fs::create_directories(u);
  CHECK(!CheckUpdateFiles(u.string(), why) && why == "default.xexp is missing");
  for (const auto& spec : fh1nx::dlc::kTu4Files) {
    Write(u / spec.guest_path, "");
    fs::resize_file(u / spec.guest_path, spec.size_bytes);
  }
  CHECK(!CheckUpdateFiles(u.string(), why) && why == "default.xexp is damaged (SHA-256)");  // right size, zeros
  fs::resize_file(u / "media.zip", 5);
  CHECK(!CheckUpdateFiles(u.string(), why) && why == "media.zip has 5 bytes, not 10975642");
  // A real update, when the machine has one (never part of the repository).
  if (const char* real = std::getenv("FH1_TU4_FILES")) {
    CHECK(CheckUpdateFiles(real, why));
  }
}

static void TestUnpack(const fs::path& t) {
  const fs::path packed = t / "romfs", out = t / "tu4";
  const std::string program = Program(5'000'000, 1);
  const Payload payload = Pack(packed, program);
  std::string path, why;
  // Leftovers: another release's program and an interrupted unpacking; other files stay.
  Write(out / "fh1nx-tu4-0000000000000000.bin", "old");
  Write(out / (payload.FileName() + ".part"), "half");
  Write(out / "notes.txt", "mine");
  CHECK(EnsureProgram(packed.string(), out.string(), payload, false, path, why) && why.empty());
  CHECK(path == (out / payload.FileName()).string() && Read(path) == program);
  CHECK(FilesIn(out) == 2 && fs::exists(out / "notes.txt"));
  // Found again without unpacking: the packed file is not needed.
  fs::rename(packed / "fh1nx.nro.zst", packed / "away");
  CHECK(EnsureProgram(packed.string(), out.string(), payload, true, path, why));
  // Damaged at the same size: seen only when a start failed before.
  std::string bad = program;
  bad[1234567] ^= 1;
  Write(path, bad);
  CHECK(EnsureProgram(packed.string(), out.string(), payload, false, path, why));
  CHECK(!EnsureProgram(packed.string(), out.string(), payload, true, path, why));
  CHECK(why == "the packed program is missing");
  fs::rename(packed / "away", packed / "fh1nx.nro.zst");
  CHECK(EnsureProgram(packed.string(), out.string(), payload, true, path, why) && Read(path) == program);

  // Damaged payloads leave nothing behind, whatever is wrong with them.
  const std::string good = Read(packed / "fh1nx.nro.zst");
  auto fails = [&](const std::string& data, const Payload& p, const char* reason) {
    fs::remove(path);
    Write(packed / "fh1nx.nro.zst", data);
    std::string made, text;
    const bool ok = EnsureProgram(packed.string(), out.string(), p, false, made, text);
    if (ok || text.find(reason) == std::string::npos || FilesIn(out) != 1) {
      std::cerr << "FAIL: expected \"" << reason << "\", got \"" << text << "\"\n";
      ++g_failures;
    }
  };
  for (size_t keep : {size_t(0), size_t(3), size_t(1000), good.size() / 2, good.size() - 1}) {
    fails(good.substr(0, keep), payload, "cut short");
  }
  std::string flipped = good;
  flipped[good.size() / 2] ^= 0x10;
  fails(flipped, payload, "damaged");
  fails("not zstd at all", payload, "damaged");
  Payload other = payload;
  other.size -= 1;
  fails(good, other, "not the manifest's");
  other.size += 2;
  fails(good, other, "damaged");
  other = payload;
  other.sha256[0] = other.sha256[0] == 'A' ? 'B' : 'A';
  fails(good, other, "damaged");
  other = payload;
  other.size = uint64_t(1) << 60;
  fails(good, other, "MB free");
  // A write that fails half way (a full card): the file size limit stands in for it.
  rlimit old{}, small{2'000'000, 0};
  getrlimit(RLIMIT_FSIZE, &old);
  small.rlim_max = old.rlim_max;
  std::signal(SIGXFSZ, SIG_IGN);
  Write(packed / "fh1nx.nro.zst", good);
  setrlimit(RLIMIT_FSIZE, &small);
  std::string made, text;
  CHECK(!EnsureProgram(packed.string(), out.string(), payload, false, made, text));
  setrlimit(RLIMIT_FSIZE, &old);
  CHECK(text.find("SD card failed") != std::string::npos && FilesIn(out) == 1);
}

static void TestSaves(const fs::path& t) {
  const fs::path base = t / "fh1nx", tu4 = t / "fh1nx-tu4", partial = t / "fh1nx-tu4.partial";
  CHECK(CopyBaseSaves(t.string()) && !fs::exists(tu4));  // nothing to copy: the game makes its own folder
  Write(base / "B13EBABEBABEBABE/4D5309C9/00000001/save/data", "progress");
  Write(base / "B13EBABEBABEBABE/4D5309C9/00000001/save/empty", "");
  Write(base / "achievements/x.bin", "a");
  Write(base / "cache/big", "cache");
  Write(base / "0000000000000000/4D5309C9/00000002/PACK/file", "dlc");
  Write(base / "0000000000000000/4D5309C9/Headers/00000002/PACK.header", "dlc");
  Write(base / "0000000000000000/4D5309C9/00000001/common", "c");
  auto list = [](const fs::path& root) {
    std::string all;
    for (const auto& e : fs::recursive_directory_iterator(root)) {
      if (e.is_regular_file()) all += fs::relative(e.path(), root).string() + "=" + Read(e.path()) + ";";
    }
    return all;
  };
  const std::string before = list(base);
  Write(partial / "stale/deep/file", "from an interrupted copy");
  CHECK(CopyBaseSaves(t.string()));
  CHECK(!fs::exists(partial) && list(base) == before);
  CHECK(Read(tu4 / "B13EBABEBABEBABE/4D5309C9/00000001/save/data") == "progress");
  CHECK(fs::exists(tu4 / "B13EBABEBABEBABE/4D5309C9/00000001/save/empty"));
  CHECK(fs::exists(tu4 / "achievements/x.bin") && fs::exists(tu4 / "0000000000000000/4D5309C9/00000001/common"));
  CHECK(!fs::exists(tu4 / "cache") && !fs::exists(tu4 / "stale"));
  CHECK(!fs::exists(tu4 / "0000000000000000/4D5309C9/00000002"));
  CHECK(!fs::exists(tu4 / "0000000000000000/4D5309C9/Headers/00000002"));
  // Never again: Title Update 4's own progress stays.
  Write(tu4 / "B13EBABEBABEBABE/4D5309C9/00000001/save/data", "tu4 progress");
  Write(base / "B13EBABEBABEBABE/4D5309C9/00000001/save/data", "more progress");
  CHECK(CopyBaseSaves(t.string()));
  CHECK(Read(tu4 / "B13EBABEBABEBABE/4D5309C9/00000001/save/data") == "tu4 progress");
  // A copy that fails leaves no folder that a later start would take for the player's saves.
  fs::remove_all(tu4);
  rlimit old{}, small{4, 0};
  getrlimit(RLIMIT_FSIZE, &old);
  small.rlim_max = old.rlim_max;
  setrlimit(RLIMIT_FSIZE, &small);
  CHECK(!CopyBaseSaves(t.string()));
  setrlimit(RLIMIT_FSIZE, &old);
  CHECK(!fs::exists(tu4) && !fs::exists(partial));
}

// The cheats' profile: a copy beside the saves it was made from, one for each version of the game.
static void TestCheatSaves(const fs::path& t) {
  const std::string save = "B13EBABEBABEBABE/4D5309C9/00000001/save/data";
  const fs::path base = t / "fh1nx", tu4 = t / "fh1nx-tu4", modded = t / "fh1nx-modded";
  CHECK(CheatSaves(base.string()) == modded.string() && !fs::exists(modded));  // a first start: the game makes it
  Write(base / save, "progress");
  Write(base / "cache/big", "cache");
  Write(tu4 / save, "tu4 progress");
  Write(modded.string() + ".partial/stale", "from an interrupted copy");
  CHECK(CheatSaves(base.string()) == modded.string());
  CHECK(Read(modded / save) == "progress" && !fs::exists(modded / "cache") && !fs::exists(modded / "stale"));
  CHECK(CheatSaves(tu4.string()) == tu4.string() + "-modded" && Read(tu4.string() + "-modded/" + save) == "tu4 progress");
  // Cheated progress stays in the copy, and the copy is made only once.
  Write(modded / save, "cheated");
  CHECK(CheatSaves(base.string()) == modded.string());
  CHECK(Read(modded / save) == "cheated" && Read(base / save) == "progress" && Read(tu4 / save) == "tu4 progress");
  // A copy that fails names no folder: the game must not take an empty one for the player's saves.
  fs::remove_all(modded);
  rlimit old{}, small{4, 0};
  getrlimit(RLIMIT_FSIZE, &old);
  small.rlim_max = old.rlim_max;
  setrlimit(RLIMIT_FSIZE, &small);
  CHECK(CheatSaves(base.string()).empty());
  setrlimit(RLIMIT_FSIZE, &old);
  CHECK(!fs::exists(modded) && !fs::exists(modded.string() + ".partial") && Read(base / save) == "progress");
}

static void TestArguments() {
  char a[] = "sdmc:/switch/fh1-nx/fh1nx.nro", b[] = "--x=a b", quote[] = "a\"b";
  char* argv[] = {a, b, quote};
  CHECK(JoinArguments(2, argv, 2048) == "\"sdmc:/switch/fh1-nx/fh1nx.nro\" \"--x=a b\"");
  CHECK(JoinArguments(3, argv, 2048).empty() && JoinArguments(2, argv, 20).empty() && JoinArguments(0, argv, 20).empty());
}

// The whole choice, with a real update when the machine has one (FH1_TU4_FILES), else up to the files' check.
static void TestChoice(const fs::path& t) {
  const char* real = std::getenv("FH1_TU4_FILES");
  const std::string program = Program(300'000, 7);
  Payload payload = Pack(t / "romfs/tu4", program);
  Request r;
  r.nro_folder = t.string();
  r.payload_folder = (t / "romfs/tu4").string();
  r.can_chain = true;
  std::string note;
  auto set = [&](const std::string& mode, const std::string& more = "") {
    Write(t / "fh1nx.toml", "fh1_title_update = \"" + mode + "\"\n" + more);
  };
  auto base = [&](const char* reason) {
    const std::string got = Choose(r, note);
    if (!got.empty() || note.find(reason) == std::string::npos) {
      std::cerr << "FAIL: expected the base game for \"" << reason << "\", got \"" << note << "\"\n";
      ++g_failures;
    }
  };
  set("auto");
  base("title-update-v4");
  CHECK(FilesIn(t) == 2);  // a base game player gets no new files
  Write(t / "title-update-v4/TU_1234.stfs", "a raw package");
  base("default.xexp is missing");
  set("off");
  base("is off");
  if (!real) {
    std::cout << "FH1_TU4_FILES not set: the choice was tested up to the update's files\n";
    return;
  }
  set("on", std::string("fh1_update_root = \"") + real + "\"\n");
  r.can_chain = false;
  base("cannot start a second program");
  r.can_chain = true;
  r.open_payload = [] { return false; };
  base("built without");
  r.open_payload = nullptr;
  Write(t / "romfs/tu4/manifest.txt", "12 nothex");
  base("built without");
  payload = Pack(t / "romfs/tu4", program);
  CHECK(!fs::exists(t / "tu4"));
  Write(t / "fh1nx/B13E/save", "base");

  const std::string root = std::string("fh1_update_root = \"") + real + "\"\n";
  set("auto", root);
  const std::string path = (t / "tu4" / payload.FileName()).string();
  CHECK(Choose(r, note) == path && Read(path) == program && Read(t / "fh1nx-tu4/B13E/save") == "base");
  CHECK(ReadFailedStarts((t / "tu4").string(), payload) == 1);
  ClearFailedStarts(t.string());  // it ran
  CHECK(Choose(r, note) == path);
  CHECK(Choose(r, note) == path);  // the second start in a row without ClearFailedStarts
  base("2 times in a row");
  base("2 times in a row");  // and it stays so
  set("on", root);
  base("the next start tries it again");
  CHECK(Choose(r, note) == path);
  CHECK(Choose(r, note) == path);
  set("auto", root);
  base("2 times in a row");
  set("off", root);
  base("is off");
  set("auto", root);
  CHECK(Choose(r, note) == path);
  CHECK(Choose(r, note) == path);
  payload = Pack(t / "romfs/tu4", program + "x");  // a new release starts from zero and replaces the program
  CHECK(Choose(r, note) == (t / "tu4" / payload.FileName()).string() && !fs::exists(path));
  // The start cannot be counted: no start.
  ClearFailedStarts(t.string());
  fs::create_directories(t / "tu4" / kStartsFile);
  base("cannot write");
  fs::remove(t / "tu4" / kStartsFile);
  // The saves cannot be copied: no start.
  fs::remove_all(t / "fh1nx-tu4");
  fs::permissions(t / "fh1nx/B13E/save", fs::perms::none);
  if (std::ifstream(t / "fh1nx/B13E/save").fail()) base("saves could not be copied");  // (root reads it anyway)
  fs::permissions(t / "fh1nx/B13E/save", fs::perms::owner_all);
}

int main() {
  const fs::path root = fs::temp_directory_path() / ("fh1_tu4_launch_test." + std::to_string(getpid()));
  int i = 0;
  auto fresh = [&] {
    const fs::path t = root / std::to_string(i++);
    fs::create_directories(t);
    return t;
  };
  TestSetting(fresh());
  TestUpdateFiles(fresh());
  TestUnpack(fresh());
  TestSaves(fresh());
  TestCheatSaves(fresh());
  TestArguments();
  TestChoice(fresh());
  fs::remove_all(root);
  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "tu4_launch_test: ok\n";
  return 0;
}
