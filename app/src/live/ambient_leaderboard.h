// FH1-nx: Speed trap / speed zone leaderboard bounds clamp (pure header for host unit testing).
#pragma once

#include <cstdint>

namespace forza::ambient_leaderboard {

constexpr int32_t kMaxRows = 200;

struct Start {
  int32_t place;  // 1-based place the walk starts from
  bool clamped;   // the game's own value would have read past the rows
};

// The game's start (position, or the row count + 1 when the player has no row; 32-bit
// arithmetic as the PowerPC code), kept at most one place below the rows held.
inline Start StartPlace(int32_t position, int32_t rows) {
  const int32_t game = position != 0 ? position : int32_t(uint32_t(rows) + 1u);
  const int32_t held = rows < 0 ? 0 : rows > kMaxRows ? kMaxRows : rows;
  if (game > held + 1) return {held + 1, true};
  return {game, false};
}

// The place a new score takes: from `start` up while it beats the row above. score_of(i)
// is the score of row i (0-based). Stop unless strictly greater (a NaN stops at once).
template <typename ScoreOf>
int32_t NewPlace(int32_t start, double score, ScoreOf score_of) {
  int32_t place = start;
  while (place > 1 && score > double(score_of(place - 2))) --place;
  return place;
}

}  // namespace forza::ambient_leaderboard
