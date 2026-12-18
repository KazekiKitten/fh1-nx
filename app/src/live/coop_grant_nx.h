// FH1-nx: Native in-game Co-op Festival career progression sync.
// Fetches pending co-op results from the Forza Live server (Ed25519 signed HTTP/1.1)
// on a low-priority background thread and applies them live through FH1's running
// SQLite engine (gamedb + Profile0_ PlayerDatabase) and ForzaProfile accessors.
#pragma once

#include <string>

namespace forza::coop_grant {

// True when Co-op Festival career sync is enabled (cvar coop_results).
bool Enabled();

// Triggers an asynchronous background sync (no-op if already running, offline, or disabled
// unless manual=true). Safe to call from any thread (HostUi or world_events.cpp).
void SyncNow(bool manual);

// Called from world_events.cpp when leaving a Co-op Festival world back to free roam.
void OnLeftCoopWorld();

// Short uppercase status string for HostUi ONLINE Settings page.
std::string StatusSummary();

}  // namespace forza::coop_grant
