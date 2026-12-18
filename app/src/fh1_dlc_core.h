// FH1-nx: Pure-logic DLC & Title Update 4 catalog, hidden-package list helpers, and XCONTENT_AGGREGATE_DATA
// .header serialization matching sdk-fh1nx's ContentManager (332 bytes: 0x148 struct + 4-byte LE license_mask).
// Kept SDK-free so host unit tests (tools/tests/dlc_manager_test.cpp) can validate every byte directly.
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fh1nx::dlc {

inline constexpr uint32_t kFh1TitleId = 0x4D5309C9u;
inline constexpr uint32_t kContentTypeMarketplace = 0x00000002u;
inline constexpr uint32_t kContentTypeTitleUpdate = 0x000B0000u;
inline constexpr uint32_t kDummyDeviceIdHdd = 1u;

// Exact byte sizes of sdk-fh1nx's ContentManager .header file:
//   0x000..0x003: be<uint32_t> device_id (1 = HDD)
//   0x004..0x007: be<uint32_t> content_type (0x00000002 = kMarketplaceContent)
//   0x008..0x107: uint16_t display_name_raw[128] (UTF-16BE, null-padded)
//   0x108..0x131: char file_name_raw[42] (ASCII package ID, null-padded)
//   0x132..0x133: uint8_t padding[2] (0, 0)
//   0x134..0x137: struct alignment padding before 8-byte xuid (0, 0, 0, 0)
//   0x138..0x13F: be<uint64_t> xuid (0)
//   0x140..0x143: be<uint32_t> title_id (0x4D5309C9)
//   0x144..0x147: trailing struct alignment padding (0, 0, 0, 0)
//   0x148..0x14B: uint32_t license_mask (host little-endian)
inline constexpr size_t kAggregateDataSize = 0x148u;
inline constexpr size_t kContentHeaderWithLicenseSize = 0x14Cu;

// Known corrupt Rally Expansion Pack STFS dump (three Colorado dirt-track terrain files are damaged).
inline constexpr uint64_t kCorruptRallySizeBytes = 1083125760ull;
inline constexpr std::string_view kCorruptRallySha256 =
    "AA7BD510649F5441AA8E626E8D20CCCB6D0DBC99BD9B8834DEE8C9DF993D9497";

// Verified Title Update 4 (forza-horizon-world-v4-4000d145) hashes (uppercase hex).
inline constexpr uint64_t kTu4PackageSizeBytes = 15728640ull;
inline constexpr std::string_view kTu4PackageSha256 =
    "CC49029A819EB83C75DA1D188D15CEBDF1CEBE9899B9B5B449D6DF982DCE9112";

struct Tu4FileSpec {
  const char* guest_path;
  uint64_t size_bytes;
  const char* sha256;
};

inline constexpr std::array<Tu4FileSpec, 4> kTu4Files = {{
    {"default.xexp", 2850816ull, "C086C2AD79F475A9180BF086F398248E2FC8CEBC71A2653919AEE05E9825686B"},
    {"media.zip", 10975642ull, "DFB31D11BF00153CFC5F3634681A41EA7E2A877D470230A148721BA3CCD5BAB3"},
    {"SpeechFacade_default.xexp", 876544ull,
     "05B829730DC73A06BA25A1A222F4901A396B909ACD4E1E6DDA33F90F69264C0C"},
    {"XMediaFacade_default.xexp", 876544ull,
     "0FF34006B5BC842066D061D7CE196DC1CAF3A27BC83983306AF9BD1F96F9BAB5"},
}};

struct KnownDlcPackage {
  const char* package_id;
  const char* content_id;
  const char* display_name;
  bool requires_tu4;  // true if the expansion expects Title Update 4 (e.g. 1000 Club)
};

inline constexpr std::array<KnownDlcPackage, 21> kKnownDlcCatalog = {{
    {"EE8ECC936E550AE8C52031F6968068D2273165584D", "EE8ECC936E550AE8C52031F6968068D227316558",
     "1000 Club Expansion Pack", true},
    {"6F6992766050D818245ADD408031E280FB5F4E634D", "6F6992766050D818245ADD408031E280FB5F4E63",
     "Rally Expansion Pack", false},
    {"64A1E7AA98F887E1D4017D4EA369F44F3B33CC934D", "64A1E7AA98F887E1D4017D4EA369F44F3B33CC93",
     "April TopGear Car Pack", false},
    {"4E78F9223A118CFBB8A25A3319890A9C68BD66E54D", "4E78F9223A118CFBB8A25A3319890A9C68BD66E5",
     "March Meguiar's Car Pack", false},
    {"3691DE1D9E8D54E492DF1CB7AB44527F12905EBE4D", "3691DE1D9E8D54E492DF1CB7AB44527F12905EBE",
     "February Jalopnik Car Pack", false},
    {"DFCA0F246444BEB5F96E33802B0C3D082B25003F4", "DFCA0F246444BEB5F96E33802B0C3D082B25003F",
     "January Recaro Car Pack", false},
    {"BC6F8A24F1F38F719B9F09C002DDC1F3024AC2AB4D", "BC6F8A24F1F38F719B9F09C002DDC1F3024AC2AB",
     "December IGN Car Pack", false},
    {"AA8F507902C3D3D05E38F115C0170A4A2CC412C84D", "AA8F507902C3D3D05E38F115C0170A4A2CC412C8",
     "November Bondurant Car Pack", false},
    {"B75175BED56077D233373795139AEB570A5CFEE24D", "B75175BED56077D233373795139AEB570A5CFEE2",
     "October Car Pack", false},
    {"DA1027D3F195042E877B864AAD6C8B26E0B281C24D", "DA1027D3F195042E877B864AAD6C8B26E0B281C2",
     "Honda Challenge Car Pack", false},
    {"38776C61072464819DF6352F1615E96E812CE8734D", "38776C61072464819DF6352F1615E96E812CE873",
     "LCE: Day1 DLC Pack", false},
    {"13E2064584A4BA7759BA105051C2199ABC5FA5554D", "13E2064584A4BA7759BA105051C2199ABC5FA555",
     "Pre-Order Car Pack", false},
    {"210BB00587D95ACFD8CEDCA23B7E16AE2C59C3DB4D", "210BB00587D95ACFD8CEDCA23B7E16AE2C59C3DB",
     "VIP Membership & Cars Pack", false},
    {"A5B171B88811F1785A9AFC1F956C768A97029C004D", "A5B171B88811F1785A9AFC1F956C768A97029C00",
     "VIP Membership & Cars Pack (Alt)", false},
    {"1E21F98F04DBD7B0C7A2274481E2A854EB2C8C414D", "1E21F98F04DBD7B0C7A2274481E2A854EB2C8C41",
     "Season Pass: 2006 Lamborghini Miura Concept", false},
    {"ED6D95A929D78638F2E6A10466BD847875E3CC234D", "ED6D95A929D78638F2E6A10466BD847875E3CC23",
     "2010 Nissan 370Z", false},
    {"50C4BE8C00EBF08197B09C4936D1C66D394F39C84D", "50C4BE8C00EBF08197B09C4936D1C66D394F39C8",
     "2010 Ferrari 458 Italia", false},
    {"8794D269B02C9C52EB95D1CC7AE365E9B06BD9414D", "8794D269B02C9C52EB95D1CC7AE365E9B06BD941",
     "2013 Ford Shelby GT500 - Rockstar Energy", false},
    {"C96D582D5F0E48E58765AC15FB950D09DA1680894D", "C96D582D5F0E48E58765AC15FB950D09DA168089",
     "2011 Mercedes-Benz SLS AMG", false},
    {"CCB95DD6E009F4F78DF207A1405A0E034CE9B7C34D", "CCB95DD6E009F4F78DF207A1405A0E034CE9B7C3",
     "2010 Volkswagen Golf R", false},
    {"74C7C406C55BBD8C6681B22D1CBFE07AA054060C4D", "74C7C406C55BBD8C6681B22D1CBFE07AA054060C",
     "2012 Aston Martin Virage", false},
}};

inline std::string ToUpperAscii(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (unsigned char c : text) {
    out.push_back(c < 0x80 ? static_cast<char>(std::toupper(c)) : static_cast<char>(c));
  }
  return out;
}

inline std::string TrimAscii(std::string_view text) {
  size_t start = 0;
  while (start < text.size() && static_cast<unsigned char>(text[start]) <= ' ') ++start;
  size_t end = text.size();
  while (end > start && static_cast<unsigned char>(text[end - 1]) <= ' ') --end;
  return std::string(text.substr(start, end - start));
}

inline std::string BytesToUpperHex(const uint8_t* data, size_t size) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(size * 2);
  for (size_t i = 0; i < size; ++i) {
    out.push_back(kHex[(data[i] >> 4) & 0xF]);
    out.push_back(kHex[data[i] & 0xF]);
  }
  return out;
}

inline const KnownDlcPackage* FindKnownByPackageId(std::string_view package_id) {
  const std::string key = ToUpperAscii(TrimAscii(package_id));
  for (const auto& entry : kKnownDlcCatalog) {
    if (key == entry.package_id) return &entry;
  }
  return nullptr;
}

inline const KnownDlcPackage* FindKnownByContentId(std::string_view content_id) {
  const std::string key = ToUpperAscii(TrimAscii(content_id));
  for (const auto& entry : kKnownDlcCatalog) {
    if (key == entry.content_id) return &entry;
  }
  return nullptr;
}

// Resolves canonical package_id for an STFS container: matches known FH1 catalog by content_id first so renamed STFS
// files still land at their canonical Xbox 360 Marketplace package ID; falls back to "<content_id>4D" (42 chars max).
inline std::string CanonicalPackageId(std::string_view content_id_hex, std::string_view fallback_filename = {}) {
  const std::string cid = ToUpperAscii(TrimAscii(content_id_hex));
  if (const auto* known = FindKnownByContentId(cid)) {
    return known->package_id;
  }
  if (cid.size() == 40) {
    return cid + "4D";
  }
  std::string fb = TrimAscii(fallback_filename);
  if (fb.size() > 42) fb.resize(42);
  return fb;
}

inline bool IsKnownCorruptRallySha256(std::string_view sha256_hex) {
  return ToUpperAscii(TrimAscii(sha256_hex)) == kCorruptRallySha256;
}

// Parses a comma-separated list of hidden package IDs (case-insensitive, trimmed, deduplicated, uppercased).
inline std::vector<std::string> ParseHiddenDlcList(std::string_view csv) {
  std::vector<std::string> result;
  size_t pos = 0;
  while (pos <= csv.size()) {
    const size_t comma = csv.find(',', pos);
    const std::string_view token =
        comma == std::string_view::npos ? csv.substr(pos) : csv.substr(pos, comma - pos);
    const std::string id = ToUpperAscii(TrimAscii(token));
    if (!id.empty() && std::find(result.begin(), result.end(), id) == result.end()) {
      result.push_back(id);
    }
    if (comma == std::string_view::npos) break;
    pos = comma + 1;
  }
  return result;
}

inline std::string FormatHiddenDlcList(const std::vector<std::string>& ids) {
  std::vector<std::string> clean;
  clean.reserve(ids.size());
  for (const auto& raw : ids) {
    const std::string id = ToUpperAscii(TrimAscii(raw));
    if (!id.empty() && std::find(clean.begin(), clean.end(), id) == clean.end()) {
      clean.push_back(id);
    }
  }
  std::string out;
  for (size_t i = 0; i < clean.size(); ++i) {
    if (i) out.push_back(',');
    out += clean[i];
  }
  return out;
}

inline bool IsPackageHidden(const std::vector<std::string>& hidden, std::string_view package_id) {
  const std::string key = ToUpperAscii(TrimAscii(package_id));
  return std::find(hidden.begin(), hidden.end(), key) != hidden.end();
}

inline std::vector<std::string> SetPackageHidden(const std::vector<std::string>& hidden,
                                                 std::string_view package_id, bool hide) {
  std::vector<std::string> next = hidden;
  const std::string key = ToUpperAscii(TrimAscii(package_id));
  if (key.empty()) return next;
  next.erase(std::remove(next.begin(), next.end(), key), next.end());
  if (hide) next.push_back(key);
  return next;
}

struct ParsedContentHeader {
  uint32_t device_id = 0;
  uint32_t content_type = 0;
  std::string display_name;
  std::string file_name;
  uint64_t xuid = 0;
  uint32_t title_id = 0;
  uint32_t license_mask = 0;
};

inline void WriteBe32(uint8_t* dst, uint32_t v) {
  dst[0] = static_cast<uint8_t>((v >> 24) & 0xFF);
  dst[1] = static_cast<uint8_t>((v >> 16) & 0xFF);
  dst[2] = static_cast<uint8_t>((v >> 8) & 0xFF);
  dst[3] = static_cast<uint8_t>(v & 0xFF);
}

inline void WriteBe64(uint8_t* dst, uint64_t v) {
  WriteBe32(dst, static_cast<uint32_t>(v >> 32));
  WriteBe32(dst + 4, static_cast<uint32_t>(v & 0xFFFFFFFFu));
}

inline void WriteLe32(uint8_t* dst, uint32_t v) {
  dst[0] = static_cast<uint8_t>(v & 0xFF);
  dst[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
  dst[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
  dst[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

inline uint32_t ReadBe32(const uint8_t* src) {
  return (uint32_t(src[0]) << 24) | (uint32_t(src[1]) << 16) | (uint32_t(src[2]) << 8) | uint32_t(src[3]);
}

inline uint64_t ReadBe64(const uint8_t* src) {
  return (uint64_t(ReadBe32(src)) << 32) | uint64_t(ReadBe32(src + 4));
}

inline uint32_t ReadLe32(const uint8_t* src) {
  return uint32_t(src[0]) | (uint32_t(src[1]) << 8) | (uint32_t(src[2]) << 16) | (uint32_t(src[3]) << 24);
}

// Serializes the exact binary .header file read by sdk-fh1nx's ContentManager.
inline std::vector<uint8_t> SerializeContentHeader(std::string_view package_id,
                                                   std::u16string_view display_name,
                                                   uint32_t license_mask,
                                                   uint32_t title_id = kFh1TitleId,
                                                   uint32_t content_type = kContentTypeMarketplace) {
  const size_t total = license_mask != 0 ? kContentHeaderWithLicenseSize : kAggregateDataSize;
  std::vector<uint8_t> buf(total, 0);
  WriteBe32(buf.data() + 0x000, kDummyDeviceIdHdd);
  WriteBe32(buf.data() + 0x004, content_type);
  const size_t max_chars = std::min<size_t>(display_name.size(), 127);
  for (size_t i = 0; i < max_chars; ++i) {
    const uint16_t ch = static_cast<uint16_t>(display_name[i]);
    buf[0x008 + i * 2] = static_cast<uint8_t>((ch >> 8) & 0xFF);
    buf[0x008 + i * 2 + 1] = static_cast<uint8_t>(ch & 0xFF);
  }
  const size_t name_len = std::min<size_t>(package_id.size(), 42);
  if (name_len > 0) {
    std::memcpy(buf.data() + 0x108, package_id.data(), name_len);
  }
  WriteBe64(buf.data() + 0x138, 0ull);
  WriteBe32(buf.data() + 0x140, title_id);
  if (license_mask != 0) {
    WriteLe32(buf.data() + 0x148, license_mask);
  }
  return buf;
}

inline std::optional<ParsedContentHeader> ParseContentHeader(const uint8_t* data, size_t size) {
  if (!data || size < kAggregateDataSize) return std::nullopt;
  ParsedContentHeader out;
  out.device_id = ReadBe32(data + 0x000);
  out.content_type = ReadBe32(data + 0x004);
  for (size_t i = 0; i < 128; ++i) {
    const uint16_t ch = (uint16_t(data[0x008 + i * 2]) << 8) | uint16_t(data[0x008 + i * 2 + 1]);
    if (ch == 0) break;
    if (ch < 0x80) {
      out.display_name.push_back(static_cast<char>(ch));
    } else if (ch < 0x800) {
      out.display_name.push_back(static_cast<char>(0xC0 | (ch >> 6)));
      out.display_name.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
    } else {
      out.display_name.push_back(static_cast<char>(0xE0 | (ch >> 12)));
      out.display_name.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
      out.display_name.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
    }
  }
  size_t name_len = 0;
  while (name_len < 42 && data[0x108 + name_len] != 0) ++name_len;
  out.file_name.assign(reinterpret_cast<const char*>(data + 0x108), name_len);
  out.xuid = ReadBe64(data + 0x138);
  out.title_id = ReadBe32(data + 0x140);
  if (size >= kContentHeaderWithLicenseSize) {
    out.license_mask = ReadLe32(data + 0x148);
  }
  return out;
}

}  // namespace fh1nx::dlc
