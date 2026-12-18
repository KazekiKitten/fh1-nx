// FH1-nx: Native in-game Co-op Festival career progression sync (Phase 4).
// Uses Forza Live's Ed25519 signed HTTP/1.1 API (GET /coop/results, POST /coop/results/applied)
// on a low-priority background thread and applies results live on FH1's main thread through
// FH1's own SQLite 3.6.19 engine (gamedb + Profile0_ PlayerDatabase) and ForzaProfile accessors.

#include "../fh1_tu4_addresses.h"
#include "coop_grant_nx.h"

#include "coop_grant_core.h"
#include "guest_memory_nx.h"
#include "identity.h"
#include "live.h"
#include "live_auth.h"
#include "mod/mod_host.h"
#include "platform_socket.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

REXCVAR_DEFINE_BOOL(coop_results, true, "Network/Forza Live",
                    "Co-op Festival: automatically apply co-op festival event results (XP, "
                    "credits, career completions, unlocks) to your live career profile");

namespace forza::coop_grant {

#if FH1_IS_TITLE_UPDATE_V4

bool Enabled() { return REXCVAR_GET(coop_results); }

void SyncNow(bool manual) {
  if (manual) {
    LivePushHudToast("CO-OP CAREER", "NOT AVAILABLE IN TU4 BUILD YET", 4000);
  }
}

void OnLeftCoopWorld() {}

std::string StatusSummary() { return "TU4 UNSUPPORTED"; }

#else

namespace {

constexpr int kHttpTimeoutMs = 6000;
constexpr int kGuestTaskTimeoutMs = 10000;
constexpr int64_t kAutoSyncCooldownMs = 15000;

// Verified FH1 Base-disc (0.0.0.10) addresses:
constexpr uint32_t kUserHolder = 0x832DF024u;
constexpr uint32_t kHolderUser = 108u;
constexpr uint32_t kUserIndexOffset = 44u;
constexpr uint32_t kProfileLoadedOffset = 40u;
constexpr uint32_t kProfileFromUser = 0x824F04B0u;
constexpr uint32_t kProfileCredits = 0x824E4F78u;
constexpr uint32_t kProfileSetCredits = 0x824F2FA0u;
constexpr uint32_t kProfileGetVariant = 0x824E4BB8u;  // (out_variant, profile, path_cstr)
constexpr uint32_t kVariantToInt = 0x82BB0098u;       // (variant) -> int32
constexpr uint32_t kVariantDestroy = 0x82C07598u;     // (variant)
constexpr uint32_t kProfileAddInt = 0x824F2850u;      // (profile, path_cstr, delta)
constexpr uint32_t kPathMainXp = 0x82005948u;         // "Main/XP"
constexpr uint32_t kPathOnlineWinnings = 0x82012EA4u; // "Main/OnlineWinnings"
constexpr uint32_t kDbFromHolder = 0x82DE6B80u;       // (holder) -> wrapper* (*wrapper = db)
constexpr uint32_t kReleaseSmartPtr = 0x82DE7330u;    // (smart_ptr_slot)
constexpr uint32_t kMapInfoOwner = 0x825F6FB0u;
constexpr uint32_t kMapInfoSlot = 0x832FF0A4u;
constexpr uint32_t kMapInfoRefresh = 0x82557F50u;

std::atomic<bool> g_busy{false};
std::atomic<int64_t> g_last_auto_ms{0};
std::mutex g_status_mutex;
std::string g_status = "READY";

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void SetStatus(std::string s) {
  std::lock_guard<std::mutex> lock(g_status_mutex);
  g_status = std::move(s);
}

// ---- Minimal blocking HTTP/1.1 client over forza::sock with poll timeout ----

std::string DecodeChunked(std::string_view body) {
  std::string out;
  size_t pos = 0;
  while (pos < body.size()) {
    const size_t eol = body.find("\r\n", pos);
    if (eol == std::string_view::npos) break;
    std::string hex_len(body.substr(pos, eol - pos));
    const size_t semi = hex_len.find(';');
    if (semi != std::string::npos) hex_len.resize(semi);
    size_t chunk_len = 0;
    try {
      chunk_len = std::stoul(hex_len, nullptr, 16);
    } catch (...) {
      break;
    }
    pos = eol + 2;
    if (chunk_len == 0) break;
    if (pos + chunk_len > body.size()) {
      out.append(body.substr(pos));
      break;
    }
    out.append(body.substr(pos, chunk_len));
    pos += chunk_len;
    if (pos + 2 <= body.size() && body[pos] == '\r' && body[pos + 1] == '\n') pos += 2;
  }
  return out;
}

bool ContainsAsciiICase(std::string_view haystack, std::string_view needle) {
  if (needle.empty() || haystack.size() < needle.size()) return false;
  for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
    bool match = true;
    for (size_t j = 0; j < needle.size(); ++j) {
      if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
          std::tolower(static_cast<unsigned char>(needle[j]))) {
        match = false;
        break;
      }
    }
    if (match) return true;
  }
  return false;
}

bool HttpRequestSigned(const char* method, const std::string& path, const std::string& body,
                       int& http_status, std::string& resp_body) {
  http_status = 0;
  resp_body.clear();

  uint32_t ip = 0;
  uint16_t port = 0;
  if (!LiveServerHttp(ip, port) || !ip || !port) return false;
  if (!sock::Startup() || !sock::HasInternetConnection()) return false;

  const sock::Handle s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == sock::kInvalid) return false;
  sock::SetNonblocking(s, true);

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = ip;  // network byte order
  addr.sin_port = htons(port);

  const int64_t deadline = NowMs() + kHttpTimeoutMs;
  int rc = ::connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
  if (rc != 0) {
    if (sock::LastError() != sock::kEWouldBlock) {
      sock::Close(s);
      return false;
    }
    sock::PollFd pfd{};
    pfd.fd = s;
    pfd.events = POLLOUT;
    const int rem = int(std::max<int64_t>(1, deadline - NowMs()));
    if (sock::Poll(&pfd, 1, rem) <= 0 || (pfd.revents & (POLLERR | POLLHUP))) {
      sock::Close(s);
      return false;
    }
    int so_err = 0;
    socklen_t so_len = sizeof(so_err);
    if (::getsockopt(s, SOL_SOCKET, SO_ERROR, &so_err, &so_len) != 0 || so_err != 0) {
      sock::Close(s);
      return false;
    }
  }

  std::string host = LiveServerSpec();
  if (host.empty()) host = "forza-live";

  std::string head = std::string(method) + " " + path + " HTTP/1.1\r\n";
  head += "Host: " + host + "\r\n";
  head += "Connection: close\r\n";
  if (!body.empty()) {
    head += "Content-Type: application/json\r\n";
    head += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  }
  // Attach Ed25519 FORZA-ED25519-V1 signature headers via live_auth::RequestLines.
  const std::string auth_lines = live_auth::RequestLines(head, body);
  std::string req = head + auth_lines + "\r\n" + body;

  // Send request
  size_t sent = 0;
  while (sent < req.size()) {
    const int64_t rem = deadline - NowMs();
    if (rem <= 0) {
      sock::Close(s);
      return false;
    }
    sock::PollFd pfd{};
    pfd.fd = s;
    pfd.events = POLLOUT;
    if (sock::Poll(&pfd, 1, int(rem)) <= 0) {
      sock::Close(s);
      return false;
    }
    const int64_t n = sock::Send(s, req.data() + sent, req.size() - sent);
    if (n > 0) {
      sent += size_t(n);
    } else if (n < 0 && sock::LastError() == sock::kEWouldBlock) {
      continue;
    } else {
      sock::Close(s);
      return false;
    }
  }

  // Receive response (capped at 1 MiB matching coop_grant.py)
  constexpr size_t kMaxRespBytes = 1024 * 1024;
  std::string raw;
  raw.reserve(4096);
  char buf[4096];
  while (raw.size() < kMaxRespBytes) {
    const int64_t rem = deadline - NowMs();
    if (rem <= 0) break;
    sock::PollFd pfd{};
    pfd.fd = s;
    pfd.events = POLLIN;
    const int pr = sock::Poll(&pfd, 1, int(rem));
    if (pr <= 0) break;
    const int64_t n = sock::Recv(s, buf, sizeof(buf));
    if (n > 0) {
      raw.append(buf, size_t(n));
    } else if (n == 0) {
      break;
    } else if (sock::LastError() == sock::kEWouldBlock) {
      continue;
    } else {
      break;
    }
  }
  sock::Close(s);

  const size_t sep = raw.find("\r\n\r\n");
  if (sep == std::string::npos) return false;
  const std::string_view header_block(raw.data(), sep);
  const size_t sp1 = header_block.find(' ');
  if (sp1 == std::string_view::npos || sp1 + 4 > header_block.size()) return false;
  try {
    http_status = std::stoi(std::string(header_block.substr(sp1 + 1, 3)));
  } catch (...) {
    return false;
  }

  std::string_view raw_body(raw.data() + sep + 4, raw.size() - (sep + 4));
  if (ContainsAsciiICase(header_block, "transfer-encoding: chunked")) {
    resp_body = DecodeChunked(raw_body);
  } else {
    resp_body.assign(raw_body.data(), raw_body.size());
  }
  return true;
}

// ---- Guest memory & SQLite helpers (called ONLY inside EnqueueHostGuestTask on title thread) ----

uint32_t Load32(uint8_t* base, uint32_t addr) {
  const uint8_t* p = GuestPtr(base, addr);
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

uint32_t VMethod(uint8_t* base, uint32_t obj, uint32_t offset) {
  if (!obj) return 0;
  const uint32_t vt = Load32(base, obj);
  return vt ? Load32(base, vt + offset) : 0;
}

// Executes a SQL statement on FH1's running SQLite engine (gamedb + attached Profile0_).
// Returns rows of `num_cols` signed 32-bit integers (pass num_cols=0 for INSERT/UPDATE).
bool RunGameSqlRows(uint8_t* base, uint32_t database, std::string_view sql, uint32_t num_cols,
                    std::vector<std::vector<int32_t>>& out_rows) {
  out_rows.clear();
  const uint32_t query_fn = VMethod(base, database, 32);
  if (!query_fn) return false;
  auto* memory = rex::system::kernel_state()->memory();
  const uint32_t scratch = memory->SystemHeapAlloc(uint32_t(sql.size() + 32), 16);
  if (!scratch) return false;
  uint8_t* host = GuestPtr(base, scratch);
  std::memset(host, 0, 16);
  std::memcpy(host + 16, sql.data(), sql.size());
  host[16 + sql.size()] = 0;

  pinyon_shift::mod::CallGuest(query_fn, {scratch, database, scratch + 16});
  const uint32_t record = Load32(base, scratch);
  bool ok = (record != 0);
  if (record && num_cols > 0) {
    const uint32_t row_count_fn = VMethod(base, record, 184);  // +0xB8: RowCount
    const uint32_t get_int_fn = VMethod(base, record, 144);    // +0x90: GetIntByColIndex(col)
    const uint32_t next_row_fn = VMethod(base, record, 196);   // +0xC4: NextRow(0)
    if (row_count_fn && get_int_fn) {
      const int32_t count = int32_t(pinyon_shift::mod::CallGuest(row_count_fn, {record}));
      const int32_t clamped = std::clamp<int32_t>(count, 0, 256);
      for (int32_t r = 0; r < clamped; ++r) {
        std::vector<int32_t> row;
        row.reserve(num_cols);
        for (uint32_t c = 0; c < num_cols; ++c) {
          row.push_back(int32_t(pinyon_shift::mod::CallGuest(get_int_fn, {record, c})));
        }
        out_rows.push_back(std::move(row));
        if (r + 1 < clamped && next_row_fn) {
          pinyon_shift::mod::CallGuest(next_row_fn, {record, 0});
        }
      }
    }
  }
  pinyon_shift::mod::CallGuest(kReleaseSmartPtr, {scratch});
  memory->SystemHeapFree(scratch);
  return ok;
}

std::optional<int32_t> RunGameSqlInt(uint8_t* base, uint32_t database, std::string_view sql) {
  std::vector<std::vector<int32_t>> rows;
  if (!RunGameSqlRows(base, database, sql, 1, rows) || rows.empty() || rows[0].empty()) {
    return std::nullopt;
  }
  return rows[0][0];
}

std::optional<int32_t> ReadProfileInt(uint8_t* base, uint32_t profile, uint32_t path_va) {
  auto* memory = rex::system::kernel_state()->memory();
  const uint32_t variant = memory->SystemHeapAlloc(64, 16);
  if (!variant) return std::nullopt;
  std::memset(GuestPtr(base, variant), 0, 64);
  pinyon_shift::mod::CallGuest(kProfileGetVariant, {variant, profile, path_va});
  const int32_t val = int32_t(pinyon_shift::mod::CallGuest(kVariantToInt, {variant}));
  pinyon_shift::mod::CallGuest(kVariantDestroy, {variant});
  memory->SystemHeapFree(variant);
  return val;
}

void RefreshMapInfoIfPresent(uint8_t* base) {
  const uint32_t owner = pinyon_shift::mod::CallGuest(kMapInfoOwner, {});
  const uint32_t table = owner ? Load32(base, owner) : 0;
  const uint32_t slot = Load32(base, kMapInfoSlot);
  if (!table || slot >= 1024) return;
  const uint32_t info = Load32(base, table + slot * 4);
  if (info) pinyon_shift::mod::CallGuest(kMapInfoRefresh, {info});
}

struct GuestApplyOutcome {
  bool profile_ready = false;
  CoopGrantPlan plan;
};

GuestApplyOutcome ApplyOnTitleThread(const std::vector<CoopResult>& results) {
  GuestApplyOutcome out;
  auto* ks = rex::system::kernel_state();
  if (!ks || !ks->memory()) return out;
  uint8_t* base = ks->memory()->virtual_membase();

  const uint32_t holder = Load32(base, kUserHolder);
  if (!holder) return out;
  const uint32_t user = Load32(base, holder + kHolderUser);
  if (!user) return out;
  const uint32_t profile = pinyon_shift::mod::CallGuest(kProfileFromUser, {user});
  if (!profile || *GuestPtr(base, profile + kProfileLoadedOffset) == 0) return out;

  const uint32_t db_wrapper = pinyon_shift::mod::CallGuest(kDbFromHolder, {holder});
  const uint32_t database = db_wrapper ? Load32(base, db_wrapper) : 0;
  if (!database) return out;

  const uint32_t user_idx = Load32(base, user + kUserIndexOffset);
  const std::string prefix = "Profile" + std::to_string(user_idx) + "_";

  const int64_t cur_credits = int64_t(pinyon_shift::mod::CallGuest(kProfileCredits, {profile}));
  const auto cur_xp_opt = ReadProfileInt(base, profile, kPathMainXp);
  const auto online_now_opt = ReadProfileInt(base, profile, kPathOnlineWinnings);
  if (!cur_xp_opt.has_value()) return out;
  const int64_t cur_xp = std::max<int64_t>(0, int64_t(*cur_xp_opt));
  const std::optional<int64_t> online_now =
      online_now_opt.has_value() ? std::optional<int64_t>(int64_t(*online_now_opt)) : std::nullopt;

  CareerStore store;
  store.lookup_event = [base, database](int32_t event_id) -> std::optional<CoopEventMeta> {
    std::vector<std::vector<int32_t>> rows;
    if (!RunGameSqlRows(base, database,
                        "SELECT Level, CareerEventStyle, CashPrize FROM Events WHERE Id=" +
                            std::to_string(event_id),
                        3, rows) ||
        rows.empty()) {
      return std::nullopt;
    }
    CoopEventMeta m;
    m.level = rows[0][0];
    m.style = rows[0][1];
    m.cash_prize = std::max<int64_t>(0, int64_t(rows[0][2]));

    std::vector<std::vector<int32_t>> races;
    if (RunGameSqlRows(base, database,
                       "SELECT Id FROM Races WHERE EventId=" + std::to_string(event_id) +
                           " ORDER BY RaceNumber",
                       1, races)) {
      for (const auto& r : races) m.race_ids.push_back(r[0]);
    }
    std::vector<std::vector<int32_t>> unlocks;
    if (RunGameSqlRows(base, database,
                       "SELECT UnlockEventId FROM Rewards_EventUnlock WHERE EventId=" +
                           std::to_string(event_id),
                       1, unlocks)) {
      for (const auto& u : unlocks) m.unlock_event_ids.push_back(u[0]);
    }
    return m;
  };

  store.is_unlocked = [base, database, &prefix](int32_t event_id) -> bool {
    return RunGameSqlInt(base, database,
                         "SELECT 1 FROM " + prefix + "CareerEventUnlocks WHERE EventId=" +
                             std::to_string(event_id))
        .has_value();
  };

  store.get_event_place = [base, database, &prefix](int32_t event_id) -> std::optional<int32_t> {
    return RunGameSqlInt(base, database,
                         "SELECT Place FROM " + prefix + "Career_EventResults WHERE EventId=" +
                             std::to_string(event_id));
  };

  store.set_event_place = [base, database, &prefix](int32_t event_id, int32_t place, bool existed) {
    std::vector<std::vector<int32_t>> dummy;
    if (!existed) {
      RunGameSqlRows(base, database,
                     "INSERT INTO " + prefix +
                         "Career_EventResults (EventId, Place, RivalsBeaten) VALUES (" +
                         std::to_string(event_id) + "," + std::to_string(place) + ",0)",
                     0, dummy);
    } else {
      RunGameSqlRows(base, database,
                     "UPDATE " + prefix + "Career_EventResults SET Place=" + std::to_string(place) +
                         " WHERE EventId=" + std::to_string(event_id),
                     0, dummy);
    }
  };

  store.get_race_place = [base, database, &prefix](int32_t race_id) -> std::optional<int32_t> {
    return RunGameSqlInt(base, database,
                         "SELECT Place FROM " + prefix + "Career_RaceResults WHERE RaceId=" +
                             std::to_string(race_id));
  };

  store.set_race_place = [base, database, &prefix](int32_t race_id, int32_t place, bool existed) {
    std::vector<std::vector<int32_t>> dummy;
    if (!existed) {
      RunGameSqlRows(base, database,
                     "INSERT INTO " + prefix + "Career_RaceResults (RaceId, Place) VALUES (" +
                         std::to_string(race_id) + "," + std::to_string(place) + ")",
                     0, dummy);
    } else {
      RunGameSqlRows(base, database,
                     "UPDATE " + prefix + "Career_RaceResults SET Place=" + std::to_string(place) +
                         " WHERE RaceId=" + std::to_string(race_id),
                     0, dummy);
    }
  };

  store.get_wristband_points = [base, database](int32_t level, int32_t place) -> int64_t {
    const auto pts = RunGameSqlInt(base, database,
                                   "SELECT Points FROM WristbandScoring WHERE WristbandLevel=" +
                                       std::to_string(level) + " AND Place=" + std::to_string(place));
    return pts.has_value() ? std::max<int64_t>(0, int64_t(*pts)) : 0;
  };

  store.unlock_event = [base, database, &prefix](int32_t event_id) -> bool {
    if (RunGameSqlInt(base, database,
                      "SELECT 1 FROM " + prefix + "CareerEventUnlocks WHERE EventId=" +
                          std::to_string(event_id))
            .has_value()) {
      return false;
    }
    std::vector<std::vector<int32_t>> dummy;
    RunGameSqlRows(base, database,
                   "INSERT OR IGNORE INTO " + prefix + "CareerEventUnlocks (EventId) VALUES (" +
                       std::to_string(event_id) + ")",
                   0, dummy);
    return true;
  };

  out.profile_ready = true;
  out.plan = ApplyCareerGrants(results, cur_xp, cur_credits, online_now, store, true);

  if (out.plan.total_xp > 0) {
    const int64_t safe_delta = std::min<int64_t>(out.plan.total_xp, kMaxXp - cur_xp);
    if (safe_delta > 0) {
      pinyon_shift::mod::CallGuest(kProfileAddInt, {profile, kPathMainXp, uint32_t(safe_delta)});
    }
  }
  if (out.plan.total_credits > 0) {
    pinyon_shift::mod::CallGuest(kProfileSetCredits, {profile, uint32_t(out.plan.new_credits)});
  }

  bool any_unlock = false;
  for (const auto& ch : out.plan.applied) {
    if (!ch.unlocked.empty()) any_unlock = true;
    REXLOG_INFO("COOP GRANT: {} place {} (was {}): +{} XP, +{} CR, {} unlock(s)", ch.code, ch.place,
                ch.old_place, ch.xp, ch.credits, ch.unlocked.size());
  }
  if (any_unlock) RefreshMapInfoIfPresent(base);
  return out;
}

void RunSyncWorker(bool manual) {
  sock::LowerBackgroundThreadPriority();
  struct BusyReset {
    ~BusyReset() { g_busy.store(false, std::memory_order_release); }
  } guard;

  if (!manual) {
    // Allow the server's co-op ledger a moment to record the finished race & host agreement.
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));
  }

  if (!LiveMode() || !live_auth::Ready()) {
    SetStatus("OFFLINE");
    if (manual) LivePushHudToast("CO-OP CAREER", "FORZA LIVE NOT CONNECTED", 4000);
    return;
  }

  SetStatus("CHECKING...");
  int status = 0;
  std::string body;
  if (!HttpRequestSigned("GET", "/coop/results", {}, status, body) || status < 200 ||
      status >= 300) {
    REXLOG_WARN("COOP GRANT: GET /coop/results failed (HTTP {})", status);
    SetStatus(status == 404 ? "SERVER UNSUPPORTED" : "FETCH FAILED");
    if (manual) {
      LivePushHudToast("CO-OP CAREER",
                       status == 404 ? "SERVER HAS NO CO-OP LEDGER" : "SERVER UNREACHABLE", 4000);
    }
    return;
  }

  const auto results = ParseCoopResultsJson(body);
  if (results.empty()) {
    SetStatus("UP TO DATE");
    if (manual) LivePushHudToast("CO-OP CAREER", "NO PENDING CO-OP RESULTS", 4000);
    return;
  }

  REXLOG_INFO("COOP GRANT: fetched {} pending result(s) from server", results.size());

  auto promise = std::make_shared<std::promise<GuestApplyOutcome>>();
  auto future = promise->get_future();
  pinyon_shift::mod::EnqueueHostGuestTask([results, promise] {
    promise->set_value(ApplyOnTitleThread(results));
  });

  if (future.wait_for(std::chrono::milliseconds(kGuestTaskTimeoutMs)) != std::future_status::ready) {
    REXLOG_WARN("COOP GRANT: title-thread apply timed out");
    SetStatus("BUSY (TRY AGAIN)");
    if (manual) LivePushHudToast("CO-OP CAREER", "LOAD CAREER PROFILE FIRST", 4000);
    return;
  }

  const GuestApplyOutcome outcome = future.get();
  if (!outcome.profile_ready) {
    SetStatus("LOAD PROFILE FIRST");
    if (manual) LivePushHudToast("CO-OP CAREER", "LOAD CAREER PROFILE FIRST", 4000);
    return;
  }

  const CoopGrantPlan& plan = outcome.plan;
  if (!plan.confirm_ids.empty()) {
    int cstatus = 0;
    std::string cbody;
    const std::string payload = BuildAppliedJson(plan.confirm_ids);
    if (!HttpRequestSigned("POST", "/coop/results/applied", payload, cstatus, cbody) ||
        cstatus < 200 || cstatus >= 300) {
      REXLOG_WARN("COOP GRANT: POST /coop/results/applied failed (HTTP {})", cstatus);
    } else {
      REXLOG_INFO("COOP GRANT: confirmed {} result(s) with server", plan.confirm_ids.size());
    }
  }

  if (!plan.applied.empty()) {
    std::string sum = "APPLIED " + std::to_string(plan.applied.size());
    if (plan.total_xp > 0) sum += " (+" + std::to_string(plan.total_xp) + " XP";
    if (plan.total_credits > 0) {
      sum += (plan.total_xp > 0 ? ", +" : " (+") + FormatCreditsShort(plan.total_credits) + " CR";
    }
    if (plan.total_xp > 0 || plan.total_credits > 0) sum += ")";
    SetStatus(sum);
  } else if (!plan.locked_ids.empty()) {
    SetStatus(std::to_string(plan.locked_ids.size()) + " LOCKED WAITING");
  } else {
    SetStatus("UP TO DATE");
  }

  if (!plan.applied.empty() || !plan.locked_ids.empty() || manual) {
    std::string title, toast_body;
    FormatGrantToast(plan, title, toast_body);
    LivePushHudToast(title, toast_body, 7000);
  }
}

struct SyncWorkerHolder {
  std::mutex mtx;
  std::thread worker;
  ~SyncWorkerHolder() {
    if (worker.joinable()) worker.join();
  }
};
SyncWorkerHolder g_sync_worker;

}  // namespace

bool Enabled() { return REXCVAR_GET(coop_results); }

void SyncNow(bool manual) {
  if (!manual && !Enabled()) return;
  if (!LiveMode()) {
    if (manual) {
      SetStatus("OFFLINE");
      LivePushHudToast("CO-OP CAREER", "ENABLE FORZA LIVE FIRST", 4000);
    }
    return;
  }
  bool expected = false;
  if (!g_busy.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) return;
  std::lock_guard<std::mutex> lock(g_sync_worker.mtx);
  if (g_sync_worker.worker.joinable()) g_sync_worker.worker.join();
  g_sync_worker.worker = std::thread([manual] { RunSyncWorker(manual); });
}

void OnLeftCoopWorld() {
  if (!Enabled() || !LiveMode()) return;
  const int64_t now = NowMs();
  const int64_t prev = g_last_auto_ms.load(std::memory_order_relaxed);
  if (prev && now - prev < kAutoSyncCooldownMs) return;
  g_last_auto_ms.store(now, std::memory_order_relaxed);
  REXLOG_INFO("COOP GRANT: left Co-op Festival world -> syncing co-op career results");
  SyncNow(false);
}

std::string StatusSummary() {
  if (g_busy.load(std::memory_order_acquire)) return "SYNCING...";
  if (!LiveMode()) return "OFFLINE";
  std::lock_guard<std::mutex> lock(g_status_mutex);
  return g_status;
}

#endif  // FH1_IS_TITLE_UPDATE_V4

}  // namespace forza::coop_grant
