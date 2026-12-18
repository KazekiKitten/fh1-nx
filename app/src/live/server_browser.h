// FH1-nx: Thread-safe asynchronous Forza Live Server Browser service.
// Fetches and Ed25519-verifies /servers.json from the main server, probes /status for live player
// counts and ping RTT, and manages user-saved custom servers without blocking the UI thread.
#pragma once

#include "server_browser_core.h"

#include <cstdint>
#include <string>
#include <vector>

namespace forza::server_browser {

struct ServerRowData {
  ServerEntry entry;
  ServerStatus status;
};

struct BrowserSnapshot {
  bool refreshing = false;
  uint32_t list_revision = 0;  // increments when /servers.json list or saved servers change
  std::string list_error;
  int64_t last_refresh_ms = 0;
  std::vector<ServerRowData> servers;
};

// Triggers a background refresh if never refreshed or older than `max_age_ms`.
void EnsureFreshAsync(int64_t max_age_ms = 30000);

// Triggers an asynchronous fetch of /servers.json + /status probe of all servers.
void RefreshAsync(bool force = true);

// Triggers an asynchronous /status probe of a single normalized server address.
void ProbeSingleAsync(const std::string& address);

// Returns a consistent point-in-time snapshot of the server list and per-server statuses.
BrowserSnapshot Snapshot();

// Fast lock-guarded lookups for per-frame HostUi row value/note lambdas.
ServerStatus StatusOf(const std::string& address);
bool IsRefreshing();
uint32_t ListRevision();
std::string LastListError();

// Friendly display name for the currently active server (or "OFFLINE").
std::string ActiveServerDisplayName();

// Saved custom servers (stored in the live_saved_servers CVAR; caller persists CSV to fh1nx.toml).
std::vector<std::string> SavedServers();
bool BuildAddSavedServerCsv(const std::string& raw_input, std::string& out_normalized,
                            std::string& out_csv, std::string& out_error);
std::string BuildRemoveSavedServerCsv(const std::string& address);

// Notifies the browser that saved servers changed (bumping list_revision).
void NotifySavedServersChanged();

// Stops and joins any background worker cleanly before socket teardown (called by LiveShutdown).
void Shutdown();

}  // namespace forza::server_browser
