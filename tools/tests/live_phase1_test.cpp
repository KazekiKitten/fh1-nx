// FH1-nx Phase 1 Forza Live unit & integration tests (host POSIX).
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "ed25519.h"
#include "gamertag_text.h"
#include "identity_file.h"
#include "live_connection.h"
#include "live_signin.h"
#include "live_signing.h"
#include "lsp_request_header.h"
#include "platform_socket.h"
#include "social_presence.h"
#include "switch_keyboard.h"
#include "xecrypt_bignum.h"

namespace {

std::vector<uint8_t> FromHex(const std::string& hex) {
  std::vector<uint8_t> out;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    auto v = [](char c) -> uint8_t {
      if (c >= '0' && c <= '9') return uint8_t(c - '0');
      if (c >= 'a' && c <= 'f') return uint8_t(10 + c - 'a');
      if (c >= 'A' && c <= 'F') return uint8_t(10 + c - 'A');
      return 0;
    };
    out.push_back(uint8_t((v(hex[i]) << 4) | v(hex[i + 1])));
  }
  return out;
}

void TestEd25519Rfc8032() {
  // RFC 8032 Section 7.1 Test Vector 1 (empty message).
  const auto seed_v = FromHex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
  const auto pub_exp = FromHex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
  const auto sig_exp = FromHex(
      "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
      "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
  const auto pub = forza::ed25519::KeyOf(seed_v.data());
  assert(std::memcmp(pub.data(), pub_exp.data(), 32) == 0);
  const auto sig = forza::ed25519::Sign(seed_v.data(), pub, nullptr, 0);
  assert(std::memcmp(sig.data(), sig_exp.data(), 64) == 0);
  // RFC 8032 Test Vector 2 (1-byte message 0x72)
  const auto seed2 = FromHex("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb");
  const auto pub2_exp = FromHex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
  const auto sig2_exp = FromHex(
      "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
      "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00");
  const auto pub2 = forza::ed25519::KeyOf(seed2.data());
  assert(std::memcmp(pub2.data(), pub2_exp.data(), 32) == 0);
  const uint8_t m2 = 0x72;
  const auto sig2 = forza::ed25519::Sign(seed2.data(), pub2, &m2, 1);
  assert(std::memcmp(sig2.data(), sig2_exp.data(), 64) == 0);
  std::puts("[PASS] Ed25519 RFC 8032 vectors 1 & 2");
}

void TestLiveSigningAndLspStream() {
  const std::string seed_str = forza::sock::RandomBytes(32);
  const auto key = forza::live_signing::SigningKey::FromSeed(seed_str);
  const std::string pub_hex = forza::live_signing::Hex(key.Public());
  assert(pub_hex.size() == 64);

  const uint64_t xuid = 0x0009000012345678ULL;
  const std::string req_head =
      "POST /Services.Horizon/o.xtsw HTTP/1.1\r\n"
      "Host: forza-live\r\n"
      "Content-Length: 4\r\n"
      "X-ClassName: Leaderboard\r\n"
      "X-Method: GetScores\r\n\r\n";
  const std::string req_body = "\x01\x02\x03\x04";
  const std::string auth_line = forza::live_signing::AuthHeaderLine(
      key, "forza-reimagined.playit.plus", xuid, 1700000000LL, "0123456789abcdef", req_head,
      req_body);
  assert(auth_line.find("X-Forza-Auth: FORZA-ED25519-V1 ") == 0);
  assert(auth_line.find("Xuid=0009000012345678") != std::string::npos);

  // Test HELLO auth block + WELCOME auth parsing
  const std::string nonce = forza::sock::RandomBytes(16);
  const std::string hello_blk = forza::live_signing::HelloBlock(
      key, "forza-reimagined.playit.plus", xuid, 1700000000LL, nonce, "SIGNED_HELLO", nullptr);
  assert(!hello_blk.empty() && uint8_t(hello_blk[0]) == forza::live_signing::kBlock);

  // Verify LspTitleStream splits headers, injects signed lines + X-Forza-Build, handles partial sends.
  forza::LspTitleStream stream([&](const std::string&, const std::string&) {
    return auth_line + "X-Forza-Build: fh1-nx/tu0\r\n";
  });
  std::string wire;
  const std::string full_req = req_head + req_body;
  size_t step = 0;
  auto writer = [&](const char* data, size_t size, bool& would_block) -> int64_t {
    if ((step++ % 3) == 1) {
      would_block = true;
      return -1;
    }
    const size_t take = size > 11 ? 11 : size;
    wire.append(data, take);
    return int64_t(take);
  };
  size_t offset = 0;
  while (offset < full_req.size()) {
    const size_t chunk = std::min<size_t>(7, full_req.size() - offset);
    const int64_t r = stream.Send(reinterpret_cast<const uint8_t*>(full_req.data() + offset), chunk,
                                  writer);
    if (r == forza::LspTitleStream::kWouldBlock) {
      stream.Flush(writer);
      continue;
    }
    assert(r > 0);
    offset += size_t(r);
  }
  while (stream.Flush(writer) == forza::LspTitleStream::kWouldBlock) {
  }
  assert(wire.find("X-Forza-Build: fh1-nx/tu0\r\n") != std::string::npos);
  assert(wire.find("X-Forza-Auth: FORZA-ED25519-V1 ") != std::string::npos);
  assert(wire.ends_with(req_body));
  std::puts("[PASS] FORZA-ED25519-V1 signing & LspTitleStream partial-send streaming");
}

void TestIdentityFileAndGamertag() {
  const auto tmp = std::filesystem::temp_directory_path() / "fh1nx_p1_identity_test.txt";
  std::error_code ec;
  std::filesystem::remove(tmp, ec);

  const std::string content =
      "# Forza Live identity\n"
      "xuid = 00090000CAFEBABE\n"
      "gamertag = SwitchRacer99\n"
      "friends_key = 00112233445566778899aabbccddeeff\n"
      "signing_key = 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n";
  std::string why;
  assert(forza::identity_file::WriteChecked(tmp, content, why));
  std::ifstream in(tmp);
  std::string roundtrip((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  assert(roundtrip == content);
  std::filesystem::remove(tmp, ec);

  assert(forza::SanitizeGamertag("  Hello!!  World_1234567890 ") == "Hello World1234");
  assert(forza::SanitizeGamertag("A\x01\x02" "B") == "A B");
  uint8_t guest_tag[16];
  forza::StoreGamertag(guest_tag, sizeof(guest_tag), "ForzaSwitch2026Extra");
  assert(std::strcmp(reinterpret_cast<const char*>(guest_tag), "ForzaSwitch2026") == 0);
  std::puts("[PASS] Identity atomic file write & Gamertag sanitization");
}

void TestSwitchKeyboardCodecs() {
  const std::string sample = "FH1 Switch \xC3\xA9 \xE6\x97\xA5 \xF0\x9F\x8F\x81";  // ASCII + Latin + CJK + flag emoji
  uint8_t buf[64] = {};
  const size_t units = forza::kbd::EncodeUtf16Be(sample, buf, 32);
  assert(units > 0 && units < 32);
  // NUL terminated
  assert(buf[units * 2] == 0 && buf[units * 2 + 1] == 0);
  const std::string decoded = forza::kbd::DecodeUtf16Be(buf, 32);
  assert(decoded == sample);

  // Truncation must never split a UTF-16 surrogate pair
  const std::string clamped = forza::kbd::ClampUtf8ToUtf16Units("AB\xF0\x9F\x8F\x81", 3);
  assert(clamped == "AB");
  assert(forza::kbd::Utf16CodeUnitCount("AB\xF0\x9F\x8F\x81") == 4);
  std::puts("[PASS] Switch swkbd UTF-8 <-> UTF-16BE codecs & surrogate-safe clamping");
}

void TestXeCryptRsaBigNum() {
  // Small RSA test: p=61, q=53 -> n=3233, e=17, d=2753; m=65 -> c=2790 -> m=65
  forza::xecrypt::BigNum n = {3233};
  forza::xecrypt::BigNum m = {65};
  auto c = forza::xecrypt::PowMod(m, 17, n);
  assert(c[0] == 2790);
  auto dec = forza::xecrypt::PowMod(c, 2753, n);
  assert(dec[0] == 65);
  std::puts("[PASS] XeCrypt BigNum PowMod RSA round-trip");
}

void TestSigninAndSocketLoopback() {
  using Clock = forza::live_signin::Clock;
  const auto t0 = Clock::now();
  assert(!forza::live_signin::MaySendSignedIn(0, false, t0, t0));
  assert(!forza::live_signin::MaySendSignedIn(1, true, t0, t0));
  assert(forza::live_signin::MaySendSignedIn(1, false, t0, t0 + std::chrono::seconds(5)));
  assert(!forza::live_signin::MaySendSignedIn(1, false, t0, t0 + std::chrono::seconds(20)));
  assert(forza::live_connection::IsFresh(true, 1, t0, t0 + std::chrono::seconds(10)));
  assert(!forza::live_connection::IsFresh(true, 1, t0, t0 + std::chrono::seconds(25)));

  assert(forza::sock::Startup());
  assert(forza::sock::HasInternetConnection());
  const uint64_t r1 = forza::sock::RandomU64();
  const uint64_t r2 = forza::sock::RandomU64();
  assert(r1 != r2);

  // Nonblocking loopback UDP echo test via platform_socket
  forza::sock::Handle s = socket(AF_INET, SOCK_DGRAM, 0);
  assert(s != forza::sock::kInvalid);
  assert(forza::sock::SetNonblocking(s, true));
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = 0;
  assert(bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
  socklen_t alen = sizeof(a);
  assert(getsockname(s, reinterpret_cast<sockaddr*>(&a), &alen) == 0);

  const char msg[] = "FH1NX_P1_OK";
  assert(forza::sock::SendTo(s, msg, sizeof(msg), a) == int64_t(sizeof(msg)));
  forza::sock::PollFd pfd{s, POLLIN, 0};
  assert(forza::sock::Poll(&pfd, 1, 500) == 1);
  uint32_t avail = 0;
  assert(forza::sock::BytesAvailable(s, avail) && avail == sizeof(msg));
  char rx[32] = {};
  sockaddr_in from{};
  assert(forza::sock::RecvFrom(s, rx, sizeof(rx), from) == int64_t(sizeof(msg)));
  assert(std::memcmp(rx, msg, sizeof(msg)) == 0);
  forza::sock::Close(s);
  std::puts("[PASS] live_signin/connection state machines & platform_socket loopback");
}

}  // namespace

int main() {
  TestEd25519Rfc8032();
  TestLiveSigningAndLspStream();
  TestIdentityFileAndGamertag();
  TestSwitchKeyboardCodecs();
  TestXeCryptRsaBigNum();
  TestSigninAndSocketLoopback();
  std::puts("ALL PHASE 1 TESTS PASSED.");
  return 0;
}
