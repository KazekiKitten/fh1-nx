// FH1-nx: Host unit test for app/src/fh1_camara_core.h.
// Default mode runs synthetic CI tests (no game files required).
// With --real <in_zip> <member> <tu4:0|1> <out_zip> [in_manifest out_manifest] (compiled with
// -DFH1_CAMARA_TEST_REAL), decompresses with Fh1Archive/DecompressXmem, patches, rebuilds,
// verifies Fh1Archive can reopen and read the rebuilt archive.

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "fh1_camara_core.h"

#ifdef FH1_CAMARA_TEST_REAL
#include "ui/hostui/fh1_archive.h"
#endif

using namespace fh1nx::camara;

namespace {

std::vector<uint8_t> MakeLocalHeader(std::string_view name, uint16_t flags, uint16_t method,
                                     uint32_t crc, uint32_t comp_size, uint32_t uncomp_size) {
  std::vector<uint8_t> h(kLocalHeaderSize + name.size(), 0);
  WriteLe32(h.data() + 0, kLocalSignature);
  WriteLe16(h.data() + 4, 20);
  WriteLe16(h.data() + 6, flags);
  WriteLe16(h.data() + 8, method);
  WriteLe32(h.data() + 14, crc);
  WriteLe32(h.data() + 18, comp_size);
  WriteLe32(h.data() + 22, uncomp_size);
  WriteLe16(h.data() + 26, static_cast<uint16_t>(name.size()));
  std::memcpy(h.data() + kLocalHeaderSize, name.data(), name.size());
  return h;
}

std::vector<uint8_t> MakeCentralHeader(std::string_view name, uint16_t flags, uint16_t method,
                                       uint32_t crc, uint32_t comp_size, uint32_t uncomp_size,
                                       uint32_t local_offset, uint32_t data_offset) {
  std::vector<uint8_t> extra(8, 0);
  WriteLe16(extra.data() + 0, kDataOffsetExtra);
  WriteLe16(extra.data() + 2, 4);
  WriteLe32(extra.data() + 4, data_offset);

  std::vector<uint8_t> h(kCentralHeaderSize + name.size() + extra.size(), 0);
  WriteLe32(h.data() + 0, kCentralSignature);
  WriteLe16(h.data() + 4, 20);
  WriteLe16(h.data() + 6, 20);
  WriteLe16(h.data() + 8, flags);
  WriteLe16(h.data() + 10, method);
  WriteLe32(h.data() + 16, crc);
  WriteLe32(h.data() + 20, comp_size);
  WriteLe32(h.data() + 24, uncomp_size);
  WriteLe16(h.data() + 28, static_cast<uint16_t>(name.size()));
  WriteLe16(h.data() + 30, static_cast<uint16_t>(extra.size()));
  WriteLe32(h.data() + kCentralOffsetField, local_offset);
  std::memcpy(h.data() + kCentralHeaderSize, name.data(), name.size());
  std::memcpy(h.data() + kCentralHeaderSize + name.size(), extra.data(), extra.size());
  return h;
}

uint32_t ReadDataOffsetExtra(const std::vector<uint8_t>& rec) {
  const uint16_t name_len = ReadLe16(rec.data() + 28);
  const uint16_t extra_len = ReadLe16(rec.data() + 30);
  size_t at = kCentralHeaderSize + name_len;
  const size_t end = at + extra_len;
  while (at + 4 <= end) {
    const uint16_t key = ReadLe16(rec.data() + at);
    const uint16_t sz = ReadLe16(rec.data() + at + 2);
    if (key == kDataOffsetExtra && sz == 4) return ReadLe32(rec.data() + at + 4);
    at += 4 + sz;
  }
  return 0;
}

std::string MakeSyntheticXml(bool tu4, std::string_view nl) {
  auto s = [&](std::string_view t) {
    std::string out(t);
    size_t pos = 0;
    while ((pos = out.find('\n', pos)) != std::string::npos) {
      out.replace(pos, 1, nl);
      pos += nl.size();
    }
    return out;
  };
  std::string f1 = tu4 ? "80" : "74";
  std::string f2 = tu4 ? "75" : "69";
  return s(
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
      "<CameraPhysics>\n"
      "  <FollowCam NumLayers=\"" + f1 + "\">\n"
      "    <Layer Enabled=\"1\" InputType=\"SpeedMPH\"/>\n"
      "  </FollowCam>\n"
      "  <FollowCam2 NumLayers=\"" + f2 + "\">\n"
      "    <Layer Enabled=\"1\" InputType=\"SpeedMPH\"/>\n"
      "  </FollowCam2>\n"
      "  <DriverCam NumLayers=\"51\">\n"
      "    <Layer Enabled=\"1\" InputType=\"SpeedMPH\"/>\n"
      "  </DriverCam>\n"
      "  <Hood NumLayers=\"47\">\n"
      "    <Layer Enabled=\"1\" InputType=\"SpeedMPH\"/>\n"
      "  </Hood>\n"
      "  <BumperHigh NumLayers=\"46\">\n"
      "    <Layer Enabled=\"1\" InputType=\"SpeedMPH\"/>\n"
      "  </BumperHigh>\n"
      "</CameraPhysics>\n");
}

void TestXmlPatching() {
  std::string out, err;
  // Base with CRLF.
  const std::string base_xml = MakeSyntheticXml(false, "\r\n");
  assert(PatchCameraPhysicsXml(base_xml, false, out, err));
  assert(out.find("pinyon-add") == std::string::npos);
  assert(out.find("<FollowCam NumLayers=\"78\">") != std::string::npos);
  assert(out.find("<FollowCam2 NumLayers=\"73\">") != std::string::npos);
  assert(out.find("<DriverCam NumLayers=\"64\">") != std::string::npos);
  assert(out.find("<Hood NumLayers=\"60\">") != std::string::npos);
  assert(out.find("<BumperHigh NumLayers=\"50\">") != std::string::npos);
  // No head-tracking tags (groups 5..10 -> 0.0429+).
  assert(out.find(".042900") == std::string::npos);
  assert(out.find(".043100") == std::string::npos);
  assert(out.find("\r\n") != std::string::npos);

  // TU4 with LF.
  const std::string tu4_xml = MakeSyntheticXml(true, "\n");
  assert(PatchCameraPhysicsXml(tu4_xml, true, out, err));
  assert(out.find("<FollowCam NumLayers=\"84\">") != std::string::npos);
  assert(out.find("<FollowCam2 NumLayers=\"79\">") != std::string::npos);
  assert(out.find("<DriverCam NumLayers=\"64\">") != std::string::npos);
  assert(out.find("\r\n") == std::string::npos);

  // Wrong version count must fail.
  assert(!PatchCameraPhysicsXml(base_xml, true, out, err));
  assert(err.find("NumLayers=74") != std::string::npos);
  assert(!PatchCameraPhysicsXml(tu4_xml, false, out, err));
  assert(err.find("NumLayers=80") != std::string::npos);

  // Missing element must fail.
  std::string missing = base_xml;
  missing.replace(missing.find("<Hood"), 5, "<Other");
  assert(!PatchCameraPhysicsXml(missing, false, out, err));

  // Duplicate element must fail.
  std::string dup = base_xml + "<Hood NumLayers=\"47\"></Hood>";
  assert(!PatchCameraPhysicsXml(dup, false, out, err));

  std::cout << "PASS: TestXmlPatching\n";
}

void TestZipRebuildAndManifest() {
  const std::string body1 = "first-member-bytes-keep-verbatim";
  const std::string body2 = "fake-lzx-payload";
  const std::string body3 = "third-member-after-shift";
  const std::string replacement = "new-uncompressed-camera-physics-xml-longer-than-before";

  std::string archive;
  std::string central;
  auto append_member = [&](std::string_view name, uint16_t flags, uint16_t method,
                           std::string_view body) {
    const uint32_t local_off = static_cast<uint32_t>(archive.size());
    const uint32_t crc = Crc32(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(body.data()), body.size()));
    auto lh = MakeLocalHeader(name, flags, method, crc,
                              static_cast<uint32_t>(body.size()),
                              static_cast<uint32_t>(body.size()));
    const uint32_t data_off = local_off + static_cast<uint32_t>(lh.size());
    archive.append(reinterpret_cast<const char*>(lh.data()), lh.size());
    archive.append(body.data(), body.size());
    auto ch = MakeCentralHeader(name, flags, method, crc,
                                static_cast<uint32_t>(body.size()),
                                static_cast<uint32_t>(body.size()), local_off, data_off);
    central.append(reinterpret_cast<const char*>(ch.data()), ch.size());
  };

  append_member("first.xml", 0, kMethodStored, body1);
  append_member("CameraPhysics.xml", kFlagDataDescriptor, kMethodXmem, body2);
  append_member("third.xml", 0, kMethodStored, body3);

  const uint32_t orig_dirstart = static_cast<uint32_t>(archive.size());
  const uint32_t orig_central_size = static_cast<uint32_t>(central.size());
  archive.append(central);
  uint8_t eocd[kEndRecordSize]{};
  WriteLe32(eocd, kEndSignature);
  WriteLe16(eocd + 8, 3);
  WriteLe16(eocd + 10, 3);
  WriteLe32(eocd + 12, orig_central_size);
  WriteLe32(eocd + 16, orig_dirstart);
  archive.append(reinterpret_cast<const char*>(eocd), kEndRecordSize);

  const std::string manifest =
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n"
      "<ZipFiles>\r\n"
      "<Zip version=\"1\" path=\"game:\\media\\other.zip\" priority=\"50\" dirstart=\"1\" dirsize=\"2\" direntries=\"3\" />\r\n"
      "<Zip version=\"1\" path=\"game:\\media\\camera.zip\" priority=\"95\" dirstart=\"" +
      std::to_string(orig_dirstart) + "\" dirsize=\"" +
      std::to_string(orig_central_size + kEndRecordSize) + "\" direntries=\"3\" />\r\n"
      "</ZipFiles>\r\n";

  std::istringstream in(archive, std::ios::binary);
  ZipStats in_stats{};
  std::string err;
  assert(FindEndRecord(in, archive.size(), in_stats, err));
  assert(CheckManifestMatch(manifest, "media/camera.zip", in_stats, err));

  std::string bad_manifest = manifest;
  bad_manifest.replace(bad_manifest.find("direntries=\"3\""), 14, "direntries=\"9\"");
  assert(CheckManifestMatch(bad_manifest, "media/camera.zip", in_stats, err));  // other.zip
  bad_manifest.replace(bad_manifest.rfind("direntries=\"3\""), 14, "direntries=\"9\"");
  assert(!CheckManifestMatch(bad_manifest, "media/camera.zip", in_stats, err));

  std::ostringstream out(std::ios::binary);
  ZipStats out_stats{};
  assert(RebuildZipStream(
      in, archive.size(), "cameraphysics.xml",
      std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(replacement.data()),
                               replacement.size()),
      out, out_stats, err));
  const std::string rebuilt = out.str();
  assert(out_stats.direntries == 3);
  assert(out_stats.dirstart + out_stats.dirsize == rebuilt.size());

  // Re-read rebuilt central directory and check every record.
  std::istringstream rin(rebuilt, std::ios::binary);
  ZipStats check_stats{};
  std::vector<uint8_t> dir_bytes;
  std::vector<CentralRecordInfo> records;
  assert(ReadCentralDirectory(rin, rebuilt.size(), check_stats, dir_bytes, records, err));
  assert(records.size() == 3);

  auto verify_member = [&](size_t idx, std::string_view expected_body, uint16_t expected_method) {
    const auto& r = records[idx];
    assert(r.method == expected_method);
    assert(r.compressed_size == expected_body.size());
    assert(r.uncompressed_size == expected_body.size());
    const uint32_t expected_crc = Crc32(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(expected_body.data()), expected_body.size()));
    assert(r.crc == expected_crc);
    const uint32_t local_name = ReadLe16(reinterpret_cast<const uint8_t*>(rebuilt.data() + r.local_offset + 26));
    const uint32_t local_extra = ReadLe16(reinterpret_cast<const uint8_t*>(rebuilt.data() + r.local_offset + 28));
    const uint32_t data_off = r.local_offset + static_cast<uint32_t>(kLocalHeaderSize) + local_name + local_extra;
    assert(ReadDataOffsetExtra(r.raw) == data_off);
    assert(rebuilt.compare(data_off, expected_body.size(), expected_body) == 0);
  };
  verify_member(0, body1, kMethodStored);
  verify_member(1, replacement, kMethodStored);
  assert((ReadLe16(records[1].raw.data() + 8) & kFlagDataDescriptor) == 0);
  verify_member(2, body3, kMethodStored);

  // Manifest update touches only camera.zip.
  std::string new_manifest;
  assert(UpdateManifest(manifest, "media/camera.zip", out_stats, new_manifest, err));
  assert(new_manifest.find("path=\"game:\\media\\other.zip\" priority=\"50\" dirstart=\"1\"") !=
         std::string::npos);
  assert(CheckManifestMatch(new_manifest, "media/camera.zip", out_stats, err));

  // Stamp determinism.
  const std::string s1 = FormatStamp(100, 0x123456789ABCDEF0ull);
  const std::string s2 = FormatStamp(100, 0x123456789ABCDEF0ull);
  const std::string s3 = FormatStamp(101, 0x123456789ABCDEF0ull);
  assert(s1 == s2 && s1 != s3);

  std::cout << "PASS: TestZipRebuildAndManifest\n";
}

#ifdef FH1_CAMARA_TEST_REAL
int RunReal(int argc, char** argv) {
  if (argc < 6) {
    std::cerr << "usage: --real <in_zip> <member> <tu4:0|1> <out_zip> [in_manifest out_manifest [out_xml]]\n";
    return 2;
  }
  const std::filesystem::path in_zip = argv[2];
  const std::string member = argv[3];
  const bool is_tu4 = (std::string_view(argv[4]) == "1");
  const std::filesystem::path out_zip = argv[5];
  const bool has_manifest = argc >= 8 && std::string_view(argv[6]) != "-";
  const std::filesystem::path in_manifest = has_manifest ? argv[6] : "";
  const std::filesystem::path out_manifest = has_manifest ? argv[7] : "";
  const std::filesystem::path out_xml_path = argc >= 9 ? argv[8] : "";

  auto arch = pinyon_shift::hostui::Fh1Archive::Open(in_zip);
  if (!arch) {
    std::cerr << "Fh1Archive::Open failed on input\n";
    return 1;
  }
  auto xml_opt = arch->Read(member);
  if (!xml_opt) {
    std::cerr << "Fh1Archive::Read failed for " << member << "\n";
    return 1;
  }
  std::string patched_xml, err;
  if (!PatchCameraPhysicsXml(
          std::string_view(reinterpret_cast<const char*>(xml_opt->data()), xml_opt->size()),
          is_tu4, patched_xml, err)) {
    std::cerr << "PatchCameraPhysicsXml failed: " << err << "\n";
    return 1;
  }
  if (!out_xml_path.empty()) {
    std::ofstream xf(out_xml_path, std::ios::binary | std::ios::trunc);
    xf.write(patched_xml.data(), static_cast<std::streamsize>(patched_xml.size()));
  }

  const uint64_t in_size = std::filesystem::file_size(in_zip);
  std::ifstream in_stream(in_zip, std::ios::binary);
  ZipStats in_stats{};
  if (!FindEndRecord(in_stream, in_size, in_stats, err)) {
    std::cerr << "FindEndRecord failed: " << err << "\n";
    return 1;
  }

  std::string manifest_text;
  bool has_bom = false;
  if (has_manifest) {
    std::ifstream mf(in_manifest, std::ios::binary);
    manifest_text.assign((std::istreambuf_iterator<char>(mf)), std::istreambuf_iterator<char>());
    has_bom = manifest_text.size() >= 3 &&
              uint8_t(manifest_text[0]) == 0xEF &&
              uint8_t(manifest_text[1]) == 0xBB &&
              uint8_t(manifest_text[2]) == 0xBF;
    if (has_bom) manifest_text.erase(0, 3);
    if (!CheckManifestMatch(manifest_text, "media/camera.zip", in_stats, err)) {
      std::cerr << "CheckManifestMatch failed: " << err << "\n";
      return 1;
    }
  }

  ZipStats out_stats{};
  {
    std::ofstream out_stream(out_zip, std::ios::binary | std::ios::trunc);
    if (!RebuildZipStream(
            in_stream, in_size, member,
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(patched_xml.data()),
                                     patched_xml.size()),
            out_stream, out_stats, err)) {
      std::cerr << "RebuildZipStream failed: " << err << "\n";
      return 1;
    }
  }

  if (has_manifest) {
    std::string new_manifest;
    if (!UpdateManifest(manifest_text, "media/camera.zip", out_stats, new_manifest, err)) {
      std::cerr << "UpdateManifest failed: " << err << "\n";
      return 1;
    }
    std::ofstream omf(out_manifest, std::ios::binary | std::ios::trunc);
    if (has_bom) omf.write("\xEF\xBB\xBF", 3);
    omf.write(new_manifest.data(), static_cast<std::streamsize>(new_manifest.size()));
  }

  // Reopen with Fh1Archive and read back the patched member.
  auto rebuilt_arch = pinyon_shift::hostui::Fh1Archive::Open(out_zip);
  if (!rebuilt_arch || rebuilt_arch->member_count() != arch->member_count()) {
    std::cerr << "Fh1Archive::Open failed on rebuilt archive\n";
    return 1;
  }
  auto read_back = rebuilt_arch->Read(member);
  if (!read_back || read_back->size() != patched_xml.size() ||
      std::memcmp(read_back->data(), patched_xml.data(), patched_xml.size()) != 0) {
    std::cerr << "Fh1Archive::Read mismatch on rebuilt member\n";
    return 1;
  }
  std::cout << "PASS: real " << (is_tu4 ? "TU4" : "base")
            << " members=" << rebuilt_arch->member_count()
            << " orig_xml=" << xml_opt->size()
            << " patched_xml=" << patched_xml.size()
            << " dirstart=" << out_stats.dirstart
            << " dirsize=" << out_stats.dirsize
            << " direntries=" << out_stats.direntries << "\n";
  return 0;
}
#endif

}  // namespace

int main(int argc, char** argv) {
#ifdef FH1_CAMARA_TEST_REAL
  if (argc >= 2 && std::string_view(argv[1]) == "--real") {
    return RunReal(argc, argv);
  }
#endif
  (void)argc;
  (void)argv;
  TestXmlPatching();
  TestZipRebuildAndManifest();
  return 0;
}
