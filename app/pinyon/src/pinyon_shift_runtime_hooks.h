#pragma once

#include <cstdint>
#include <functional>
#include <filesystem>
#include <string_view>
namespace rex::runtime { class FunctionDispatcher; }

// Private base-disc Rally series adapter, installed before the guest starts.
void PinyonShiftInstallRallySeriesLoader(rex::runtime::FunctionDispatcher* dispatcher);
// v4 diagnostic (pinyon_shift_car_challenge_gate_probe): report the Forza
// server as available to trace what 1000 Club needs offline.
void PinyonShiftInstallCarChallengeProbe(rex::runtime::FunctionDispatcher* dispatcher);
// Verified normal-launch DLC overlay or private probe, independent of mods.
bool PinyonShiftUseBuiltinRallyAdapter();
bool PinyonShiftRallyPaceEnabled();
std::filesystem::path PinyonShiftRallyAdapterRoot();
// Select an owned championship through its native activity flow. The guest
// thread validates the live activity and free-roam state before entering it.
bool PinyonShiftStartRallySeries(uint32_t series_id);
bool PinyonShiftCanStartRallySeries(uint32_t series_id);
uint32_t PinyonShiftRallyResumeStage(uint32_t series_id);
bool PinyonShiftRetireRallySeries();

// The world's time of day in seconds since midnight, or -1 outside the
// world (menus, loading) or when it can't be read.
double PinyonShiftGameSecondsOfDay();
// The world's session game mode ([[world + 124] + 56]): 17 free roam, 18 online free roam,
// 3 race/event, 20 TU4 rally stage, or 0 outside the world / during loading.
uint32_t PinyonShiftGameMode();

// Kernel file-open observer: tracks whether the movie being played is a boot
// splash intro, which the opt-in opening-movie skip may complete early.
void PinyonShiftObserveGuestFileOpen(std::string_view guest_path);

// The title's render thread has finished a frame (its VdSwap call): the
// simulation step gate (#381) counts steps against these.
void PinyonShiftNoteTitleSwap();
// The title's render thread is idle waiting for a new simulation step (SleepIdle
// in title_waits.cpp): proves zero unread finished steps remain, so any
// StepLead() > 1 is stale skipped-step drift and can be realigned safely.
void PinyonShiftNoteRenderIdle();
// Render sync (#78): when the render thread falls behind (swap interval EMA over
// 1.15 target frames), the main loop waits at its frame-time call for the next
// render swap (at most 50 ms), so it cannot run ahead of the drawn frame.
void PinyonShiftWaitForRenderSync();

// Called on the guest thread when the player picks SETTINGS in the pause menu;
// the handler must hand the work to the UI thread and return at once.
// NP-4.4 Hor+: the factor the title's 16:9 main-view aspect is multiplied by
// (1 keeps it), so a wider window shows more of the world horizontally.
void PinyonShiftSetViewportAspectScale(float scale);
// Called (on the title's thread) when frames switch between the widened
// gameplay view (false) and the title's 16:9 screens (true): menus, the
// Autoshow, loading and the pause map.
void PinyonShiftSetMapViewCallback(std::function<void(bool open)> callback);

void PinyonShiftSetPauseSettingsHandler(std::function<void()> handler);
