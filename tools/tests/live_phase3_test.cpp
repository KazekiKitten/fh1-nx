// FH1-nx: Phase 3 host unit & integration test suite.
// Verifies Horizon World session classification, ambient leaderboard bounds, native Head-to-Head
// challenge HUD mailbox & UTF-16 sanitizer, lock-free live HUD toast state, and single-draw-call
// Forza Horizon toast geometry (alone and alongside Detailed FPS overlay).

#include "../../app/src/fh1_fps_overlay_core.h"
#include "../../app/src/live/ambient_leaderboard.h"
#include "../../app/src/live/challenge_hud.h"
#include "../../app/src/live/live.h"
#include "../../app/src/live/world_session.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

int g_failed = 0;

#define CHECK(cond, msg)                                                        \
  do {                                                                          \
    if (!(cond)) {                                                              \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));    \
      ++g_failed;                                                               \
    }                                                                           \
  } while (0)

fh1::fps_overlay::AtlasMetricas MakeMockAtlas() {
  fh1::fps_overlay::AtlasMetricas atlas{};
  atlas.scale = 1.0f;
  atlas.white_u = 0.01f;
  atlas.white_v = 0.01f;
  auto fill = [](fh1::fps_overlay::FuenteHorneada& f, float adv, float h) {
    f.pixels_per_em = h;
    f.ascent = h * 0.8f;
    f.descent = h * 0.2f;
    for (int c = 32; c < 127; ++c) {
      auto& g = f.glifos[c];
      g.valido = true;
      g.advance = adv;
      if (c != ' ') {
        g.width = adv * 0.8f;
        g.height = h * 0.8f;
        g.left = 1.0f;
        g.top = -h * 0.7f;
        g.u0 = 0.1f;
        g.v0 = 0.1f;
        g.u1 = 0.2f;
        g.v1 = 0.2f;
      }
    }
  };
  fill(atlas.display, 18.0f, 30.0f);
  fill(atlas.label, 9.0f, 15.0f);
  return atlas;
}

void TestWorldSessionClassifier() {
  using forza::world_session::IsWorld;
  CHECK(IsWorld(3, 7, 7), "playlist 3 mode 7 preset 7 is Horizon World");
  CHECK(IsWorld(20, 7, 7), "playlist 20 (private) mode 7 preset 7 is Horizon World");
  CHECK(IsWorld(0, 7, 7), "invite-joined session (playlist 0) mode 7 preset 7 is Horizon World");
  CHECK(!IsWorld(1, 7, 7), "non-world playlist 1 fails closed");
  CHECK(!IsWorld(3, 5, 7), "wrong mode fails closed");
  CHECK(!IsWorld(3, 7, 2), "wrong preset fails closed");
  std::printf("[PASS] world_session::IsWorld classifier\n");
}

void TestAmbientLeaderboardBounds() {
  using namespace forza::ambient_leaderboard;
  // Normal rank
  auto s1 = StartPlace(5, 20);
  CHECK(s1.place == 5 && !s1.clamped, "in-bounds rank unchanged");
  // Unranked (position 0) with 25 rows -> place 26
  auto s2 = StartPlace(0, 25);
  CHECK(s2.place == 26 && !s2.clamped, "unranked starts at rows+1");
  // Overflow past 200-row table -> clamped to 201
  auto s3 = StartPlace(500, 500);
  CHECK(s3.place == kMaxRows + 1 && s3.clamped, "position > 200 clamped to 201");
  auto s4 = StartPlace(0, 999);
  CHECK(s4.place == kMaxRows + 1 && s4.clamped, "unranked > 200 rows clamped to 201");

  // NewPlace walk & NaN safety
  const std::vector<double> scores = {220.0, 200.0, 180.0, 150.0};
  auto score_of = [&](int32_t i) { return scores[size_t(i)]; };
  CHECK(NewPlace(5, 195.0, score_of) == 3, "195 beats 180 and 150 -> 3rd");
  CHECK(NewPlace(5, 200.0, score_of) == 3, "tie does not pass existing 200.0");
  CHECK(NewPlace(5, 250.0, score_of) == 1, "250 takes 1st");
  CHECK(NewPlace(5, std::numeric_limits<double>::quiet_NaN(), score_of) == 5,
        "NaN score stops immediately");
  std::printf("[PASS] ambient_leaderboard bounds & rank walk\n");
}

void TestChallengeHudMailboxAndUtf16() {
  using namespace forza::challenge_hud;
  Mailbox box;
  CHECK(!box.Read(1000).has_value(), "empty mailbox reads nullopt");

  box.Show("HEAD TO HEAD", "CHALLENGE DRIVER?\n10s", 5.0, 1000, Actions::kAnswer);
  auto m1 = box.Read(2000);
  CHECK(m1.has_value(), "message active before expiry");
  CHECK(m1->revision == 1, "first show bumps revision to 1");
  auto lines = NativeLines(*m1);
  CHECK(lines.headline == "CHALLENGE DRIVER?", "headline matches first line");
  CHECK(lines.caption.find("Accept") != std::string::npos &&
            lines.caption.find("Decline 10s") != std::string::npos,
        "kAnswer formats Accept/Decline caption");

  // Identical refresh extends deadline without bumping revision
  box.Show("HEAD TO HEAD", "CHALLENGE DRIVER?\n10s", 5.0, 4000, Actions::kAnswer);
  auto m2 = box.Read(8000);
  CHECK(m2.has_value() && m2->revision == 1, "identical refresh preserves revision");

  // Expired read returns nullopt
  CHECK(!box.Read(9500).has_value(), "expired message reads nullopt");

  // UTF-8 -> UTF-16 sanitizer: control chars -> space, malformed UTF-8 -> U+FFFD, surrogate pair OK
  std::string dirty = "A";
  dirty.push_back('\0');
  dirty.push_back('\x1B');
  dirty += "\xFF";          // invalid UTF-8 byte
  dirty += "\xF0\x9F\x8F\x81";  // U+1F3C1 checkered flag (surrogate pair)
  std::u16string u16 = Text(dirty, 32);
  CHECK(u16.size() == 6, "sanitized UTF-16 has expected length (A, sp, sp, FFFD, hi, lo)");
  CHECK(u16[0] == u'A' && u16[1] == u' ' && u16[2] == u' ' && u16[3] == 0xFFFD,
        "control chars and invalid UTF-8 sanitized");
  CHECK(u16[4] == 0xD83C && u16[5] == 0xDFC1, "supplementary plane surrogate pair encoded");
  std::printf("[PASS] challenge_hud Mailbox, NativeLines & UTF-16 sanitizer\n");
}

void TestLiveHudToastStateAndSocialHandler() {
  forza::LiveClearHudToast();
  CHECK(!forza::LiveHasHudToast(), "cleared toast reports false");
  const uint32_t rev0 = forza::LiveHudToastRevision();

  forza::LivePushHudToast("INVITE FROM KAZE", "Hold Minus+A to join (20s)", 5000);
  CHECK(forza::LiveHasHudToast(), "pushed toast sets lock-free flag");
  const uint32_t rev1 = forza::LiveHudToastRevision();
  CHECK(rev1 == rev0 + 1, "push increments toast revision");

  // Same-title push refreshes in place instead of queueing behind
  forza::LivePushHudToast("INVITE FROM KAZE", "Hold Minus+A to join (19s)", 5000);
  std::string t, b;
  CHECK(forza::LivePeekHudToast(t, b), "peek returns active toast");
  CHECK(t == "INVITE FROM KAZE" && b == "Hold Minus+A to join (19s)",
        "same-title toast updated in place");

  // Clear resets flag & bumps revision
  forza::LiveClearHudToast();
  CHECK(!forza::LiveHasHudToast(), "LiveClearHudToast clears lock-free flag");
  CHECK(!forza::LivePeekHudToast(t, b), "peek returns false after clear");

  // Expiry check
  forza::LivePushHudToast("SHORT", "expires quickly", 30);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK(!forza::LivePeekHudToast(t, b), "expired toast clears on peek");
  CHECK(!forza::LiveHasHudToast(), "expired toast clears lock-free flag");

  // Social handler callback
  forza::LiveFriendsPage received = forza::LiveFriendsPage::Friends;
  bool called = false;
  forza::SetOpenFriendsHandler([&](forza::LiveFriendsPage p) {
    received = p;
    called = true;
  });
  forza::LiveOpenFriendsPage(forza::LiveFriendsPage::Invites);
  CHECK(called && received == forza::LiveFriendsPage::Invites,
        "LiveOpenFriendsPage dispatches to registered HostUi handler");
  forza::SetOpenFriendsHandler(nullptr);
  std::printf("[PASS] live_hud_state lock-free toast & Social handler\n");
}

void TestOverlayToastGeometryAndCapacity() {
  using namespace fh1::fps_overlay;
  const AtlasMetricas atlas = MakeMockAtlas();
  ConstructorQuads q;

  // Normalization check
  char norm[64];
  NormalizarTextoHud("  Invite from   Kaze\n\tHold -+A!  ", norm, sizeof(norm));
  CHECK(std::strcmp(norm, "INVITE FROM KAZE HOLD -+A!") == 0,
        "NormalizarTextoHud uppercases & collapses whitespace");

  // Toast-only geometry (FPS overlay OFF)
  q.Reiniciar(0.0f, 0.0f, 1.0f, atlas);
  ConstruirGeometriaToast(
      q, atlas, "INVITE FROM HORIZON_RACER",
      "Hold Minus+A to join Horizon World session, or press Minus+B to ignore this invite (18s)");
  const uint32_t toast_verts = q.vertex_count();
  const uint32_t toast_idx = q.index_count();
  CHECK(toast_verts > 12 && toast_idx == (toast_verts / 4) * 6,
        "toast generates valid quad geometry");
  CHECK(toast_verts < ConstructorQuads::kMaxVertices, "toast stays well inside vertex budget");

  // Combined Detailed FPS overlay + 2-line Forza Live HUD toast must fit in one single draw call
  ResumenFps r{};
  r.fps = 30.0f;
  r.fps_1pct_low = 29.4f;
  r.frame_ms = 33.3f;
  r.gpu_ms = 14.2f;
  r.cpu_ms = 11.8f;
  r.dec_ms = 3.1f;
  r.rec_ms = 4.4f;
  r.dr_scale = 0.85f;
  r.draws = 812;
  r.valid = true;

  q.Reiniciar(0.0f, 0.0f, 1.0f, atlas);
  ConstruirGeometriaOverlay(q, atlas, Modo::kDetailed, r, 996.0f, 20.0f, false);
  const uint32_t fps_only_verts = q.vertex_count();
  ConstruirGeometriaToast(
      q, atlas, "FORZA LIVE CHAT - HORIZON WORLD",
      "DriverAlpha: Meet at Red Rock canyon outpost for a Horizon World Head-to-Head cruise!");
  const uint32_t combined_verts = q.vertex_count();
  CHECK(combined_verts > fps_only_verts + 40, "combined draw includes both FPS card and toast");
  CHECK(combined_verts < ConstructorQuads::kMaxVertices,
        "Detailed FPS + 2-line HUD toast fits comfortably inside kMaxQuads=640");
  std::printf("[PASS] fh1_fps_overlay_core toast geometry (fps=%u + toast=%u = %u/%u verts)\n",
              fps_only_verts, combined_verts - fps_only_verts, combined_verts,
              ConstructorQuads::kMaxVertices);
}

void TestSocialPresenceRoundTrip() {
  using namespace forza::social_presence;
  Car car{};
  car.model = 0x1234u;
  car.pi = 684;
  car.car_class = 5;  // A
  car.name = "2008 BMW M3";
  std::vector<uint8_t> extra = {0, 0, 0, 0, 0, 0};  // 0-byte QoS header
  Append(extra, car);
  auto decoded = Read(extra);
  CHECK(decoded.has_value() && *decoded == car, "social_presence Car Append/Read round-trip");
  CHECK(std::strcmp(ClassName(car.car_class), "A") == 0, "class 5 maps to A");
  CHECK(JoinState(0x2u) == 0x13u, "public USES_PRESENCE session is joinable");
  CHECK(JoinState(0x802u) == 0x113u, "friends-only flag sets bit 0x100");
  CHECK(Joinable(0x113u, 1, true, false, false), "friend can join friends-only session");
  CHECK(!Joinable(0x113u, 1, false, false, false), "stranger cannot join friends-only session");
  CHECK(!Joinable(0x13u, 1, true, true, false), "blocked player cannot join");
  std::printf("[PASS] social_presence Car round-trip & Joinable rules\n");
}

}  // namespace

int main() {
  TestWorldSessionClassifier();
  TestAmbientLeaderboardBounds();
  TestChallengeHudMailboxAndUtf16();
  TestLiveHudToastStateAndSocialHandler();
  TestOverlayToastGeometryAndCapacity();
  TestSocialPresenceRoundTrip();
  if (g_failed != 0) {
    std::fprintf(stderr, "\n%d Phase 3 test assertion(s) FAILED.\n", g_failed);
    return 1;
  }
  std::printf("\nAll Phase 3 unit & integration tests PASSED (6/6).\n");
  return 0;
}
