// Host-side pure-logic unit test for FH1-nx DLC & Title Update 4 core helpers (app/src/fh1_dlc_core.h).
// Tests catalog lookup, corrupt Rally dump detection, TU4 file hashes, hidden-DLC CSV serialization,
// and exact 332-byte XCONTENT_AGGREGATE_DATA + LE license_mask .header layout.
//
// Build on host when desired:
//   g++ -std=c++23 -Iapp/src tools/tests/dlc_manager_test.cpp -o out/dlc_manager_test && ./out/dlc_manager_test

#include "fh1_dlc_core.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

void TestCatalogAndCorruptGuards() {
  using namespace fh1nx::dlc;

  assert(kKnownDlcCatalog.size() == 21);

  const auto* club = FindKnownByPackageId("ee8ecc936e550ae8c52031f6968068d2273165584d");
  assert(club != nullptr);
  assert(club->requires_tu4 == true);
  assert(std::string(club->display_name) == "1000 Club Expansion Pack");

  const auto* rally = FindKnownByContentId("6F6992766050D818245ADD408031E280FB5F4E63");
  assert(rally != nullptr);
  assert(rally->requires_tu4 == false);
  assert(std::string(rally->package_id) == "6F6992766050D818245ADD408031E280FB5F4E634D");

  // January Recaro has a 41-char package_id ("...3F4"); CanonicalPackageId must resolve it via content_id.
  assert(CanonicalPackageId("dfca0f246444beb5f96e33802b0c3d082b25003f") ==
         "DFCA0F246444BEB5F96E33802B0C3D082B25003F4");

  // Unknown 40-hex content ID appends "4D".
  assert(CanonicalPackageId("0123456789abcdef0123456789abcdef01234567") ==
         "0123456789ABCDEF0123456789ABCDEF012345674D");

  // Known corrupt Rally dump MUST be flagged (case-insensitive).
  assert(IsKnownCorruptRallySha256(
      "AA7BD510649F5441AA8E626E8D20CCCB6D0DBC99BD9B8834DEE8C9DF993D9497"));
  assert(IsKnownCorruptRallySha256(
      "aa7bd510649f5441aa8e626e8d20cccb6d0dbc99bd9b8834dee8c9df993d9497"));
  assert(!IsKnownCorruptRallySha256(
      "CC49029A819EB83C75DA1D188D15CEBDF1CEBE9899B9B5B449D6DF982DCE9112"));

  assert(kTu4Files.size() == 4);
  assert(std::string(kTu4Files[0].guest_path) == "default.xexp");
  assert(std::string(kTu4Files[1].guest_path) == "media.zip");
  assert(std::string(kTu4Files[2].guest_path) == "SpeechFacade_default.xexp");
  assert(std::string(kTu4Files[3].guest_path) == "XMediaFacade_default.xexp");
}

void TestHiddenCsvRoundTrip() {
  using namespace fh1nx::dlc;

  const auto parsed = ParseHiddenDlcList("  abc123 , DEF456,, abc123 , 6f699276 ");
  assert(parsed.size() == 3);
  assert(parsed[0] == "ABC123");
  assert(parsed[1] == "DEF456");
  assert(parsed[2] == "6F699276");

  assert(IsPackageHidden(parsed, "def456"));
  assert(!IsPackageHidden(parsed, "UNKNOWN"));

  const auto toggled_off = SetPackageHidden(parsed, "def456", false);
  assert(FormatHiddenDlcList(toggled_off) == "ABC123,6F699276");

  const auto toggled_on = SetPackageHidden(toggled_off, "newpack", true);
  assert(FormatHiddenDlcList(toggled_on) == "ABC123,6F699276,NEWPACK");

  assert(ParseHiddenDlcList("").empty());
  assert(FormatHiddenDlcList({}).empty());
}

void TestContentHeaderBinaryLayout() {
  using namespace fh1nx::dlc;

  static_assert(kAggregateDataSize == 0x148);
  static_assert(kContentHeaderWithLicenseSize == 0x14C);

  const std::string pkg_id = "6F6992766050D818245ADD408031E280FB5F4E634D";
  const auto bytes = SerializeContentHeader(pkg_id, u"Rally Expansion Pack", 0x00000001u);
  assert(bytes.size() == 0x14C);
  assert(ReadBe32(bytes.data() + 0x000) == kDummyDeviceIdHdd);
  assert(ReadBe32(bytes.data() + 0x004) == kContentTypeMarketplace);
  // Display name UTF-16BE at 0x008 ('R' = 0x0052)
  assert(bytes[0x008] == 0x00 && bytes[0x009] == 'R');
  // Struct alignment padding 0x134..0x137 is zero
  assert(ReadBe32(bytes.data() + 0x134) == 0u);
  // title_id BE at 0x140
  assert(ReadBe32(bytes.data() + 0x140) == kFh1TitleId);
  // license_mask LE at 0x148
  assert(ReadLe32(bytes.data() + 0x148) == 0x00000001u);

  const auto decoded = ParseContentHeader(bytes.data(), bytes.size());
  assert(decoded.has_value());
  assert(decoded->device_id == kDummyDeviceIdHdd);
  assert(decoded->content_type == kContentTypeMarketplace);
  assert(decoded->display_name == "Rally Expansion Pack");
  assert(decoded->file_name == pkg_id);
  assert(decoded->title_id == kFh1TitleId);
  assert(decoded->license_mask == 0x00000001u);

  // Without license mask, serialized size is 0x148.
  const auto no_lic = SerializeContentHeader(pkg_id, u"Rally Expansion Pack", 0u);
  assert(no_lic.size() == 0x148);
  const auto decoded2 = ParseContentHeader(no_lic.data(), no_lic.size());
  assert(decoded2.has_value());
  assert(decoded2->license_mask == 0u);
}

}  // namespace

int main() {
  TestCatalogAndCorruptGuards();
  TestHiddenCsvRoundTrip();
  TestContentHeaderBinaryLayout();
  std::puts("dlc_manager_test: ALL PASSED");
  return 0;
}
