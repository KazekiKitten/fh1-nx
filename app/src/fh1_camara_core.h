// FH1-nx: Pure-logic immersive camera patcher (CameraPhysics.xml layer append, streaming ZIP rebuild
// with 0x1123 absolute data offset updates, zipmanifest.xml update, and stamp helpers).
// Kept SDK-free so host unit tests (tools/tests/camara_inmersiva_test.cpp) validate every byte.
// Layers and ZIP format match Pinyon Shift (BSD-3-Clause): tools/build-immersive-camera.py and
// tools/build-mod-archives.py.
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <istream>
#include <limits>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fh1nx::camara {

struct CameraSpec {
  std::string_view name;
  uint32_t stock_base;
  uint32_t stock_v4;
  std::span<const std::string_view> layers;
};

#include "fh1_camara_layers.inc"

inline constexpr uint32_t kLocalSignature = 0x04034B50u;
inline constexpr uint32_t kCentralSignature = 0x02014B50u;
inline constexpr uint32_t kEndSignature = 0x06054B50u;
inline constexpr size_t kLocalHeaderSize = 30u;
inline constexpr size_t kCentralHeaderSize = 46u;
inline constexpr size_t kEndRecordSize = 22u;
inline constexpr uint16_t kDataOffsetExtra = 0x1123u;
inline constexpr size_t kCentralOffsetField = 42u;
inline constexpr uint16_t kFlagDataDescriptor = 0x0008u;
inline constexpr uint16_t kMethodStored = 0u;
inline constexpr uint16_t kMethodXmem = 21u;

struct ZipStats {
  uint32_t dirstart = 0;
  uint32_t dirsize = 0;  // central directory bytes + EOCD (22 bytes), matching zipmanifest.xml
  uint16_t direntries = 0;
  uint16_t disk = 0;
  uint32_t central_size = 0;
};

struct CentralRecordInfo {
  std::vector<uint8_t> raw;
  std::string name;
  uint16_t method = 0;
  uint32_t crc = 0;
  uint32_t compressed_size = 0;
  uint32_t uncompressed_size = 0;
  uint32_t local_offset = 0;
};

inline uint16_t ReadLe16(const uint8_t* p) {
  return static_cast<uint16_t>(uint16_t(p[0]) | (uint16_t(p[1]) << 8));
}

inline uint32_t ReadLe32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

inline void WriteLe16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFu);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

inline void WriteLe32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFu);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
  p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
  p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline uint32_t Crc32(std::span<const uint8_t> data) {
  static const std::array<uint32_t, 256> kTable = [] {
    std::array<uint32_t, 256> values{};
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t value = i;
      for (int bit = 0; bit < 8; ++bit) {
        value = (value & 1u) ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
      }
      values[i] = value;
    }
    return values;
  }();
  uint32_t crc = 0xFFFFFFFFu;
  for (uint8_t b : data) {
    crc = kTable[(crc ^ b) & 0xFFu] ^ (crc >> 8);
  }
  return crc ^ 0xFFFFFFFFu;
}

inline uint64_t Fnv1a64(std::span<const uint8_t> data) {
  uint64_t h = 14695981039346656037ull;
  for (uint8_t b : data) {
    h ^= b;
    h *= 1099511628211ull;
  }
  return h;
}

inline std::string FormatStamp(uint64_t source_size, uint64_t central_hash,
                               std::string_view layer_version = kLayerVersion) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string hex(16, '0');
  for (int i = 15; i >= 0; --i) {
    hex[size_t(i)] = kHex[central_hash & 0xFu];
    central_hash >>= 4;
  }
  return std::to_string(source_size) + ":" + hex + ":" + std::string(layer_version) + "\n";
}

inline std::string NormalizeMemberName(std::string_view name) {
  std::string out;
  out.reserve(name.size());
  for (unsigned char c : name) {
    char ch = (c == '/') ? '\\' : static_cast<char>(c);
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    out.push_back(ch);
  }
  return out;
}

inline bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    unsigned char ca = static_cast<unsigned char>(a[i]);
    unsigned char cb = static_cast<unsigned char>(b[i]);
    if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
    if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
    if (ca != cb) return false;
  }
  return true;
}

inline bool FindEndRecord(std::istream& in, uint64_t file_size, ZipStats& out_stats,
                          std::string& error) {
  if (file_size < kEndRecordSize) {
    error = "archive too small for end of central directory";
    return false;
  }
  const size_t tail_size = static_cast<size_t>(std::min<uint64_t>(file_size, 65535u + kEndRecordSize));
  std::vector<uint8_t> tail(tail_size);
  in.clear();
  in.seekg(static_cast<std::streamoff>(file_size - tail_size), std::ios::beg);
  if (!in.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(tail_size))) {
    error = "failed reading archive tail";
    return false;
  }
  size_t found = std::numeric_limits<size_t>::max();
  for (size_t i = tail_size - kEndRecordSize + 1; i-- > 0;) {
    if (ReadLe32(tail.data() + i) == kEndSignature) {
      found = i;
      break;
    }
  }
  if (found == std::numeric_limits<size_t>::max()) {
    error = "no end of central directory";
    return false;
  }
  out_stats.disk = ReadLe16(tail.data() + found + 4);
  out_stats.direntries = ReadLe16(tail.data() + found + 10);
  out_stats.central_size = ReadLe32(tail.data() + found + 12);
  out_stats.dirstart = ReadLe32(tail.data() + found + 16);
  out_stats.dirsize = out_stats.central_size + static_cast<uint32_t>(kEndRecordSize);
  if (uint64_t(out_stats.dirstart) + uint64_t(out_stats.central_size) > file_size) {
    error = "central directory exceeds archive size";
    return false;
  }
  return true;
}

inline bool ReadCentralDirectory(std::istream& in, uint64_t file_size, ZipStats& out_stats,
                                 std::vector<uint8_t>& out_dir_bytes,
                                 std::vector<CentralRecordInfo>& out_records, std::string& error) {
  if (!FindEndRecord(in, file_size, out_stats, error)) return false;
  out_dir_bytes.resize(out_stats.central_size);
  in.clear();
  in.seekg(static_cast<std::streamoff>(out_stats.dirstart), std::ios::beg);
  if (out_stats.central_size > 0 &&
      !in.read(reinterpret_cast<char*>(out_dir_bytes.data()),
               static_cast<std::streamsize>(out_stats.central_size))) {
    error = "failed reading central directory";
    return false;
  }
  out_records.clear();
  out_records.reserve(out_stats.direntries);
  size_t cursor = 0;
  for (uint16_t i = 0; i < out_stats.direntries; ++i) {
    if (cursor + kCentralHeaderSize > out_dir_bytes.size()) {
      error = "central directory is truncated";
      return false;
    }
    const uint8_t* h = out_dir_bytes.data() + cursor;
    if (ReadLe32(h) != kCentralSignature) {
      error = "bad central directory record signature";
      return false;
    }
    const uint16_t name_len = ReadLe16(h + 28);
    const uint16_t extra_len = ReadLe16(h + 30);
    const uint16_t comment_len = ReadLe16(h + 32);
    const size_t total = kCentralHeaderSize + name_len + extra_len + comment_len;
    if (cursor + total > out_dir_bytes.size()) {
      error = "central directory record exceeds directory size";
      return false;
    }
    CentralRecordInfo info;
    info.raw.assign(h, h + total);
    info.method = ReadLe16(h + 10);
    info.crc = ReadLe32(h + 16);
    info.compressed_size = ReadLe32(h + 20);
    info.uncompressed_size = ReadLe32(h + 24);
    info.local_offset = ReadLe32(h + kCentralOffsetField);
    info.name.assign(reinterpret_cast<const char*>(h + kCentralHeaderSize), name_len);
    out_records.push_back(std::move(info));
    cursor += total;
  }
  if (cursor != out_dir_bytes.size()) {
    error = "central directory size mismatch";
    return false;
  }
  return true;
}

inline void SetDataOffsetExtra(std::vector<uint8_t>& record, uint32_t data_offset) {
  if (record.size() < kCentralHeaderSize) return;
  const uint16_t name_len = ReadLe16(record.data() + 28);
  const uint16_t extra_len = ReadLe16(record.data() + 30);
  size_t at = kCentralHeaderSize + name_len;
  const size_t end = std::min(record.size(), at + extra_len);
  while (at + 4 <= end) {
    const uint16_t key = ReadLe16(record.data() + at);
    const uint16_t sz = ReadLe16(record.data() + at + 2);
    if (at + 4 + sz > end) break;
    if (key == kDataOffsetExtra && sz == 4) {
      WriteLe32(record.data() + at + 4, data_offset);
      return;
    }
    at += 4 + sz;
  }
}

// Rebuilds a ZIP stream keeping every non-target member's compressed bytes verbatim and storing
// `replacement` uncompressed (method 0), updating CRCs, sizes, local offsets and 0x1123 extras.
inline bool RebuildZipStream(std::istream& in, uint64_t file_size,
                             std::string_view target_member_lower_backslash,
                             std::span<const uint8_t> replacement, std::ostream& out,
                             ZipStats& out_stats, std::string& error) {
  ZipStats in_stats{};
  std::vector<uint8_t> dir_bytes;
  std::vector<CentralRecordInfo> records;
  if (!ReadCentralDirectory(in, file_size, in_stats, dir_bytes, records, error)) {
    return false;
  }

  const std::string target_norm = NormalizeMemberName(target_member_lower_backslash);
  bool found_target = false;
  const uint32_t repl_crc = Crc32(replacement);
  if (replacement.size() > std::numeric_limits<uint32_t>::max()) {
    error = "replacement member exceeds 4 GiB";
    return false;
  }
  const uint32_t repl_size = static_cast<uint32_t>(replacement.size());

  std::vector<uint8_t> copy_buf(64 * 1024);
  std::vector<uint8_t> central_out;
  central_out.reserve(dir_bytes.size());
  uint64_t out_offset = 0;

  for (auto& rec : records) {
    uint8_t local[kLocalHeaderSize]{};
    in.clear();
    in.seekg(static_cast<std::streamoff>(rec.local_offset), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(local), static_cast<std::streamsize>(kLocalHeaderSize)) ||
        ReadLe32(local) != kLocalSignature) {
      error = "bad local header for " + rec.name;
      return false;
    }
    const uint16_t local_name_len = ReadLe16(local + 26);
    const uint16_t local_extra_len = ReadLe16(local + 28);
    const uint32_t local_var_len = uint32_t(local_name_len) + uint32_t(local_extra_len);
    const uint64_t header_total = uint64_t(kLocalHeaderSize) + local_var_len;
    const uint64_t body_at = uint64_t(rec.local_offset) + header_total;
    if (body_at + rec.compressed_size > file_size) {
      error = "member data exceeds archive size for " + rec.name;
      return false;
    }
    if (out_offset > std::numeric_limits<uint32_t>::max()) {
      error = "rebuilt archive exceeds 4 GiB";
      return false;
    }
    const uint32_t new_local_offset = static_cast<uint32_t>(out_offset);
    const uint32_t new_data_offset = static_cast<uint32_t>(out_offset + header_total);

    const bool is_target = (NormalizeMemberName(rec.name) == target_norm);
    if (!is_target) {
      uint64_t remaining = header_total + rec.compressed_size;
      in.seekg(static_cast<std::streamoff>(rec.local_offset), std::ios::beg);
      while (remaining > 0) {
        const size_t chunk = static_cast<size_t>(std::min<uint64_t>(remaining, copy_buf.size()));
        if (!in.read(reinterpret_cast<char*>(copy_buf.data()), static_cast<std::streamsize>(chunk)) ||
            !out.write(reinterpret_cast<const char*>(copy_buf.data()), static_cast<std::streamsize>(chunk))) {
          error = "stream copy failed for " + rec.name;
          return false;
        }
        remaining -= chunk;
        out_offset += chunk;
      }
    } else {
      found_target = true;
      WriteLe16(local + 6, static_cast<uint16_t>(ReadLe16(local + 6) & ~kFlagDataDescriptor));
      WriteLe16(local + 8, kMethodStored);
      WriteLe32(local + 14, repl_crc);
      WriteLe32(local + 18, repl_size);
      WriteLe32(local + 22, repl_size);
      if (!out.write(reinterpret_cast<const char*>(local), static_cast<std::streamsize>(kLocalHeaderSize))) {
        error = "failed writing local header for " + rec.name;
        return false;
      }
      out_offset += kLocalHeaderSize;
      if (local_var_len > 0) {
        std::vector<uint8_t> local_var(local_var_len);
        if (!in.read(reinterpret_cast<char*>(local_var.data()), static_cast<std::streamsize>(local_var_len)) ||
            !out.write(reinterpret_cast<const char*>(local_var.data()), static_cast<std::streamsize>(local_var_len))) {
          error = "failed copying local header fields for " + rec.name;
          return false;
        }
        out_offset += local_var_len;
      }
      if (!replacement.empty() &&
          !out.write(reinterpret_cast<const char*>(replacement.data()),
                     static_cast<std::streamsize>(replacement.size()))) {
        error = "failed writing replacement payload for " + rec.name;
        return false;
      }
      out_offset += replacement.size();

      WriteLe16(rec.raw.data() + 8, static_cast<uint16_t>(ReadLe16(rec.raw.data() + 8) & ~kFlagDataDescriptor));
      WriteLe16(rec.raw.data() + 10, kMethodStored);
      WriteLe32(rec.raw.data() + 16, repl_crc);
      WriteLe32(rec.raw.data() + 20, repl_size);
      WriteLe32(rec.raw.data() + 24, repl_size);
    }

    WriteLe32(rec.raw.data() + kCentralOffsetField, new_local_offset);
    SetDataOffsetExtra(rec.raw, new_data_offset);
    central_out.insert(central_out.end(), rec.raw.begin(), rec.raw.end());
  }

  if (!found_target) {
    error = "target member not found in archive: " + std::string(target_member_lower_backslash);
    return false;
  }
  if (out_offset > std::numeric_limits<uint32_t>::max()) {
    error = "rebuilt archive exceeds 4 GiB";
    return false;
  }
  const uint32_t dirstart = static_cast<uint32_t>(out_offset);
  const uint32_t central_size = static_cast<uint32_t>(central_out.size());
  const uint16_t count = static_cast<uint16_t>(records.size());
  if (!central_out.empty() &&
      !out.write(reinterpret_cast<const char*>(central_out.data()),
                 static_cast<std::streamsize>(central_out.size()))) {
    error = "failed writing central directory";
    return false;
  }
  uint8_t eocd[kEndRecordSize]{};
  WriteLe32(eocd, kEndSignature);
  WriteLe16(eocd + 8, count);
  WriteLe16(eocd + 10, count);
  WriteLe32(eocd + 12, central_size);
  WriteLe32(eocd + 16, dirstart);
  if (!out.write(reinterpret_cast<const char*>(eocd), static_cast<std::streamsize>(kEndRecordSize))) {
    error = "failed writing end of central directory";
    return false;
  }

  out_stats.disk = 0;
  out_stats.dirstart = dirstart;
  out_stats.central_size = central_size;
  out_stats.dirsize = central_size + static_cast<uint32_t>(kEndRecordSize);
  out_stats.direntries = count;
  return true;
}

namespace detail {

inline bool FindManifestZipLine(std::string_view manifest, std::string_view archive_rel,
                                size_t& out_start, size_t& out_end, std::string& error) {
  std::string guest = "game:\\";
  for (char c : archive_rel) guest.push_back(c == '/' ? '\\' : c);
  const std::string needle = "path=\"" + guest + "\"";

  size_t pos = 0;
  while (pos < manifest.size()) {
    const size_t open = manifest.find("<Zip", pos);
    if (open == std::string_view::npos) break;
    const size_t after_tag = open + 4;
    if (after_tag < manifest.size() &&
        !std::isspace(static_cast<unsigned char>(manifest[after_tag])) &&
        manifest[after_tag] != '>') {
      pos = after_tag;
      continue;
    }
    const size_t close = manifest.find("/>", after_tag);
    if (close == std::string_view::npos) break;
    const size_t line_end = close + 2;
    const std::string_view tag = manifest.substr(open, line_end - open);
    // Case-insensitive search for path="game:\..." inside this <Zip .../> element.
    for (size_t i = 0; i + needle.size() <= tag.size(); ++i) {
      if (EqualsIgnoreCaseAscii(tag.substr(i, needle.size()), needle)) {
        if (i > 0 && std::isspace(static_cast<unsigned char>(tag[i - 1]))) {
          out_start = open;
          out_end = line_end;
          return true;
        }
      }
    }
    pos = line_end;
  }
  error = guest + " is not in zipmanifest.xml";
  return false;
}

inline bool ParseXmlU32Attr(std::string_view tag, std::string_view attr_name, uint32_t& out_value,
                            size_t* out_val_start = nullptr, size_t* out_val_len = nullptr) {
  size_t pos = 0;
  while (pos + attr_name.size() + 3 <= tag.size()) {
    const size_t at = tag.find(attr_name, pos);
    if (at == std::string_view::npos) return false;
    const bool left_ok = (at > 0 && std::isspace(static_cast<unsigned char>(tag[at - 1])));
    const size_t eq = at + attr_name.size();
    if (!left_ok || eq + 1 >= tag.size() || tag[eq] != '=' || tag[eq + 1] != '"') {
      pos = at + 1;
      continue;
    }
    const size_t val_start = eq + 2;
    const size_t val_end = tag.find('"', val_start);
    if (val_end == std::string_view::npos) return false;
    const std::string_view val = tag.substr(val_start, val_end - val_start);
    uint32_t parsed = 0;
    const auto [ptr, ec] = std::from_chars(val.data(), val.data() + val.size(), parsed);
    if (ec != std::errc() || ptr != val.data() + val.size()) return false;
    out_value = parsed;
    if (out_val_start) *out_val_start = val_start;
    if (out_val_len) *out_val_len = val_end - val_start;
    return true;
  }
  return false;
}

}  // namespace detail

inline bool CheckManifestMatch(std::string_view manifest, std::string_view archive_rel,
                               const ZipStats& stats, std::string& error) {
  size_t start = 0;
  size_t end = 0;
  if (!detail::FindManifestZipLine(manifest, archive_rel, start, end, error)) return false;
  const std::string_view line = manifest.substr(start, end - start);
  uint32_t dirstart = 0;
  uint32_t dirsize = 0;
  uint32_t direntries = 0;
  if (!detail::ParseXmlU32Attr(line, "dirstart", dirstart) ||
      !detail::ParseXmlU32Attr(line, "dirsize", dirsize) ||
      !detail::ParseXmlU32Attr(line, "direntries", direntries)) {
    error = "zipmanifest.xml line missing dirstart/dirsize/direntries";
    return false;
  }
  if (stats.disk != 0 || stats.dirstart != dirstart || stats.dirsize != dirsize ||
      stats.direntries != direntries) {
    error = "archive end record does not match zipmanifest.xml";
    return false;
  }
  return true;
}

inline bool UpdateManifest(std::string_view manifest, std::string_view archive_rel,
                           const ZipStats& stats, std::string& out_manifest, std::string& error) {
  size_t start = 0;
  size_t end = 0;
  if (!detail::FindManifestZipLine(manifest, archive_rel, start, end, error)) return false;
  std::string line(manifest.substr(start, end - start));

  const std::array<std::pair<std::string_view, uint32_t>, 3> updates = {{
      {"dirstart", stats.dirstart},
      {"dirsize", stats.dirsize},
      {"direntries", stats.direntries},
  }};
  for (const auto& [key, val] : updates) {
    uint32_t dummy = 0;
    size_t val_start = 0;
    size_t val_len = 0;
    if (!detail::ParseXmlU32Attr(line, key, dummy, &val_start, &val_len)) {
      error = "zipmanifest.xml line missing attribute " + std::string(key);
      return false;
    }
    line.replace(val_start, val_len, std::to_string(val));
  }
  out_manifest.clear();
  out_manifest.reserve(manifest.size() + 32);
  out_manifest.append(manifest.substr(0, start));
  out_manifest.append(line);
  out_manifest.append(manifest.substr(end));
  return true;
}

// Appends Pinyon Shift's immersive camera layers inside FollowCam, FollowCam2, DriverCam, Hood,
// and BumperHigh, verifying each stock NumLayers count first and raising it by the number added.
inline bool PatchCameraPhysicsXml(std::string_view xml, bool is_tu4, std::string& out_xml,
                                  std::string& error) {
  const std::string_view newline = (xml.find("\r\n") != std::string_view::npos) ? "\r\n" : "\n";
  struct Edit {
    size_t start = 0;
    size_t len = 0;
    std::string replacement;
  };
  std::vector<Edit> edits;
  edits.reserve(kCameraSpecs.size() * 2);

  for (const CameraSpec& spec : kCameraSpecs) {
    const std::string open_prefix = "<" + std::string(spec.name);
    const std::string close_tag = "</" + std::string(spec.name) + ">";

    // Find exact opening tag (avoid matching FollowCam2 when searching for FollowCam).
    size_t open_pos = std::string_view::npos;
    size_t search_pos = 0;
    while (search_pos < xml.size()) {
      const size_t at = xml.find(open_prefix, search_pos);
      if (at == std::string_view::npos) break;
      const size_t after = at + open_prefix.size();
      if (after < xml.size() &&
          (std::isspace(static_cast<unsigned char>(xml[after])) || xml[after] == '>')) {
        if (open_pos != std::string_view::npos) {
          error = "duplicate camera element: " + std::string(spec.name);
          return false;
        }
        open_pos = at;
      }
      search_pos = after;
    }
    if (open_pos == std::string_view::npos) {
      error = "missing camera element: " + std::string(spec.name);
      return false;
    }
    const size_t open_end = xml.find('>', open_pos);
    if (open_end == std::string_view::npos) {
      error = "unterminated opening tag for: " + std::string(spec.name);
      return false;
    }
    const std::string_view open_tag = xml.substr(open_pos, open_end - open_pos + 1);
    if (open_tag.size() >= 2 && open_tag[open_tag.size() - 2] == '/') {
      error = "unexpected self-closing camera element: " + std::string(spec.name);
      return false;
    }

    uint32_t current_count = 0;
    size_t val_start = 0;
    size_t val_len = 0;
    if (!detail::ParseXmlU32Attr(open_tag, "NumLayers", current_count, &val_start, &val_len)) {
      error = "missing NumLayers on: " + std::string(spec.name);
      return false;
    }
    const uint32_t expected = is_tu4 ? spec.stock_v4 : spec.stock_base;
    if (current_count != expected) {
      error = std::string(spec.name) + " NumLayers=" + std::to_string(current_count) +
              ", expected " + std::to_string(expected);
      return false;
    }

    const size_t close_pos = xml.find(close_tag, open_end + 1);
    if (close_pos == std::string_view::npos) {
      error = "missing closing tag for: " + std::string(spec.name);
      return false;
    }

    // Match indentation of the closing tag (usually two spaces) and layer lines (four spaces).
    size_t close_line_start = close_pos;
    while (close_line_start > 0 &&
           (xml[close_line_start - 1] == ' ' || xml[close_line_start - 1] == '\t')) {
      --close_line_start;
    }
    const std::string_view close_indent = xml.substr(close_line_start, close_pos - close_line_start);
    const std::string layer_indent = std::string(close_indent) + "  ";

    std::string inserted;
    inserted.reserve(spec.layers.size() * 600);
    if (close_line_start > 0 && xml[close_line_start - 1] != '\n' && xml[close_line_start - 1] != '\r') {
      inserted.append(newline);
    }
    for (std::string_view layer : spec.layers) {
      inserted.append(layer_indent);
      inserted.append(layer);
      inserted.append(newline);
    }
    inserted.append(close_indent);

    const uint32_t new_count = current_count + static_cast<uint32_t>(spec.layers.size());
    edits.push_back(Edit{open_pos + val_start, val_len, std::to_string(new_count)});
    edits.push_back(Edit{close_line_start, close_pos - close_line_start, std::move(inserted)});
  }

  std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.start < b.start; });
  out_xml.clear();
  out_xml.reserve(xml.size() + 32768);
  size_t cursor = 0;
  for (const Edit& e : edits) {
    if (e.start < cursor) {
      error = "overlapping XML edits";
      return false;
    }
    out_xml.append(xml.substr(cursor, e.start - cursor));
    out_xml.append(e.replacement);
    cursor = e.start + e.len;
  }
  out_xml.append(xml.substr(cursor));
  return true;
}

}  // namespace fh1nx::camara
