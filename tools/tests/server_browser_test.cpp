// Host unit test for Ed25519 verification + Forza Live Server Browser core (server_browser_core.h).
#include "ed25519.h"
#include "server_browser_core.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

int g_failed = 0;

#define CHECK(cond)                                                                         \
  do {                                                                                      \
    if (!(cond)) {                                                                          \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                  \
      ++g_failed;                                                                           \
    }                                                                                       \
  } while (0)

std::string ToHex(const uint8_t* p, size_t n) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  out.reserve(n * 2);
  for (size_t i = 0; i < n; ++i) {
    out.push_back(kDigits[p[i] >> 4]);
    out.push_back(kDigits[p[i] & 0xF]);
  }
  return out;
}

std::string EscapeJsonString(const std::string& raw) {
  std::string out;
  for (char c : raw) {
    if (c == '\\' || c == '"') {
      out.push_back('\\');
      out.push_back(c);
    } else if (c == '\n') {
      out += "\\n";
    } else {
      out.push_back(c);
    }
  }
  return out;
}

void TestEd25519Verify() {
  // RFC 8032 section 7.1 test vector 1 (empty message)
  uint8_t seed[32] = {0x9d, 0x61, 0xb1, 0x9d, 0xef, 0xfd, 0x5a, 0x60, 0xba, 0x84, 0x4a,
                      0xf4, 0x92, 0xec, 0x2c, 0xc4, 0x44, 0x49, 0xc5, 0x69, 0x7b, 0x32,
                      0x69, 0x19, 0x70, 0x3b, 0xac, 0x03, 0x1c, 0xae, 0x7f, 0x60};
  const auto pk = forza::ed25519::KeyOf(seed);
  const auto sig = forza::ed25519::Sign(seed, pk, "", 0);
  CHECK(forza::ed25519::Verify(pk, "", 0, sig));

  // Non-empty message
  const std::string msg = "FORZA-SERVERS-V1\n{\"expires\":2000000000,\"servers\":[]}";
  const auto sig2 = forza::ed25519::Sign(seed, pk, msg);
  CHECK(forza::ed25519::Verify(pk, msg, sig2));

  // Tampered message must fail
  std::string tampered = msg;
  tampered.back() = ' ';
  CHECK(!forza::ed25519::Verify(pk, tampered, sig2));

  // Tampered signature must fail
  auto bad_sig = sig2;
  bad_sig[0] ^= 0x01;
  CHECK(!forza::ed25519::Verify(pk, msg, bad_sig));

  // Non-canonical S >= L must fail
  auto non_canon_s = sig2;
  std::memset(non_canon_s.data() + 32, 0xFF, 32);
  CHECK(!forza::ed25519::Verify(pk, msg, non_canon_s));

  // Non-canonical public key y >= p must fail
  forza::ed25519::PublicKey bad_pk;
  bad_pk.fill(0xFF);
  bad_pk[31] = 0x7F;
  bad_pk[0] = 0xED;  // exactly p = 2^255 - 19
  CHECK(!forza::ed25519::Verify(bad_pk, msg, sig2));
}

void TestEndpointAndNormalize() {
  using namespace forza::server_browser;
  HttpEndpoint ep;
  CHECK(ParseEndpoint("Forza-ReImagined.Playit.Plus:56677", ep));
  CHECK(ep.host == "forza-reimagined.playit.plus");
  CHECK(ep.udp_port == 56677);
  CHECK(ep.http_port == 56678);

  CHECK(ParseEndpoint("192.168.1.50", ep));
  CHECK(ep.host == "192.168.1.50");
  CHECK(ep.udp_port == 21200);
  CHECK(ep.http_port == 21201);

  CHECK(NormalizeAddress("  Example.ORG:21200  ") == "example.org:21200");
  CHECK(NormalizeAddress("http://example.org:21200").empty());
  CHECK(NormalizeAddress("example.org:65535").empty());  // http port would overflow uint16
  CHECK(NormalizeAddress("example.org:0").empty());
  CHECK(NormalizeAddress("bad host:21200").empty());
  CHECK(NormalizeAddress("").empty());
}

void TestSignedServerList() {
  using namespace forza::server_browser;
  uint8_t seed[32];
  for (int i = 0; i < 32; ++i) seed[i] = uint8_t(0x10 + i);
  const auto pk = forza::ed25519::KeyOf(seed);
  const std::string pk_hex = ToHex(pk.data(), pk.size());

  const std::string inner =
      "{\"expires\":2000000000,\"servers\":["
      "{\"name\":\"Forza Live Official\",\"address\":\"forza-reimagined.playit.plus:56677\","
      "\"region\":\"US\",\"verified\":true,\"main\":true,\"id\":\"main\"},"
      "{\"name\":\"EU Drift Hub\",\"address\":\"eu.example.org:21200\","
      "\"region\":\"EU\",\"contact\":\"discord.gg/test\",\"verified\":true,\"id\":\"eu1\"},"
      "{\"name\":\"Duplicate\",\"address\":\"EU.EXAMPLE.ORG:21200\"}"
      "]}";
  const auto sig = forza::ed25519::Sign(seed, pk, std::string(kListTag) + inner);
  const std::string doc = "{\"format\":\"forza-live-servers-1\",\"list\":\"" +
                          EscapeJsonString(inner) + "\",\"signature\":\"" +
                          ToHex(sig.data(), sig.size()) + "\"}";

  std::vector<ServerEntry> servers;
  std::string err;
  CHECK(ParseSignedServerList(doc, pk_hex, 1900000000.0, servers, err));
  CHECK(err.empty());
  CHECK(servers.size() == 2);
  CHECK(servers[0].kind == ServerKind::kMain);
  CHECK(servers[0].name == "Forza Live Official");
  CHECK(servers[1].kind == ServerKind::kListed);
  CHECK(servers[1].address == "eu.example.org:21200");
  CHECK(servers[1].region == "EU");
  CHECK(servers[1].verified);

  // Expired list must fail when clock is valid
  CHECK(!ParseSignedServerList(doc, pk_hex, 2100000000.0, servers, err));
  CHECK(err == "LIST EXPIRED (CHECK CLOCK)");

  // Unset console clock (< 2020-01-01) skips expiry check
  CHECK(ParseSignedServerList(doc, pk_hex, 0.0, servers, err));

  // Wrong public key must fail
  auto other_pk = pk;
  other_pk[0] ^= 0xFF;
  CHECK(!ParseSignedServerList(doc, ToHex(other_pk.data(), other_pk.size()), 1900000000.0, servers,
                               err));
}

void TestStatusAndHttpAndMerge() {
  using namespace forza::server_browser;
  int players = -1;
  std::string err;
  CHECK(ParseStatusJson("{\"server\":\"forza-live\",\"players\":14,\"version\":2}", players, err));
  CHECK(players == 14);
  CHECK(ParseStatusJson("{\"server\":\"forza-live\"}", players, err));
  CHECK(players == -1);
  CHECK(!ParseStatusJson("{\"server\":\"other\",\"players\":3}", players, err));

  int http_status = 0;
  std::string body;
  const std::string chunked =
      "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
      "1b\r\n{\"server\":\"forza-live\",\"pl\r\n"
      "a\r\nayers\":7}\n\r\n"
      "0\r\n\r\n";
  CHECK(ParseHttpResponse(chunked, http_status, body));
  CHECK(http_status == 200);
  CHECK(ParseStatusJson(body, players, err));
  CHECK(players == 7);

  // Saved list & merging
  const auto saved = ParseSavedList("192.168.1.50:21200, forza-reimagined.playit.plus:56677, "
                                    "192.168.1.50:21200, bad host, lan.local");
  CHECK(saved.size() == 2);
  CHECK(saved[0] == "192.168.1.50:21200");
  CHECK(saved[1] == "lan.local");
  CHECK(FormatSavedList(saved) == "192.168.1.50:21200,lan.local");

  const auto merged = MergeEntries({}, saved, "custom.active.org:21200");
  CHECK(merged.size() == 4);
  CHECK(merged[0].kind == ServerKind::kMain);
  CHECK(merged[0].address == kPublicServer);
  CHECK(merged[1].address == "192.168.1.50:21200");
  CHECK(merged[2].address == "lan.local");
  CHECK(merged[3].address == "custom.active.org:21200");
}

}  // namespace

int main() {
  TestEd25519Verify();
  TestEndpointAndNormalize();
  TestSignedServerList();
  TestStatusAndHttpAndMerge();
  if (g_failed == 0) {
    std::printf("PASS server_browser_test\n");
    return 0;
  }
  std::fprintf(stderr, "FAILED %d checks\n", g_failed);
  return 1;
}
