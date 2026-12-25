// FH1-nx: host test for app/src/fh1_radio_core.h. No SDK needed: tools/tests/run_radio_test.sh.
#include <cmath>
#include <cstdio>

#include "fh1_radio_core.h"

using namespace fh1::radio;

static int fallos = 0;
#define COMPROBAR(c)                                            \
  do {                                                          \
    if (!(c)) {                                                 \
      std::printf("FALLO %s:%d: %s\n", __FILE__, __LINE__, #c); \
      ++fallos;                                                 \
    }                                                           \
  } while (0)

int main() {
  // ParseMode
  COMPROBAR(ParseMode("game") == Mode::kGame);
  COMPROBAR(ParseMode("fast") == Mode::kFast);
  COMPROBAR(ParseMode("instant") == Mode::kInstant);
  COMPROBAR(ParseMode("") == Mode::kGame);
  COMPROBAR(ParseMode("unknown") == Mode::kGame);
  COMPROBAR(ParseMode("FAST") == Mode::kGame);

  // DecideAllowed: game mode never overrides or writes cooldown
  {
    const auto a = DecideAllowed(Mode::kGame, true, 0.0f);
    COMPROBAR(a.allowed && !a.write_cooldown);
    const auto b = DecideAllowed(Mode::kGame, false, 0.0f);
    COMPROBAR(!b.allowed && !b.write_cooldown);
    const auto c = DecideAllowed(Mode::kGame, false, 0.5f);
    COMPROBAR(!c.allowed && !c.write_cooldown);
  }

  // DecideAllowed: fast mode allows HUD-blocked (cooldown <= 0), keeps cooldown guard
  {
    const auto a = DecideAllowed(Mode::kFast, true, 0.0f);
    COMPROBAR(a.allowed && a.write_cooldown && std::fabs(a.cooldown - 0.15f) < 1e-6f);
    const auto b = DecideAllowed(Mode::kFast, false, 0.0f);
    COMPROBAR(b.allowed && b.write_cooldown && std::fabs(b.cooldown - 0.15f) < 1e-6f);
    const auto c = DecideAllowed(Mode::kFast, false, -0.01f);
    COMPROBAR(c.allowed && c.write_cooldown && std::fabs(c.cooldown - 0.15f) < 1e-6f);
    const auto d = DecideAllowed(Mode::kFast, false, 0.05f);
    COMPROBAR(!d.allowed && !d.write_cooldown);
  }

  // DecideAllowed: instant mode uses 75 ms cooldown
  {
    const auto a = DecideAllowed(Mode::kInstant, true, 0.0f);
    COMPROBAR(a.allowed && a.write_cooldown && std::fabs(a.cooldown - 0.075f) < 1e-6f);
    const auto b = DecideAllowed(Mode::kInstant, false, 0.0f);
    COMPROBAR(b.allowed && b.write_cooldown && std::fabs(b.cooldown - 0.075f) < 1e-6f);
    const auto c = DecideAllowed(Mode::kInstant, false, 0.02f);
    COMPROBAR(!c.allowed && !c.write_cooldown);
  }

  // ShouldRetarget: only fast/instant, user, unlocked, fading out (1) or fading in (3).
  // Never idle (0) and never handoff (2).
  COMPROBAR(!ShouldRetarget(Mode::kGame, true, false, kFadeFadingOut));
  COMPROBAR(!ShouldRetarget(Mode::kGame, true, false, kFadeFadingIn));
  COMPROBAR(!ShouldRetarget(Mode::kFast, false, false, kFadeFadingOut));
  COMPROBAR(!ShouldRetarget(Mode::kFast, true, true, kFadeFadingOut));
  COMPROBAR(!ShouldRetarget(Mode::kFast, true, false, kFadeIdle));
  COMPROBAR(ShouldRetarget(Mode::kFast, true, false, kFadeFadingOut));
  COMPROBAR(!ShouldRetarget(Mode::kFast, true, false, kFadeHandoff));
  COMPROBAR(ShouldRetarget(Mode::kFast, true, false, kFadeFadingIn));
  COMPROBAR(ShouldRetarget(Mode::kInstant, true, false, kFadeFadingOut));
  COMPROBAR(!ShouldRetarget(Mode::kInstant, true, false, kFadeHandoff));
  COMPROBAR(ShouldRetarget(Mode::kInstant, true, false, kFadeFadingIn));

  // PostChangeState: retargeted change left at idle fades back in; others untouched.
  COMPROBAR(PostChangeState(true, kFadeIdle) == kFadeFadingIn);
  COMPROBAR(PostChangeState(true, kFadeFadingOut) == kFadeFadingOut);
  COMPROBAR(PostChangeState(true, kFadeHandoff) == kFadeHandoff);
  COMPROBAR(PostChangeState(true, kFadeFadingIn) == kFadeFadingIn);
  COMPROBAR(PostChangeState(false, kFadeIdle) == kFadeIdle);
  COMPROBAR(PostChangeState(false, kFadeFadingOut) == kFadeFadingOut);

  // DecideFadeOverride: no writes in game mode or non-user changes.
  {
    const auto g = DecideFadeOverride(Mode::kGame, true);
    COMPROBAR(!g.use_user_rate && !g.override_rate);
    const auto fn = DecideFadeOverride(Mode::kFast, false);
    COMPROBAR(!fn.use_user_rate && !fn.override_rate);
    const auto fu = DecideFadeOverride(Mode::kFast, true);
    COMPROBAR(fu.use_user_rate && !fu.override_rate);
    const auto iu = DecideFadeOverride(Mode::kInstant, true);
    COMPROBAR(iu.use_user_rate && iu.override_rate && std::fabs(iu.rate - 25.0f) < 1e-5f);
  }

  if (fallos) {
    std::printf("%d failures\n", fallos);
    return 1;
  }
  std::printf("radio_test: all passed\n");
  return 0;
}
