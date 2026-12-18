// FH1-nx: Thread-safe HUD toast, Horizon World Challenge banner state, and HostUi Social opener.

#include "live.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <mutex>
#include <string>

namespace forza {
namespace {

using Clock = std::chrono::steady_clock;

struct ToastEntry {
  std::string title;
  std::string body;
  Clock::time_point expires;
};

std::mutex g_hud_mutex;
LiveHudChallenge g_challenge;
std::deque<ToastEntry> g_toasts;
std::atomic<bool> g_has_hud_toast{false};
std::atomic<uint32_t> g_hud_toast_rev{0};

std::mutex g_ui_mutex;
std::function<void(LiveFriendsPage)> g_open_friends_handler;

}  // namespace

void SetOpenFriendsHandler(std::function<void(LiveFriendsPage)> handler) {
  std::lock_guard<std::mutex> lock(g_ui_mutex);
  g_open_friends_handler = std::move(handler);
}

void LiveOpenFriendsPage(LiveFriendsPage page) {
  std::function<void(LiveFriendsPage)> handler;
  {
    std::lock_guard<std::mutex> lock(g_ui_mutex);
    handler = g_open_friends_handler;
  }
  if (handler) handler(page);
}

void LiveSetHudChallenge(const LiveHudChallenge& ch) {
  std::lock_guard<std::mutex> lock(g_hud_mutex);
  g_challenge = ch;
}

LiveHudChallenge LiveGetHudChallenge() {
  std::lock_guard<std::mutex> lock(g_hud_mutex);
  return g_challenge;
}

void LivePushHudToast(const std::string& title, const std::string& body, uint32_t duration_ms) {
  if (title.empty() && body.empty()) return;
  std::lock_guard<std::mutex> lock(g_hud_mutex);
  const auto now = Clock::now();
  while (!g_toasts.empty() && g_toasts.front().expires <= now) g_toasts.pop_front();
  if (!g_toasts.empty() && g_toasts.front().title == title) {
    // Refresh an active toast with the same title in place (e.g., countdown updates) without spamming the queue.
    g_toasts.front().body = body;
    g_toasts.front().expires = now + std::chrono::milliseconds(duration_ms);
    g_has_hud_toast.store(true, std::memory_order_release);
    g_hud_toast_rev.fetch_add(1, std::memory_order_release);
    return;
  }
  if (g_toasts.size() >= 6) g_toasts.pop_front();
  g_toasts.push_back(ToastEntry{title, body, now + std::chrono::milliseconds(duration_ms)});
  g_has_hud_toast.store(true, std::memory_order_release);
  g_hud_toast_rev.fetch_add(1, std::memory_order_release);
}

void LiveClearHudToast() {
  std::lock_guard<std::mutex> lock(g_hud_mutex);
  g_toasts.clear();
  g_has_hud_toast.store(false, std::memory_order_release);
  g_hud_toast_rev.fetch_add(1, std::memory_order_release);
}

bool LiveHasHudToast() {
  return g_has_hud_toast.load(std::memory_order_relaxed);
}

uint32_t LiveHudToastRevision() {
  return g_hud_toast_rev.load(std::memory_order_relaxed);
}

bool LivePeekHudToast(std::string& title, std::string& body) {
  if (!g_has_hud_toast.load(std::memory_order_acquire)) return false;
  std::lock_guard<std::mutex> lock(g_hud_mutex);
  const auto now = Clock::now();
  bool popped = false;
  while (!g_toasts.empty() && g_toasts.front().expires <= now) {
    g_toasts.pop_front();
    popped = true;
  }
  if (g_toasts.empty()) {
    g_has_hud_toast.store(false, std::memory_order_release);
    if (popped) g_hud_toast_rev.fetch_add(1, std::memory_order_release);
    return false;
  }
  title = g_toasts.front().title;
  body = g_toasts.front().body;
  return true;
}

void LiveOnlineNotice(const std::string& text) {
  if (!text.empty()) {
    LivePushHudToast("FORZA LIVE", text, 7000);
  }
}

}  // namespace forza
