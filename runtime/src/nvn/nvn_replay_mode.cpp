// The replay's mode on the Tab S10 Lite profile (device_profile_android.cpp sets NX_REPLAY_MODE=auto there; unset, the
// replay is upstream's). auto: the modes are tried in turn once, in a heavy scene, and the fastest is kept in
// config.ini (device.replay_mode). NX_REPLAY_MODE=base|narrow|narrow_big|parallel: that one, no measuring.
//
// Measured on a Tab S10 Lite (2026-12-29, frame time against base): narrow 0.83, narrow_big 0.66, parallel 1.32. So auto
// starts from narrow_big and only measures defer against it.
//
// config.ini says device.replay_trial = defer while that one is being tried: found there at the next start, the game
// ended in the middle of it, and it is not tried again.
#include "nvn_replay_mode.h"

#include <atomic>
#include <cstdlib>
#include <memory>
#include <string>

#include <nx/runtime.h>

#include "../config.h"

namespace nx::nvn {

int g_replay_mode = 0;

namespace {

const char* const kNames[kReplayModes] = {"base", "narrow", "narrow_big", "parallel", "defer"};
constexpr const char* kRound = "2";  // device.replay_round: what was measured, so a new build measures its own modes
constexpr uint64_t kBigChunk = 600;
std::atomic<int> g_wanted{0};
std::atomic<uint64_t> g_draws{0};

int named(const std::string& s) {
    for (int k = 0; k < kReplayModes; k++)
        if (s == kNames[k]) return k;
    return -1;
}

std::unique_ptr<ReplayTuner> g_tuner;  // game thread only
bool g_trial = false;                  // config.ini says defer is being tried

void start() {
    const char* e = std::getenv("NX_REPLAY_MODE");
    if (!e || !*e) return;
    // A switch of its own set by hand: that is what the player wants to see.
    for (const char* v : {"NX_PARALLEL_REPLAY", "NX_PASS_BARRIER_NARROW", "NX_SUBMIT_CHUNK_DRAWS", "NX_VK_DEFER"})
        if (std::getenv(v)) return log("replay mode: %s is set: left to it", v);
    if (const int m = named(e); m >= 0) {
        g_wanted = m;
        return log("replay mode: %s (NX_REPLAY_MODE)", kNames[m]);
    }
    if (std::string(e) != "auto") return log("replay mode: NX_REPLAY_MODE=%s is not a mode", e);
    if (config_get("device.replay_trial") == "defer") {
        log("replay mode: the game ended while defer was tried: not tried again");
        config_set("device.replay_bad", "defer"), config_set("device.replay_trial", "");
        config_set("device.replay_mode", "narrow_big"), config_set("device.replay_round", kRound);
        config_save();
    }
    if (const int m = named(config_get("device.replay_mode")); m >= 0 && config_get("device.replay_round") == kRound) {
        g_wanted = m;
        return log("replay mode: %s (measured before; device.replay_mode in config.ini)", kNames[m]);
    }
    g_wanted = int(ReplayMode::NarrowBig);
    if (config_get("device.replay_bad") == "defer") return log("replay mode: narrow_big");
    g_tuner = std::make_unique<ReplayTuner>(std::vector<int>{int(ReplayMode::NarrowBig), int(ReplayMode::Defer)});
    log("replay mode: narrow_big; defer to be measured against it on the island");
}

void trial(bool on) {
    if (on == g_trial) return;
    g_trial = on;
    config_set("device.replay_trial", on ? "defer" : "");
    config_save();
}

}  // namespace

void replay_mode_begin_submit() {
    const int m = g_wanted.load(std::memory_order_acquire);
    if (m == g_replay_mode) return;
    g_replay_mode = m;
    frame_set_chunk_draws(big_chunks_mode(m) ? kBigChunk : 0);
}

void replay_mode_end_submit(uint64_t draws) { g_draws.fetch_add(draws, std::memory_order_relaxed); }

void replay_mode_present(uint64_t now_ns, uint64_t period_ns) {
    static bool started = false;
    if (!started) started = true, start();
    static uint64_t last = 0;
    const uint64_t interval = last ? now_ns - last : 0;
    last = now_ns;
    const uint64_t draws = g_draws.exchange(0, std::memory_order_relaxed);
    if (!g_tuner) return;
    ReplayTuner& t = *g_tuner;
    t.frame(interval, draws, period_ns);
    if (!t.done()) {
        trial(t.mode() == ReplayMode::Defer);  // saved before the first submit that uses it
        g_wanted.store(int(t.mode()), std::memory_order_release);
        return;
    }
    log("replay mode: measured, defer's frame time against narrow_big's: %.2f: %s%s", t.ratio(4), kNames[int(t.mode())],
        t.at_cap() ? " (already at the full rate: measured again at the next start)" : "");
    g_wanted.store(int(t.mode()), std::memory_order_release);
    if (!t.at_cap()) config_set("device.replay_mode", kNames[int(t.mode())]), config_set("device.replay_round", kRound);
    g_trial = true, trial(false);  // saves both
    g_tuner.reset();
}

}  // namespace nx::nvn
